#include <ModelingPlugin/ModelingPluginPCH.h>

#include <Foundation/Algorithm/HashingUtils.h>
#include <ModelingPlugin/Modeling/Implementation/MeshUVInternal.h>

#include <xatlas.h>

namespace
{
  /// Owns an xatlas atlas for one call. xatlas is built single-threaded, so its results only depend on the input.
  struct ScopedAtlas
  {
    ScopedAtlas()
    {
      xatlas::SetPrint(nullptr, false);
      m_pAtlas = xatlas::Create();
    }

    ~ScopedAtlas() { xatlas::Destroy(m_pAtlas); }

    xatlas::Atlas* m_pAtlas = nullptr;
  };

  plUInt64 AtlasPositionKey(const plVec3& v)
  {
    const plInt64 key[3] = {static_cast<plInt64>(plMath::Round(v.x * 10000.0f)), static_cast<plInt64>(plMath::Round(v.y * 10000.0f)),
      static_cast<plInt64>(plMath::Round(v.z * 10000.0f))};
    return plHashingUtils::xxHash64(key, sizeof(key));
  }
} // namespace

bool plMeshUVInternal::ComputeAtlasCharts(const plEditableMesh& mesh, plDynamicArray<plUInt32>& out_chartOfFace)
{
  const plUInt32 uiNumFaces = mesh.m_Faces.GetCount();

  out_chartOfFace.Clear();
  out_chartOfFace.SetCount(uiNumFaces, plInvalidIndex);

  // xatlas's polygon input mis-indexes meshes that mix face sizes, so it gets triangles and each triangle
  // remembers its face
  plDynamicArray<float> positions;
  plDynamicArray<plUInt32> indices;
  plDynamicArray<plUInt32> faceOfTriangle;
  plHashTable<plUInt64, plUInt32> vertexOfKey;
  plDynamicArray<plUInt32> cornerTriangles;

  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (IsInternal(mesh.m_Faces[uiFace]))
      continue;

    const plBrushFace& face = mesh.m_Faces[uiFace];
    mesh.TriangulateFace(uiFace, cornerTriangles);

    for (plUInt32 t = 0; t + 2 < cornerTriangles.GetCount(); t += 3)
    {
      plUInt32 tri[3];

      for (int k = 0; k < 3; ++k)
      {
        const plVec3& p = mesh.m_Vertices[face.m_Corners[cornerTriangles[t + k]]];
        const plUInt64 uiKey = AtlasPositionKey(p);

        if (!vertexOfKey.TryGetValue(uiKey, tri[k]))
        {
          tri[k] = positions.GetCount() / 3;
          vertexOfKey[uiKey] = tri[k];
          positions.PushBack(p.x);
          positions.PushBack(p.y);
          positions.PushBack(p.z);
        }
      }

      if (tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2])
        continue;

      indices.PushBack(tri[0]);
      indices.PushBack(tri[1]);
      indices.PushBack(tri[2]);
      faceOfTriangle.PushBack(uiFace);
    }
  }

  if (indices.IsEmpty())
    return false;

  ScopedAtlas atlas;

  xatlas::MeshDecl decl;
  decl.vertexPositionData = positions.GetData();
  decl.vertexPositionStride = sizeof(float) * 3;
  decl.vertexCount = positions.GetCount() / 3;
  decl.indexData = indices.GetData();
  decl.indexCount = indices.GetCount();
  decl.indexFormat = xatlas::IndexFormat::UInt32;

  if (xatlas::AddMesh(atlas.m_pAtlas, decl) != xatlas::AddMeshError::Success)
    return false;

  xatlas::ComputeCharts(atlas.m_pAtlas);

  // the output meshes (with their charts) only exist once packed; a coarse pack is enough
  xatlas::PackOptions pack;
  pack.resolution = 256;
  pack.rotateChartsToAxis = false;
  xatlas::PackCharts(atlas.m_pAtlas, pack);

  if (atlas.m_pAtlas->meshCount != 1 || atlas.m_pAtlas->meshes == nullptr)
    return false;

  // each face takes the chart most of its triangles landed in
  plHashTable<plUInt64, plUInt32> votes;
  const xatlas::Mesh& output = atlas.m_pAtlas->meshes[0];

  for (plUInt32 c = 0; c < output.chartCount; ++c)
  {
    const xatlas::Chart& chart = output.chartArray[c];

    for (plUInt32 i = 0; i < chart.faceCount; ++i)
    {
      const plUInt32 uiTriangle = chart.faceArray[i];

      if (uiTriangle < faceOfTriangle.GetCount())
        votes[(static_cast<plUInt64>(faceOfTriangle[uiTriangle]) << 32) | c] += 1;
    }
  }

  plDynamicArray<plUInt32> bestVotes;
  bestVotes.SetCount(uiNumFaces, 0);

  for (plUInt32 c = 0; c < output.chartCount; ++c)
  {
    for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
    {
      plUInt32 uiVotes = 0;
      if (votes.TryGetValue((static_cast<plUInt64>(uiFace) << 32) | c, uiVotes) && uiVotes > bestVotes[uiFace])
      {
        bestVotes[uiFace] = uiVotes;
        out_chartOfFace[uiFace] = c;
      }
    }
  }

  // a face xatlas dropped (degenerate) gets a chart of its own
  plUInt32 uiNextChart = output.chartCount;
  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (!IsInternal(mesh.m_Faces[uiFace]) && out_chartOfFace[uiFace] == plInvalidIndex)
      out_chartOfFace[uiFace] = uiNextChart++;
  }

  return output.chartCount > 0;
}

bool plMeshUVInternal::PackWithAtlas(plArrayPtr<const PackIsland> islands, const plMeshUVPackOptions& options, plDynamicArray<plMeshUVTransform>& out_transforms)
{
  const plUInt32 uiResolution = plMath::Max<plUInt32>(16, options.m_uiResolution);

  // one material per island, vertices shared inside an island where their UVs coincide
  plDynamicArray<float> uvs;
  plDynamicArray<plUInt32> indices;
  plDynamicArray<plUInt32> materials;
  plDynamicArray<plUInt32> islandOfVertex;
  double fTotalArea = 0.0;

  for (plUInt32 uiIsland = 0; uiIsland < islands.GetCount(); ++uiIsland)
  {
    const auto& tris = islands[uiIsland].m_Triangles;
    plHashTable<plUInt64, plUInt32> vertexOfKey;

    for (plUInt32 t = 0; t + 2 < tris.GetCount(); t += 3)
    {
      plUInt32 tri[3];

      for (int k = 0; k < 3; ++k)
      {
        const plVec2& uv = tris[t + k];
        const plInt64 key[2] = {static_cast<plInt64>(plMath::Round(uv.x * 1000000.0f)), static_cast<plInt64>(plMath::Round(uv.y * 1000000.0f))};
        const plUInt64 uiKey = plHashingUtils::xxHash64(key, sizeof(key));

        if (!vertexOfKey.TryGetValue(uiKey, tri[k]))
        {
          tri[k] = uvs.GetCount() / 2;
          vertexOfKey[uiKey] = tri[k];
          uvs.PushBack(uv.x);
          uvs.PushBack(uv.y);
          islandOfVertex.PushBack(uiIsland);
        }
      }

      const plVec2 a = tris[t], b = tris[t + 1], c = tris[t + 2];
      const float fArea = 0.5f * plMath::Abs((b - a).x * (c - a).y - (b - a).y * (c - a).x);

      if (fArea < 1e-14f || tri[0] == tri[1] || tri[1] == tri[2] || tri[0] == tri[2])
        continue;

      fTotalArea += fArea;
      indices.PushBack(tri[0]);
      indices.PushBack(tri[1]);
      indices.PushBack(tri[2]);
      materials.PushBack(uiIsland);
    }
  }

  if (indices.IsEmpty() || fTotalArea <= 0.0)
    return false;

  // xatlas pads in texels at its own scale, so the density is refined until the atlas comes out at the
  // requested resolution (then the margin is right in texels too)
  float fTexelsPerUnit = static_cast<float>(uiResolution * 0.7 / plMath::Sqrt(fTotalArea));
  plDynamicArray<plVec2> packed;
  plUInt32 uiWidth = 0, uiHeight = 0;

  for (int iteration = 0; iteration < 4; ++iteration)
  {
    ScopedAtlas atlas;

    xatlas::UvMeshDecl decl;
    decl.vertexUvData = uvs.GetData();
    decl.vertexStride = sizeof(float) * 2;
    decl.vertexCount = uvs.GetCount() / 2;
    decl.indexData = indices.GetData();
    decl.indexCount = indices.GetCount();
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    decl.faceMaterialData = materials.GetData();

    if (xatlas::AddUvMesh(atlas.m_pAtlas, decl) != xatlas::AddMeshError::Success)
      return false;

    xatlas::ComputeCharts(atlas.m_pAtlas);

    xatlas::PackOptions pack;
    pack.padding = static_cast<plUInt32>(plMath::Max(0.0f, plMath::Round(options.m_fMarginTexels)));
    pack.texelsPerUnit = fTexelsPerUnit;
    pack.bilinear = true;
    pack.rotateChartsToAxis = false;
    pack.rotateCharts = options.m_bRotate;
    xatlas::PackCharts(atlas.m_pAtlas, pack);

    if (atlas.m_pAtlas->meshCount != 1 || atlas.m_pAtlas->atlasCount > 1 || atlas.m_pAtlas->width == 0 || atlas.m_pAtlas->height == 0)
      return false;

    const xatlas::Mesh& output = atlas.m_pAtlas->meshes[0];

    packed.Clear();
    packed.SetCount(uvs.GetCount() / 2, plVec2(plMath::MaxValue<float>()));

    for (plUInt32 i = 0; i < output.vertexCount; ++i)
    {
      const xatlas::Vertex& v = output.vertexArray[i];

      if (v.xref < packed.GetCount())
        packed[v.xref] = plVec2(v.uv[0], v.uv[1]);
    }

    uiWidth = atlas.m_pAtlas->width;
    uiHeight = atlas.m_pAtlas->height;

    const float fRatio = static_cast<float>(uiResolution) / static_cast<float>(plMath::Max(uiWidth, uiHeight));

    if (plMath::Abs(fRatio - 1.0f) < 0.02f)
      break;

    fTexelsPerUnit *= fRatio;
  }

  // into 0..1 with the margin as a border
  const float fSize = static_cast<float>(plMath::Max(uiWidth, uiHeight));
  const float fBorder = options.m_fMarginTexels / static_cast<float>(uiResolution);
  const float fScale = (1.0f - 2.0f * fBorder) / fSize;

  // each island moves rigidly (plus the common scale): its transform comes from its vertices
  out_transforms.Clear();
  out_transforms.SetCount(islands.GetCount());

  plDynamicArray<plDynamicArray<plVec2>> from, to;
  from.SetCount(islands.GetCount());
  to.SetCount(islands.GetCount());

  for (plUInt32 i = 0; i < islandOfVertex.GetCount(); ++i)
  {
    if (packed[i].x == plMath::MaxValue<float>())
      continue;

    from[islandOfVertex[i]].PushBack(plVec2(uvs[2 * i], uvs[2 * i + 1]));
    to[islandOfVertex[i]].PushBack(plVec2(fBorder, fBorder) + packed[i] * fScale);
  }

  plDynamicArray<float> scales;

  for (plUInt32 uiIsland = 0; uiIsland < islands.GetCount(); ++uiIsland)
  {
    if (from[uiIsland].GetCount() < 3)
      return false;

    plMeshUVTransform transform = FitTransform2D(from[uiIsland], to[uiIsland]);

    // xatlas splits an island it sees as several pieces and may move them apart; then no single
    // transform holds and the caller packs another way
    float fError = 0.0f;
    for (plUInt32 i = 0; i < from[uiIsland].GetCount(); ++i)
      fError = plMath::Max(fError, (transform.Apply(from[uiIsland][i]) - to[uiIsland][i]).GetLength());

    if (fError > 0.5f / static_cast<float>(uiResolution))
      return false;

    // xatlas turns a chart by swapping its axes, which mirrors it: mirroring it back across its packed bounds
    // makes that a true quarter turn in the same rectangle
    if (transform.GetDeterminant() < 0.0f)
    {
      plVec2 vMin(plMath::MaxValue<float>()), vMax(-plMath::MaxValue<float>());
      for (const plVec2& p : to[uiIsland])
      {
        vMin = vMin.CompMin(p);
        vMax = vMax.CompMax(p);
      }

      transform = transform.Then(plMeshUVTransform::MakeScale(plVec2(-1.0f, 1.0f), (vMin + vMax) * 0.5f));
    }

    scales.PushBack(plMath::Sqrt(plMath::Abs(transform.GetDeterminant())));
    out_transforms[uiIsland] = transform;
  }

  // one scale for all and turns in quarters, exactly: the fit carries the packer's rounding
  scales.Sort();
  const float fCommonScale = scales[scales.GetCount() / 2];

  for (plUInt32 uiIsland = 0; uiIsland < islands.GetCount(); ++uiIsland)
  {
    const plMeshUVTransform& fitted = out_transforms[uiIsland];
    const float fAngle = plMath::ATan2(fitted.m_vX.y, fitted.m_vX.x).GetDegree();
    const float fQuarter = plMath::Round(fAngle / 90.0f) * 90.0f;

    // the island's bounds keep their packed centre
    plVec2 vMin(plMath::MaxValue<float>()), vMax(-plMath::MaxValue<float>());
    for (const plVec2& p : from[uiIsland])
    {
      vMin = vMin.CompMin(p);
      vMax = vMax.CompMax(p);
    }
    const plVec2 vCenter = (vMin + vMax) * 0.5f;

    plMeshUVTransform exact = plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(fQuarter), plVec2::MakeZero())
                                .Then(plMeshUVTransform::MakeScale(plVec2(fCommonScale), plVec2::MakeZero()));
    exact.m_vT = fitted.Apply(vCenter) - exact.Apply(vCenter);

    out_transforms[uiIsland] = exact;
  }

  // the corrections must not have pushed islands into each other or out of the tile
  struct PlacedTriangle
  {
    plVec2 m_P[3];
    plVec2 m_vMin;
    plVec2 m_vMax;
    plUInt32 m_uiIsland;
  };

  plDynamicArray<PlacedTriangle> placed;
  for (plUInt32 uiIsland = 0; uiIsland < islands.GetCount(); ++uiIsland)
  {
    const auto& tris = islands[uiIsland].m_Triangles;
    for (plUInt32 t = 0; t + 2 < tris.GetCount(); t += 3)
    {
      PlacedTriangle& tri = placed.ExpandAndGetRef();
      tri.m_uiIsland = uiIsland;
      tri.m_vMin = plVec2(plMath::MaxValue<float>());
      tri.m_vMax = plVec2(-plMath::MaxValue<float>());
      for (int k = 0; k < 3; ++k)
      {
        tri.m_P[k] = out_transforms[uiIsland].Apply(tris[t + k]);
        tri.m_vMin = tri.m_vMin.CompMin(tri.m_P[k]);
        tri.m_vMax = tri.m_vMax.CompMax(tri.m_P[k]);
      }

      const float fSlack = 1e-4f;
      if (tri.m_vMin.x < -fSlack || tri.m_vMin.y < -fSlack || tri.m_vMax.x > 1.0f + fSlack || tri.m_vMax.y > 1.0f + fSlack)
        return false;
    }
  }

  for (plUInt32 i = 0; i < placed.GetCount(); ++i)
  {
    for (plUInt32 j = i + 1; j < placed.GetCount(); ++j)
    {
      const PlacedTriangle& a = placed[i];
      const PlacedTriangle& b = placed[j];
      if (a.m_uiIsland == b.m_uiIsland || a.m_vMax.x <= b.m_vMin.x || b.m_vMax.x <= a.m_vMin.x || a.m_vMax.y <= b.m_vMin.y || b.m_vMax.y <= a.m_vMin.y)
        continue;

      if (UvTrianglesOverlap(a.m_P, b.m_P))
        return false;
    }
  }

  return true;
}


PL_STATICLINK_FILE(ModelingPlugin, ModelingPlugin_Modeling_Implementation_MeshUVAtlas);

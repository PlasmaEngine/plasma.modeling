#include <ModelingPlugin/ModelingPluginPCH.h>

#include <Foundation/Algorithm/HashingUtils.h>
#include <ModelingPlugin/Modeling/Implementation/MeshUVInternal.h>
#include <ModelingPlugin/Modeling/MeshUV.h>

using namespace plMeshUVInternal;

//////////////////////////////////////////////////////////////////////////
// transforms and maps

plMeshUVTransform plMeshUVTransform::MakeTranslation(const plVec2& vDelta)
{
  plMeshUVTransform t;
  t.m_vT = vDelta;
  return t;
}

plMeshUVTransform plMeshUVTransform::MakeRotation(plAngle angle, const plVec2& vPivot)
{
  const float c = plMath::Cos(angle);
  const float s = plMath::Sin(angle);

  plMeshUVTransform t;
  t.m_vX = plVec2(c, s);
  t.m_vY = plVec2(-s, c);
  t.m_vT = vPivot - (t.m_vX * vPivot.x + t.m_vY * vPivot.y);
  return t;
}

plMeshUVTransform plMeshUVTransform::MakeScale(const plVec2& vScale, const plVec2& vPivot)
{
  plMeshUVTransform t;
  t.m_vX = plVec2(vScale.x, 0);
  t.m_vY = plVec2(0, vScale.y);
  t.m_vT = vPivot - (t.m_vX * vPivot.x + t.m_vY * vPivot.y);
  return t;
}

plMeshUVTransform plMeshUVTransform::Then(const plMeshUVTransform& other) const
{
  plMeshUVTransform result;
  result.m_vX = other.m_vX * m_vX.x + other.m_vY * m_vX.y;
  result.m_vY = other.m_vX * m_vY.x + other.m_vY * m_vY.y;
  result.m_vT = other.Apply(m_vT);
  return result;
}

plMeshUVMap plMeshUVMap::Transformed(const plMeshUVTransform& transform) const
{
  plMeshUVMap result;
  result.m_vU = m_vU * transform.m_vX.x + m_vV * transform.m_vY.x;
  result.m_vV = m_vU * transform.m_vX.y + m_vV * transform.m_vY.y;
  result.m_vOffset = transform.Apply(m_vOffset);
  return result;
}

plBrushFaceUV plMeshUVMap::ToFaceUV() const
{
  plBrushFaceUV uv;
  uv.m_vUAxis = m_vU;
  uv.m_vVAxis = m_vV;
  uv.m_vOffset = m_vOffset;
  uv.m_vScale = plVec2(1, 1);
  uv.m_Rotation = plAngle();
  uv.m_bWorldAligned = false;
  uv.m_bBrushSpace = true;
  return uv;
}

//////////////////////////////////////////////////////////////////////////
// shared helpers

namespace plMeshUVInternal
{
  plUInt64 UvPositionKey(const plVec3& v)
  {
    // 0.1 mm cells, as the renderer's smoothing groups corners
    const plInt64 key[3] = {static_cast<plInt64>(plMath::Round(v.x * 10000.0f)), static_cast<plInt64>(plMath::Round(v.y * 10000.0f)),
      static_cast<plInt64>(plMath::Round(v.z * 10000.0f))};
    return plHashingUtils::xxHash64(key, sizeof(key));
  }

  /// A frame in a face's plane. Coordinates (x, y) = (dot(p - o, T), dot(p - o, B)) with B = n x T: seen from
  /// the front in the left-handed world, x runs right when y runs down the texture. A map whose Jacobian
  /// against these coordinates has a positive determinant shows the texture unmirrored.
  struct UvFaceFrame
  {
    plVec3 m_vOrigin;
    plVec3 m_vNormal;
    plVec3 m_vT;
    plVec3 m_vB;

    plVec2 ToLocal(const plVec3& p) const { return plVec2((p - m_vOrigin).Dot(m_vT), (p - m_vOrigin).Dot(m_vB)); }
  };

  UvFaceFrame MakeUvFaceFrame(const plEditableMesh& mesh, plUInt32 uiFace)
  {
    const plBrushFace& face = mesh.m_Faces[uiFace];

    UvFaceFrame frame;
    frame.m_vNormal = mesh.ComputeFaceNormal(uiFace);
    frame.m_vOrigin = mesh.m_Vertices[face.m_Corners[0]];
    frame.m_vT = frame.m_vNormal.GetOrthogonalVector();

    for (plUInt32 i = 0; i < face.m_Corners.GetCount(); ++i)
    {
      plVec3 e = mesh.m_Vertices[face.m_Corners[(i + 1) % face.m_Corners.GetCount()]] - mesh.m_Vertices[face.m_Corners[i]];
      e -= frame.m_vNormal * e.Dot(frame.m_vNormal);

      if (e.GetLengthSquared() > 1e-12f)
      {
        frame.m_vT = e;
        break;
      }
    }

    frame.m_vT.NormalizeIfNotZero(plVec3(1, 0, 0)).IgnoreResult();
    frame.m_vB = frame.m_vNormal.CrossRH(frame.m_vT);
    return frame;
  }

  /// Least-squares affine map through points (positions on one plane) and their UVs.
  plMeshUVMap FitAffinePoints(plArrayPtr<const plVec3> positions, plArrayPtr<const plVec2> uvs, const plVec3& vNormal, float& out_fMaxError)
  {
    out_fMaxError = 0.0f;
    plMeshUVMap map;

    const plUInt32 uiCount = positions.GetCount();
    if (uiCount == 0)
      return map;

    plVec3 vT = vNormal.GetOrthogonalVector();
    vT.NormalizeIfNotZero(plVec3(1, 0, 0)).IgnoreResult();
    const plVec3 vB = vT.CrossRH(vNormal);

    plVec3 vCenter = plVec3::MakeZero();
    for (const plVec3& p : positions)
      vCenter += p;
    vCenter /= static_cast<float>(uiCount);

    // normal equations of u = c0 + c1 x + c2 y in centred coordinates, in double
    double m[3][3] = {};
    double ru[3] = {}, rv[3] = {};

    for (plUInt32 i = 0; i < uiCount; ++i)
    {
      const double x = (positions[i] - vCenter).Dot(vT);
      const double y = (positions[i] - vCenter).Dot(vB);
      const double row[3] = {1.0, x, y};

      for (int r = 0; r < 3; ++r)
      {
        for (int c = 0; c < 3; ++c)
          m[r][c] += row[r] * row[c];

        ru[r] += row[r] * uvs[i].x;
        rv[r] += row[r] * uvs[i].y;
      }
    }

    // a ridge keeps collinear input solvable (it then gets the least-norm slope)
    const double fRidge = 1e-9 * (m[1][1] + m[2][2] + 1.0);
    m[1][1] += fRidge;
    m[2][2] += fRidge;

    auto solve = [&](const double rhs[3], double out[3])
    {
      const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);

      if (plMath::Abs(det) < 1e-30)
      {
        out[0] = rhs[0] / plMath::Max(m[0][0], 1.0);
        out[1] = out[2] = 0.0;
        return;
      }

      for (int k = 0; k < 3; ++k)
      {
        double mk[3][3];
        for (int r = 0; r < 3; ++r)
          for (int c = 0; c < 3; ++c)
            mk[r][c] = (c == k) ? rhs[r] : m[r][c];

        const double detK = mk[0][0] * (mk[1][1] * mk[2][2] - mk[1][2] * mk[2][1]) - mk[0][1] * (mk[1][0] * mk[2][2] - mk[1][2] * mk[2][0]) + mk[0][2] * (mk[1][0] * mk[2][1] - mk[1][1] * mk[2][0]);
        out[k] = detK / det;
      }
    };

    double cu[3], cv[3];
    solve(ru, cu);
    solve(rv, cv);

    map.m_vU = vT * static_cast<float>(cu[1]) + vB * static_cast<float>(cu[2]);
    map.m_vV = vT * static_cast<float>(cv[1]) + vB * static_cast<float>(cv[2]);
    map.m_vOffset = plVec2(static_cast<float>(cu[0]) - vCenter.Dot(map.m_vU), static_cast<float>(cv[0]) - vCenter.Dot(map.m_vV));

    for (plUInt32 i = 0; i < uiCount; ++i)
    {
      out_fMaxError = plMath::Max(out_fMaxError, (map.Evaluate(positions[i]) - uvs[i]).GetLength());
    }

    return map;
  }

  /// The Jacobian of a map against a face frame: rows (du/dx, du/dy), (dv/dx, dv/dy).
  void UvJacobian(const plMeshUVMap& map, const UvFaceFrame& frame, float out_j[4])
  {
    out_j[0] = map.m_vU.Dot(frame.m_vT);
    out_j[1] = map.m_vU.Dot(frame.m_vB);
    out_j[2] = map.m_vV.Dot(frame.m_vT);
    out_j[3] = map.m_vV.Dot(frame.m_vB);
  }

  float UvPolygonArea(plArrayPtr<const plVec2> poly)
  {
    float fArea = 0.0f;
    for (plUInt32 i = 0; i < poly.GetCount(); ++i)
    {
      const plVec2& a = poly[i];
      const plVec2& b = poly[(i + 1) % poly.GetCount()];
      fArea += a.x * b.y - b.x * a.y;
    }
    return 0.5f * fArea;
  }

  void BuildLinksOfFace(const plEditableMesh& mesh, plArrayPtr<const Link> links, plDynamicArray<plHybridArray<plUInt32, 8>>& out_linksOfFace)
  {
    out_linksOfFace.Clear();
    out_linksOfFace.SetCount(mesh.m_Faces.GetCount());

    for (plUInt32 i = 0; i < links.GetCount(); ++i)
    {
      out_linksOfFace[links[i].m_uiFaceA].PushBack(i);
      out_linksOfFace[links[i].m_uiFaceB].PushBack(i);
    }
  }

  /// The faces plus every other face carrying one of their ids (ids are what the overrides store, so they
  /// always change together), ascending, internal faces dropped.
  void ExpandByFaceId(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plDynamicArray<plUInt32>& out_faces)
  {
    plHashSet<plUInt32> ids;
    for (plUInt32 uiFace : faces)
    {
      if (uiFace < mesh.m_Faces.GetCount())
        ids.Insert(mesh.m_Faces[uiFace].m_uiFaceId);
    }

    out_faces.Clear();
    for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
    {
      if (!IsInternal(mesh.m_Faces[uiFace]) && ids.Contains(mesh.m_Faces[uiFace].m_uiFaceId))
        out_faces.PushBack(uiFace);
    }
  }

  void UvBounds(plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout, plVec2& out_vMin, plVec2& out_vMax)
  {
    out_vMin.Set(plMath::MaxValue<float>());
    out_vMax.Set(-plMath::MaxValue<float>());

    for (plUInt32 uiFace : faces)
    {
      for (const plVec2& uv : layout.m_FaceUVs[uiFace])
      {
        out_vMin = out_vMin.CompMin(uv);
        out_vMax = out_vMax.CompMax(uv);
      }
    }

    if (out_vMin.x > out_vMax.x)
    {
      out_vMin.SetZero();
      out_vMax.SetZero();
    }
  }

  float Face3DArea(const plEditableMesh& mesh, plUInt32 uiFace) { return mesh.ComputeFaceArea(uiFace); }

  /// The islands (as the UV editor sees them) that contain any of the faces, each as its face list.
  void SelectLayoutIslands(const plEditableMesh& mesh, const plMeshUVLayout& layout, plArrayPtr<const plUInt32> faces, plDynamicArray<plDynamicArray<plUInt32>>& out_islands)
  {
    plMeshUVIslands islands;
    plMeshUV::BuildLayoutIslands(mesh, layout, islands);

    plDynamicArray<bool> wanted;
    wanted.SetCount(islands.m_Faces.GetCount(), false);

    for (plUInt32 uiFace : faces)
    {
      if (uiFace < islands.m_IslandOfFace.GetCount() && islands.m_IslandOfFace[uiFace] != plInvalidIndex)
        wanted[islands.m_IslandOfFace[uiFace]] = true;
    }

    out_islands.Clear();
    for (plUInt32 i = 0; i < islands.m_Faces.GetCount(); ++i)
    {
      if (wanted[i])
        out_islands.PushBack(islands.m_Faces[i]);
    }
  }

  plVec2 UvCenter(plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout)
  {
    plVec2 vMin, vMax;
    UvBounds(faces, layout, vMin, vMax);
    return (vMin + vMax) * 0.5f;
  }

  /// UV units per world unit over the faces (square root of the summed area ratio).
  float UvDensity(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout)
  {
    float fUv = 0.0f, f3D = 0.0f;

    for (plUInt32 uiFace : faces)
    {
      fUv += plMath::Abs(UvPolygonArea(plArrayPtr<const plVec2>(layout.m_FaceUVs[uiFace].GetData(), layout.m_FaceUVs[uiFace].GetCount())));
      f3D += Face3DArea(mesh, uiFace);
    }

    return f3D > 1e-12f ? plMath::Sqrt(fUv / f3D) : 0.0f;
  }
} // namespace plMeshUVInternal

void plMeshUVInternal::BuildLinks(const plEditableMesh& mesh, plDynamicArray<Link>& out_links)
{
  out_links.Clear();

  struct EdgeRef
  {
    plUInt32 m_uiFace;
    plUInt32 m_uiCorner;
    plUInt64 m_uiKeyA;
    plUInt64 m_uiKeyB;
    bool m_bMatched;
  };

  plDynamicArray<EdgeRef> edges;
  plHashTable<plUInt64, plHybridArray<plUInt32, 2>> buckets;

  for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
  {
    const plBrushFace& face = mesh.m_Faces[uiFace];

    if (IsInternal(face))
      continue;

    const plUInt32 n = face.m_Corners.GetCount();

    for (plUInt32 c = 0; c < n; ++c)
    {
      EdgeRef& e = edges.ExpandAndGetRef();
      e.m_uiFace = uiFace;
      e.m_uiCorner = c;
      e.m_uiKeyA = UvPositionKey(mesh.m_Vertices[face.m_Corners[c]]);
      e.m_uiKeyB = UvPositionKey(mesh.m_Vertices[face.m_Corners[(c + 1) % n]]);
      e.m_bMatched = false;

      const plUInt64 keys[2] = {plMath::Min(e.m_uiKeyA, e.m_uiKeyB), plMath::Max(e.m_uiKeyA, e.m_uiKeyB)};
      buckets[plHashingUtils::xxHash64(keys, sizeof(keys))].PushBack(edges.GetCount() - 1);
    }
  }

  auto edgeStart = [&](const EdgeRef& e) { return mesh.m_Vertices[mesh.m_Faces[e.m_uiFace].m_Corners[e.m_uiCorner]]; };
  auto edgeEnd = [&](const EdgeRef& e)
  {
    const plBrushFace& face = mesh.m_Faces[e.m_uiFace];
    return mesh.m_Vertices[face.m_Corners[(e.m_uiCorner + 1) % face.m_Corners.GetCount()]];
  };

  // exact shared edges, in edge order so the result never depends on hash table iteration
  for (plUInt32 i = 0; i < edges.GetCount(); ++i)
  {
    const plUInt64 keys[2] = {plMath::Min(edges[i].m_uiKeyA, edges[i].m_uiKeyB), plMath::Max(edges[i].m_uiKeyA, edges[i].m_uiKeyB)};
    const auto& bucket = *buckets.GetValue(plHashingUtils::xxHash64(keys, sizeof(keys)));

    for (plUInt32 j : bucket)
    {
      if (j <= i)
        continue;

      EdgeRef& a = edges[i];
      EdgeRef& b = edges[j];

      if (a.m_uiFace == b.m_uiFace || a.m_uiKeyA == a.m_uiKeyB)
        continue;

      const bool bSame = a.m_uiKeyA == b.m_uiKeyA && a.m_uiKeyB == b.m_uiKeyB;
      const bool bOpposite = a.m_uiKeyA == b.m_uiKeyB && a.m_uiKeyB == b.m_uiKeyA;

      if (!bSame && !bOpposite)
        continue;

      Link& link = out_links.ExpandAndGetRef();
      link.m_uiFaceA = a.m_uiFace;
      link.m_uiCornerA = a.m_uiCorner;
      link.m_uiFaceB = b.m_uiFace;
      link.m_uiCornerB = b.m_uiCorner;
      link.m_vP0 = edgeStart(a);
      link.m_vP1 = edgeEnd(a);
      link.m_fA0 = 0.0f;
      link.m_fA1 = 1.0f;
      link.m_fB0 = bSame ? 0.0f : 1.0f;
      link.m_fB1 = bSame ? 1.0f : 0.0f;

      a.m_bMatched = true;
      b.m_bMatched = true;
    }
  }

  // T-junctions: unmatched edges lying along each other. Sweep over the edges sorted by their lowest x.
  struct Unmatched
  {
    plUInt32 m_uiEdge;
    float m_fMinX;
    float m_fMaxX;
  };

  plDynamicArray<Unmatched> unmatched;

  for (plUInt32 i = 0; i < edges.GetCount(); ++i)
  {
    if (edges[i].m_bMatched || edges[i].m_uiKeyA == edges[i].m_uiKeyB)
      continue;

    const plVec3 a = edgeStart(edges[i]);
    const plVec3 b = edgeEnd(edges[i]);
    unmatched.PushBack({i, plMath::Min(a.x, b.x), plMath::Max(a.x, b.x)});
  }

  unmatched.Sort([](const Unmatched& lhs, const Unmatched& rhs) { return lhs.m_fMinX < rhs.m_fMinX || (lhs.m_fMinX == rhs.m_fMinX && lhs.m_uiEdge < rhs.m_uiEdge); });

  constexpr float fTolerance = 1e-4f;

  for (plUInt32 i = 0; i < unmatched.GetCount(); ++i)
  {
    const EdgeRef& ea = edges[unmatched[i].m_uiEdge];
    const plVec3 a0 = edgeStart(ea);
    const plVec3 a1 = edgeEnd(ea);
    const plVec3 vDirA = a1 - a0;
    const float fLenA = vDirA.GetLength();

    if (fLenA < fTolerance)
      continue;

    const plVec3 vUnitA = vDirA / fLenA;

    for (plUInt32 j = i + 1; j < unmatched.GetCount() && unmatched[j].m_fMinX <= unmatched[i].m_fMaxX + fTolerance; ++j)
    {
      const EdgeRef& eb = edges[unmatched[j].m_uiEdge];

      if (eb.m_uiFace == ea.m_uiFace)
        continue;

      const plVec3 b0 = edgeStart(eb);
      const plVec3 b1 = edgeEnd(eb);

      auto distToLine = [&](const plVec3& p)
      {
        const plVec3 d = p - a0;
        return (d - vUnitA * d.Dot(vUnitA)).GetLength();
      };

      if (distToLine(b0) > fTolerance || distToLine(b1) > fTolerance)
        continue;

      const float s0 = (b0 - a0).Dot(vUnitA);
      const float s1 = (b1 - a0).Dot(vUnitA);
      const float fLo = plMath::Max(0.0f, plMath::Min(s0, s1));
      const float fHi = plMath::Min(fLenA, plMath::Max(s0, s1));

      if (fHi - fLo <= fTolerance)
        continue;

      const plVec3 vDirB = b1 - b0;
      const float fLenB2 = vDirB.GetLengthSquared();

      Link& link = out_links.ExpandAndGetRef();
      link.m_uiFaceA = ea.m_uiFace;
      link.m_uiCornerA = ea.m_uiCorner;
      link.m_uiFaceB = eb.m_uiFace;
      link.m_uiCornerB = eb.m_uiCorner;
      link.m_vP0 = a0 + vUnitA * fLo;
      link.m_vP1 = a0 + vUnitA * fHi;
      link.m_fA0 = fLo / fLenA;
      link.m_fA1 = fHi / fLenA;
      link.m_fB0 = plMath::Clamp((link.m_vP0 - b0).Dot(vDirB) / fLenB2, 0.0f, 1.0f);
      link.m_fB1 = plMath::Clamp((link.m_vP1 - b0).Dot(vDirB) / fLenB2, 0.0f, 1.0f);
    }
  }
}

void plMeshUVInternal::CollectIslands(const plEditableMesh& mesh, UnionFind& ref_uf, plMeshUVIslands& out_islands)
{
  const plUInt32 uiNumFaces = mesh.m_Faces.GetCount();

  out_islands.m_IslandOfFace.Clear();
  out_islands.m_IslandOfFace.SetCount(uiNumFaces, plInvalidIndex);
  out_islands.m_Faces.Clear();

  plHashTable<plUInt32, plUInt32> islandOfRoot;

  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (IsInternal(mesh.m_Faces[uiFace]))
      continue;

    const plUInt32 uiRoot = ref_uf.Find(uiFace);
    plUInt32 uiIsland = 0;

    if (!islandOfRoot.TryGetValue(uiRoot, uiIsland))
    {
      uiIsland = out_islands.m_Faces.GetCount();
      islandOfRoot[uiRoot] = uiIsland;
      out_islands.m_Faces.ExpandAndGetRef();
    }

    out_islands.m_IslandOfFace[uiFace] = uiIsland;
    out_islands.m_Faces[uiIsland].PushBack(uiFace);
  }
}

plMeshUVTransform plMeshUVInternal::FitTransform2D(plArrayPtr<const plVec2> from, plArrayPtr<const plVec2> to)
{
  // u' = a0 + a1 u + a2 v (and the same for v'), least squares in centred coordinates
  const plUInt32 n = plMath::Min(from.GetCount(), to.GetCount());

  if (n == 0)
    return plMeshUVTransform::MakeIdentity();

  plVec2 vCenter = plVec2::MakeZero();
  for (plUInt32 i = 0; i < n; ++i)
    vCenter += from[i];
  vCenter /= static_cast<float>(n);

  double suu = 0, suv = 0, svv = 0;
  double sx[3] = {}, sy[3] = {};

  for (plUInt32 i = 0; i < n; ++i)
  {
    const double u = from[i].x - vCenter.x;
    const double v = from[i].y - vCenter.y;
    suu += u * u;
    suv += u * v;
    svv += v * v;
    sx[0] += to[i].x;
    sx[1] += u * to[i].x;
    sx[2] += v * to[i].x;
    sy[0] += to[i].y;
    sy[1] += u * to[i].y;
    sy[2] += v * to[i].y;
  }

  const double det = suu * svv - suv * suv;

  plMeshUVTransform t;

  if (plMath::Abs(det) < 1e-24)
  {
    t.m_vT = plVec2(static_cast<float>(sx[0] / n), static_cast<float>(sy[0] / n)) - vCenter;
    return t;
  }

  // centred u, v are orthogonal to the constant term, so it separates
  const double ax1 = (sx[1] * svv - sx[2] * suv) / det;
  const double ax2 = (sx[2] * suu - sx[1] * suv) / det;
  const double ay1 = (sy[1] * svv - sy[2] * suv) / det;
  const double ay2 = (sy[2] * suu - sy[1] * suv) / det;

  t.m_vX = plVec2(static_cast<float>(ax1), static_cast<float>(ay1));
  t.m_vY = plVec2(static_cast<float>(ax2), static_cast<float>(ay2));
  t.m_vT = plVec2(static_cast<float>(sx[0] / n), static_cast<float>(sy[0] / n)) - (t.m_vX * vCenter.x + t.m_vY * vCenter.y);
  return t;
}

//////////////////////////////////////////////////////////////////////////
// reading

plMeshUVMap plMeshUV::GetFaceMap(const plEditableMesh& mesh, plUInt32 uiFace, const plTransform* pUVSpace)
{
  const plBrushFace& face = mesh.m_Faces[uiFace];
  const plVec3 vNormal = mesh.ComputeFaceNormal(uiFace);

  if ((face.m_uiFlags & plBrushFaceFlags::ExplicitUV) != 0 && face.m_CornerUVs.GetCount() == face.m_Corners.GetCount())
  {
    plHybridArray<plVec3, 16> positions;
    for (plUInt32 uiCorner : face.m_Corners)
      positions.PushBack(mesh.m_Vertices[uiCorner]);

    float fError = 0.0f;
    return FitAffinePoints(positions, plArrayPtr<const plVec2>(face.m_CornerUVs.GetData(), face.m_CornerUVs.GetCount()), vNormal, fError);
  }

  plVec3 vU, vV;
  mesh.GetFaceUVAxes(uiFace, vNormal, vU, vV);

  const plTransform* pSpace = face.m_UV.m_bBrushSpace ? nullptr : pUVSpace;

  if (pSpace && face.m_UV.m_bWorldAligned)
  {
    const plVec3 vWorldNormal = pSpace->TransformDirection(vNormal).GetNormalized();
    plEditableMesh::GetWorldAlignedUVAxes(vWorldNormal, vU, vV);

    if (face.m_UV.m_Rotation != plAngle())
    {
      const plMat3 rot = plMat3::MakeAxisRotation(vWorldNormal, face.m_UV.m_Rotation);
      vU = rot * vU;
      vV = rot * vV;
    }
  }

  plMeshUVMap map;
  map.m_vU = vU * face.m_UV.m_vScale.x;
  map.m_vV = vV * face.m_UV.m_vScale.y;
  map.m_vOffset = face.m_UV.m_vOffset;

  if (pSpace)
  {
    // dot(R(S p) + t, U) = dot(p, S R^-1 U) + dot(t, U)
    const plQuat qInverse = pSpace->m_qRotation.GetInverse();
    map.m_vOffset.x += pSpace->m_vPosition.Dot(map.m_vU);
    map.m_vOffset.y += pSpace->m_vPosition.Dot(map.m_vV);
    map.m_vU = pSpace->m_vScale.CompMul(qInverse * map.m_vU);
    map.m_vV = pSpace->m_vScale.CompMul(qInverse * map.m_vV);
  }

  return map;
}

void plMeshUV::ComputeLayout(const plEditableMesh& mesh, const plTransform* pUVSpace, plMeshUVLayout& out_layout)
{
  out_layout.m_FaceUVs.Clear();
  out_layout.m_FaceUVs.SetCount(mesh.m_Faces.GetCount());

  for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
  {
    const plBrushFace& face = mesh.m_Faces[uiFace];
    auto& uvs = out_layout.m_FaceUVs[uiFace];
    uvs.SetCount(static_cast<plUInt16>(face.m_Corners.GetCount()));

    if ((face.m_uiFlags & plBrushFaceFlags::ExplicitUV) != 0 && face.m_CornerUVs.GetCount() == face.m_Corners.GetCount())
    {
      for (plUInt32 i = 0; i < face.m_Corners.GetCount(); ++i)
        uvs[i] = face.m_CornerUVs[i];

      continue;
    }

    const plMeshUVMap map = GetFaceMap(mesh, uiFace, pUVSpace);

    for (plUInt32 i = 0; i < face.m_Corners.GetCount(); ++i)
      uvs[i] = map.Evaluate(mesh.m_Vertices[face.m_Corners[i]]);
  }
}

plMeshUVMap plMeshUV::FitAffine(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout, float& out_fMaxError)
{
  plDynamicArray<plVec3> positions;
  plDynamicArray<plVec2> uvs;
  plVec3 vNormal = plVec3::MakeZero();

  for (plUInt32 uiFace : faces)
  {
    const plBrushFace& face = mesh.m_Faces[uiFace];

    for (plUInt32 i = 0; i < face.m_Corners.GetCount(); ++i)
    {
      positions.PushBack(mesh.m_Vertices[face.m_Corners[i]]);
      uvs.PushBack(layout.m_FaceUVs[uiFace][i]);
    }

    vNormal += mesh.ComputeFaceNormal(uiFace) * plMath::Max(mesh.ComputeFaceArea(uiFace), 1e-6f);
  }

  vNormal.NormalizeIfNotZero(plVec3(0, 0, 1)).IgnoreResult();
  return FitAffinePoints(positions, uvs, vNormal, out_fMaxError);
}

//////////////////////////////////////////////////////////////////////////
// islands and seams

namespace plMeshUVInternal
{
  void BuildSeamIslandsOver(const plEditableMesh& mesh, plArrayPtr<const Link> links, const plHashSet<plUInt64>& seams, const plDynamicArray<bool>* pListed, plMeshUVIslands& out_islands)
  {
    UnionFind uf;
    uf.Init(mesh.m_Faces.GetCount());

    for (const Link& link : links)
    {
      if (pListed && (!(*pListed)[link.m_uiFaceA] || !(*pListed)[link.m_uiFaceB]))
        continue;

      const plBrushFace& a = mesh.m_Faces[link.m_uiFaceA];
      const plBrushFace& b = mesh.m_Faces[link.m_uiFaceB];

      if (a.m_uiMaterialSlot != b.m_uiMaterialSlot)
        continue;

      if (a.m_uiFaceId != b.m_uiFaceId && seams.Contains(plBrushSeams::MakeKey(a.m_uiFaceId, b.m_uiFaceId)))
        continue;

      uf.Unite(link.m_uiFaceA, link.m_uiFaceB);
    }

    plHashTable<plUInt32, plUInt32> firstOfId;
    for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
    {
      if (IsInternal(mesh.m_Faces[uiFace]) || (pListed && !(*pListed)[uiFace]))
        continue;

      plUInt32 uiFirst = 0;
      if (firstOfId.TryGetValue(mesh.m_Faces[uiFace].m_uiFaceId, uiFirst))
        uf.Unite(uiFirst, uiFace);
      else
        firstOfId[mesh.m_Faces[uiFace].m_uiFaceId] = uiFace;
    }

    CollectIslands(mesh, uf, out_islands);
  }

  bool LinkUVsMatch(const plMeshUVLayout& layout, const Link& link)
  {
    const plVec2 a0 = EdgeUV(layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA0);
    const plVec2 a1 = EdgeUV(layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA1);
    const plVec2 b0 = EdgeUV(layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB0);
    const plVec2 b1 = EdgeUV(layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB1);

    const float fScale = plMath::Max(1.0f, plMath::Max(plMath::Abs(a0.x), plMath::Abs(a0.y), plMath::Abs(a1.x), plMath::Abs(a1.y)));
    const float fTolerance = 1e-4f * fScale;

    return (a0 - b0).GetLength() <= fTolerance && (a1 - b1).GetLength() <= fTolerance;
  }

  bool IsCoplanar(const plEditableMesh& mesh, plUInt32 uiFaceA, plUInt32 uiFaceB) { return mesh.ComputeFaceNormal(uiFaceA).Dot(mesh.ComputeFaceNormal(uiFaceB)) > 0.9999f; }
} // namespace plMeshUVInternal

void plMeshUV::BuildSeamIslands(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plMeshUVIslands& out_islands)
{
  plDynamicArray<Link> links;
  BuildLinks(mesh, links);
  BuildSeamIslandsOver(mesh, links, seams, nullptr, out_islands);
}

void plMeshUV::BuildLayoutIslands(const plEditableMesh& mesh, const plMeshUVLayout& layout, plMeshUVIslands& out_islands)
{
  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  UnionFind uf;
  uf.Init(mesh.m_Faces.GetCount());

  for (const Link& link : links)
  {
    if (LinkUVsMatch(layout, link))
      uf.Unite(link.m_uiFaceA, link.m_uiFaceB);
  }

  // faces of one id share one stored map, so they move together
  plHashTable<plUInt32, plUInt32> firstOfId;
  for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
  {
    if (IsInternal(mesh.m_Faces[uiFace]))
      continue;

    plUInt32 uiFirst = 0;
    if (firstOfId.TryGetValue(mesh.m_Faces[uiFace].m_uiFaceId, uiFirst))
      uf.Unite(uiFirst, uiFace);
    else
      firstOfId[mesh.m_Faces[uiFace].m_uiFaceId] = uiFace;
  }

  CollectIslands(mesh, uf, out_islands);
}

void plMeshUV::SeamsFromAngle(const plEditableMesh& mesh, plAngle angle, plHashSet<plUInt64>& out_seams)
{
  out_seams.Clear();

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  const float fCos = plMath::Cos(angle);

  for (const Link& link : links)
  {
    const plUInt32 uiIdA = mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
    const plUInt32 uiIdB = mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;

    if (uiIdA == uiIdB || IsCoplanar(mesh, link.m_uiFaceA, link.m_uiFaceB))
      continue;

    if (angle.GetRadian() <= 0.0f || mesh.ComputeFaceNormal(link.m_uiFaceA).Dot(mesh.ComputeFaceNormal(link.m_uiFaceB)) < fCos)
      out_seams.Insert(plBrushSeams::MakeKey(uiIdA, uiIdB));
  }
}

void plMeshUV::SeamsFromHardEdges(const plEditableMesh& mesh, plAngle smoothingAngle, plHashSet<plUInt64>& out_seams)
{
  out_seams.Clear();

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  const bool bSmooth = smoothingAngle.GetRadian() > 0.0001f;
  const float fCos = plMath::Cos(smoothingAngle);

  for (const Link& link : links)
  {
    const plBrushFace& a = mesh.m_Faces[link.m_uiFaceA];
    const plBrushFace& b = mesh.m_Faces[link.m_uiFaceB];

    if (a.m_uiFaceId == b.m_uiFaceId || IsCoplanar(mesh, link.m_uiFaceA, link.m_uiFaceB))
      continue;

    const bool bHardFlag = ((a.m_uiFlags | b.m_uiFlags) & plBrushFaceFlags::HardEdges) != 0;
    const bool bSharp = !bSmooth || mesh.ComputeFaceNormal(link.m_uiFaceA).Dot(mesh.ComputeFaceNormal(link.m_uiFaceB)) < fCos;

    if (bHardFlag || bSharp)
      out_seams.Insert(plBrushSeams::MakeKey(a.m_uiFaceId, b.m_uiFaceId));
  }
}

void plMeshUV::SeamsFromLayout(const plEditableMesh& mesh, const plMeshUVLayout& layout, plHashSet<plUInt64>& out_seams)
{
  out_seams.Clear();

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  for (const Link& link : links)
  {
    const plUInt32 uiIdA = mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
    const plUInt32 uiIdB = mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;

    if (uiIdA != uiIdB && !LinkUVsMatch(layout, link))
      out_seams.Insert(plBrushSeams::MakeKey(uiIdA, uiIdB));
  }
}

void plMeshUV::SeamsAutomatic(const plEditableMesh& mesh, plHashSet<plUInt64>& out_seams)
{
  out_seams.Clear();

  plDynamicArray<plUInt32> chartOfFace;

  if (!ComputeAtlasCharts(mesh, chartOfFace))
  {
    // without charts, cut where the surface turns sharply
    SeamsFromAngle(mesh, plAngle::MakeFromDegree(60.0f), out_seams);
    return;
  }

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  for (const Link& link : links)
  {
    const plUInt32 uiIdA = mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
    const plUInt32 uiIdB = mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;

    if (uiIdA != uiIdB && chartOfFace[link.m_uiFaceA] != chartOfFace[link.m_uiFaceB])
      out_seams.Insert(plBrushSeams::MakeKey(uiIdA, uiIdB));
  }
}

void plMeshUV::FindSeamsAlongEdge(const plEditableMesh& mesh, const plVec3& vPosA, const plVec3& vPosB, plHashSet<plUInt64>& out_seams)
{
  const plVec3 vDir = vPosB - vPosA;
  const float fLen = vDir.GetLength();

  if (fLen < 1e-5f)
    return;

  const plVec3 vUnit = vDir / fLen;
  constexpr float fTolerance = 1e-3f;

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  for (const Link& link : links)
  {
    const plUInt32 uiIdA = mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
    const plUInt32 uiIdB = mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;

    if (uiIdA == uiIdB)
      continue;

    auto distToLine = [&](const plVec3& p)
    {
      const plVec3 d = p - vPosA;
      return (d - vUnit * d.Dot(vUnit)).GetLength();
    };

    if (distToLine(link.m_vP0) > fTolerance || distToLine(link.m_vP1) > fTolerance)
      continue;

    const float s0 = (link.m_vP0 - vPosA).Dot(vUnit);
    const float s1 = (link.m_vP1 - vPosA).Dot(vUnit);

    if (plMath::Min(fLen, plMath::Max(s0, s1)) - plMath::Max(0.0f, plMath::Min(s0, s1)) > fTolerance)
      out_seams.Insert(plBrushSeams::MakeKey(uiIdA, uiIdB));
  }
}

void plMeshUV::GetSeamSegments(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plDynamicArray<plVec3>& out_lineVertices)
{
  out_lineVertices.Clear();

  if (seams.IsEmpty())
    return;

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  for (const Link& link : links)
  {
    const plUInt32 uiIdA = mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
    const plUInt32 uiIdB = mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;

    if (uiIdA != uiIdB && seams.Contains(plBrushSeams::MakeKey(uiIdA, uiIdB)))
    {
      out_lineVertices.PushBack(link.m_vP0);
      out_lineVertices.PushBack(link.m_vP1);
    }
  }
}

//////////////////////////////////////////////////////////////////////////
// unwrapping

namespace plMeshUVInternal
{
  /// The unmirrored map of a face that shows world up as texture up (V grows downwards in textures) or, for
  /// floors and ceilings, brush X along U. U = down x n runs to the right seen from the front in the
  /// left-handed world (X forward, Y right, Z up).
  plMeshUVMap UprightMap(const plVec3& vNormal, const plVec3& vOrigin)
  {
    plVec3 vDown;

    if (plMath::Abs(vNormal.z) < 0.7f)
      vDown = plVec3(0, 0, -1);
    else
      vDown = plVec3(0, vNormal.z > 0.0f ? 1.0f : -1.0f, 0);

    vDown -= vNormal * vDown.Dot(vNormal);
    vDown.NormalizeIfNotZero(vNormal.GetOrthogonalVector().GetNormalized()).IgnoreResult();

    plMeshUVMap map;
    map.m_vV = vDown;
    map.m_vU = vDown.CrossRH(vNormal);
    map.m_vOffset = plVec2(-vOrigin.Dot(map.m_vU), -vOrigin.Dot(map.m_vV));
    return map;
  }

  /// Places face B against face A's map across the link: the shared segment keeps its UVs and B unfolds
  /// flat on the other side (both maps unmirrored).
  plMeshUVMap HingeMap(const plMeshUVMap& parent, const plVec3& vNormalB, const plVec3& p0, const plVec3& p1)
  {
    const plVec2 uv0 = parent.Evaluate(p0);
    const plVec2 uv1 = parent.Evaluate(p1);

    plVec3 a1 = p1 - p0;
    const float fLen3 = a1.GetLength();
    a1 /= plMath::Max(fLen3, 1e-12f);
    const plVec3 a2 = vNormalB.CrossRH(a1);

    plVec2 vDir = uv1 - uv0;
    const float fLenUV = vDir.GetLength();
    vDir /= plMath::Max(fLenUV, 1e-12f);
    const float s = fLenUV / plMath::Max(fLen3, 1e-12f);

    plMeshUVMap map;
    map.m_vU = (a1 * vDir.x - a2 * vDir.y) * s;
    map.m_vV = (a1 * vDir.y + a2 * vDir.x) * s;
    map.m_vOffset = uv0 - plVec2(p0.Dot(map.m_vU), p0.Dot(map.m_vV));
    return map;
  }

  /// Rigid unfold of one island over a spanning tree of its hinges. Returns true when every other hinge
  /// agrees as well (the island is developable and comes out without distortion).
  bool UnfoldIsland(const plEditableMesh& mesh, plArrayPtr<const Link> links, const plDynamicArray<plHybridArray<plUInt32, 8>>& linksOfFace, plArrayPtr<const plUInt32> islandFaces,
    const plHashSet<plUInt64>& seams, plHashTable<plUInt32, plMeshUVMap>& out_maps)
  {
    out_maps.Clear();

    plHashSet<plUInt32> inIsland;
    for (plUInt32 uiFace : islandFaces)
      inIsland.Insert(uiFace);

    auto isHinge = [&](const Link& link)
    {
      const plBrushFace& a = mesh.m_Faces[link.m_uiFaceA];
      const plBrushFace& b = mesh.m_Faces[link.m_uiFaceB];

      if (!inIsland.Contains(link.m_uiFaceA) || !inIsland.Contains(link.m_uiFaceB) || a.m_uiMaterialSlot != b.m_uiMaterialSlot)
        return false;

      return a.m_uiFaceId == b.m_uiFaceId || !seams.Contains(plBrushSeams::MakeKey(a.m_uiFaceId, b.m_uiFaceId));
    };

    float fExtent = 0.0f;
    plHashTable<plUInt32, plMeshUVMap> mapOfId;

    while (out_maps.GetCount() < islandFaces.GetCount())
    {
      // the largest face not placed yet roots the next component
      plUInt32 uiRoot = plInvalidIndex;
      float fRootArea = -1.0f;

      for (plUInt32 uiFace : islandFaces)
      {
        if (out_maps.Contains(uiFace))
          continue;

        const float fArea = mesh.ComputeFaceArea(uiFace);
        if (fArea > fRootArea + 1e-9f)
        {
          fRootArea = fArea;
          uiRoot = uiFace;
        }
      }

      if (uiRoot == plInvalidIndex)
        break;

      const plMeshUVMap* pIdMap = mapOfId.GetValue(mesh.m_Faces[uiRoot].m_uiFaceId);
      out_maps[uiRoot] = pIdMap ? *pIdMap : UprightMap(mesh.ComputeFaceNormal(uiRoot), mesh.m_Vertices[mesh.m_Faces[uiRoot].m_Corners[0]]);
      mapOfId[mesh.m_Faces[uiRoot].m_uiFaceId] = out_maps[uiRoot];

      plDynamicArray<plUInt32> queue;
      queue.PushBack(uiRoot);

      for (plUInt32 q = 0; q < queue.GetCount(); ++q)
      {
        const plUInt32 uiFace = queue[q];
        const plMeshUVMap parent = out_maps[uiFace];

        for (plUInt32 uiLink : linksOfFace[uiFace])
        {
          const Link& link = links[uiLink];

          if (!isHinge(link))
            continue;

          const plUInt32 uiOther = link.m_uiFaceA == uiFace ? link.m_uiFaceB : link.m_uiFaceA;

          if (out_maps.Contains(uiOther))
            continue;

          // faces of one id share a plane and one stored map
          if (const plMeshUVMap* pSameId = mapOfId.GetValue(mesh.m_Faces[uiOther].m_uiFaceId))
            out_maps[uiOther] = *pSameId;
          else
            out_maps[uiOther] = HingeMap(parent, mesh.ComputeFaceNormal(uiOther), link.m_vP0, link.m_vP1);

          mapOfId[mesh.m_Faces[uiOther].m_uiFaceId] = out_maps[uiOther];
          queue.PushBack(uiOther);
        }
      }
    }

    for (plUInt32 uiFace : islandFaces)
    {
      for (plUInt32 uiCorner : mesh.m_Faces[uiFace].m_Corners)
      {
        const plVec2 uv = out_maps[uiFace].Evaluate(mesh.m_Vertices[uiCorner]);
        fExtent = plMath::Max(fExtent, plMath::Abs(uv.x), plMath::Abs(uv.y));
      }
    }

    // every hinge outside the spanning tree must agree too
    const float fTolerance = 1e-4f + 1e-5f * fExtent;

    for (plUInt32 uiFace : islandFaces)
    {
      for (plUInt32 uiLink : linksOfFace[uiFace])
      {
        const Link& link = links[uiLink];

        if (link.m_uiFaceA != uiFace || !isHinge(link))
          continue;

        const plMeshUVMap& a = out_maps[link.m_uiFaceA];
        const plMeshUVMap& b = out_maps[link.m_uiFaceB];

        if ((a.Evaluate(link.m_vP0) - b.Evaluate(link.m_vP0)).GetLength() > fTolerance || (a.Evaluate(link.m_vP1) - b.Evaluate(link.m_vP1)).GetLength() > fTolerance)
          return false;
      }
    }

    return true;
  }

  /// Least-squares conformal map of one island (one vertex per corner position), solved with conjugate
  /// gradients on the normal equations. Two far-apart vertices are pinned at their 3D distance; the result
  /// is scaled to the island's 3D area. Returns false when the island has no boundary or the solve fails.
  bool SolveLscm(const plEditableMesh& mesh, plArrayPtr<const plUInt32> islandFaces, plMeshUVLayout& inout_layout)
  {
    plHashTable<plUInt64, plUInt32> vertexOfKey;
    plDynamicArray<plVec3> positions;
    plDynamicArray<plHybridArray<plUInt32, 8>> cornerVertex; // per island face

    for (plUInt32 uiFace : islandFaces)
    {
      auto& corners = cornerVertex.ExpandAndGetRef();

      for (plUInt32 uiCorner : mesh.m_Faces[uiFace].m_Corners)
      {
        const plVec3& p = mesh.m_Vertices[uiCorner];
        const plUInt64 uiKey = UvPositionKey(p);
        plUInt32 uiVertex = 0;

        if (!vertexOfKey.TryGetValue(uiKey, uiVertex))
        {
          uiVertex = positions.GetCount();
          vertexOfKey[uiKey] = uiVertex;
          positions.PushBack(p);
        }

        corners.PushBack(uiVertex);
      }
    }

    const plUInt32 uiNumVertices = positions.GetCount();

    if (uiNumVertices < 3)
      return false;

    // a closed island has no boundary to open up into a disc
    {
      plHashTable<plUInt64, plInt32> edgeUse;
      for (plUInt32 f = 0; f < islandFaces.GetCount(); ++f)
      {
        const auto& corners = cornerVertex[f];
        for (plUInt32 c = 0; c < corners.GetCount(); ++c)
        {
          const plUInt32 a = corners[c];
          const plUInt32 b = corners[(c + 1) % corners.GetCount()];
          edgeUse[(static_cast<plUInt64>(plMath::Max(a, b)) << 32) | plMath::Min(a, b)] += 1;
        }
      }

      bool bHasBoundary = false;
      for (auto it : edgeUse)
      {
        if (it.Value() == 1)
        {
          bHasBoundary = true;
          break;
        }
      }

      if (!bHasBoundary)
        return false;
    }

    // pins: the vertex farthest from vertex 0, and the one farthest from that
    plUInt32 uiPinA = 0, uiPinB = 0;
    {
      float fBest = -1.0f;
      for (plUInt32 i = 0; i < uiNumVertices; ++i)
      {
        const float d = (positions[i] - positions[0]).GetLengthSquared();
        if (d > fBest)
        {
          fBest = d;
          uiPinA = i;
        }
      }

      fBest = -1.0f;
      for (plUInt32 i = 0; i < uiNumVertices; ++i)
      {
        const float d = (positions[i] - positions[uiPinA]).GetLengthSquared();
        if (d > fBest)
        {
          fBest = d;
          uiPinB = i;
        }
      }
    }

    if (uiPinA == uiPinB)
      return false;

    const double fPinDistance = (positions[uiPinB] - positions[uiPinA]).GetLength();

    // unknown index of each vertex (u at i, v at i + free count); pins are fixed
    plDynamicArray<plInt32> unknownOf;
    unknownOf.SetCount(uiNumVertices, -1);
    plUInt32 uiFree = 0;
    for (plUInt32 i = 0; i < uiNumVertices; ++i)
    {
      if (i != uiPinA && i != uiPinB)
        unknownOf[i] = static_cast<plInt32>(uiFree++);
    }

    const double pinU[2] = {0.0, fPinDistance};
    const plUInt32 pins[2] = {uiPinA, uiPinB};

    // rows: two residuals per triangle, (u_x - v_y) and (u_y + v_x), weighted by sqrt(area)
    struct Entry
    {
      plUInt32 m_uiCol;
      double m_fValue;
    };

    plDynamicArray<plUInt32> rowStart;
    plDynamicArray<Entry> entries;
    plDynamicArray<double> rhs;

    plDynamicArray<plUInt32> cornerTriangles;

    for (plUInt32 f = 0; f < islandFaces.GetCount(); ++f)
    {
      const plUInt32 uiFace = islandFaces[f];
      mesh.TriangulateFace(uiFace, cornerTriangles);

      const UvFaceFrame frame = MakeUvFaceFrame(mesh, uiFace);

      for (plUInt32 t = 0; t + 2 < cornerTriangles.GetCount(); t += 3)
      {
        plUInt32 vtx[3];
        plVec2 q[3];

        for (int k = 0; k < 3; ++k)
        {
          vtx[k] = cornerVertex[f][cornerTriangles[t + k]];
          q[k] = frame.ToLocal(positions[vtx[k]]);
        }

        const double fDoubleArea = static_cast<double>(q[1].x - q[0].x) * (q[2].y - q[0].y) - static_cast<double>(q[1].y - q[0].y) * (q[2].x - q[0].x);

        if (plMath::Abs(fDoubleArea) < 1e-14)
          continue;

        const double w = plMath::Sqrt(plMath::Abs(fDoubleArea) * 0.5);

        // gradients of the barycentric basis: perp(opposite edge) / (2A)
        double gx[3], gy[3];
        for (int k = 0; k < 3; ++k)
        {
          const plVec2& a = q[(k + 1) % 3];
          const plVec2& b = q[(k + 2) % 3];
          gx[k] = -(static_cast<double>(b.y) - a.y) / fDoubleArea;
          gy[k] = (static_cast<double>(b.x) - a.x) / fDoubleArea;
        }

        for (int r = 0; r < 2; ++r)
        {
          rowStart.PushBack(entries.GetCount());
          double fRhs = 0.0;

          for (int k = 0; k < 3; ++k)
          {
            // r = 0: u_x - v_y   r = 1: u_y + v_x
            const double cu = w * (r == 0 ? gx[k] : gy[k]);
            const double cv = w * (r == 0 ? -gy[k] : gx[k]);

            const plInt32 iUnknown = unknownOf[vtx[k]];

            if (iUnknown >= 0)
            {
              entries.PushBack({static_cast<plUInt32>(iUnknown), cu});
              entries.PushBack({static_cast<plUInt32>(iUnknown) + uiFree, cv});
            }
            else
            {
              const double fPinU = vtx[k] == pins[0] ? pinU[0] : pinU[1];
              fRhs -= cu * fPinU; // pinned v is 0
            }
          }

          rhs.PushBack(fRhs);
        }
      }
    }

    rowStart.PushBack(entries.GetCount());

    const plUInt32 uiRows = rhs.GetCount();
    const plUInt32 uiCols = 2 * uiFree;

    if (uiRows == 0)
      return false;

    plDynamicArray<double> x, r, s, p, qv;
    x.SetCount(uiCols, 0.0);

    // start from the best-fit planar projection, scaled onto the pins
    {
      plVec3 vNormal = plVec3::MakeZero();
      for (plUInt32 uiFace : islandFaces)
        vNormal += mesh.ComputeFaceNormal(uiFace) * mesh.ComputeFaceArea(uiFace);
      vNormal.NormalizeIfNotZero(plVec3(0, 0, 1)).IgnoreResult();

      plVec3 vT = positions[uiPinB] - positions[uiPinA];
      vT -= vNormal * vT.Dot(vNormal);
      vT.NormalizeIfNotZero(vNormal.GetOrthogonalVector().GetNormalized()).IgnoreResult();
      const plVec3 vB = vNormal.CrossRH(vT);

      for (plUInt32 i = 0; i < uiNumVertices; ++i)
      {
        if (unknownOf[i] < 0)
          continue;

        const plVec3 d = positions[i] - positions[uiPinA];
        x[unknownOf[i]] = d.Dot(vT);
        x[unknownOf[i] + uiFree] = d.Dot(vB);
      }
    }

    auto mulA = [&](const plDynamicArray<double>& in, plDynamicArray<double>& out)
    {
      out.SetCount(uiRows);
      for (plUInt32 row = 0; row < uiRows; ++row)
      {
        double sum = 0.0;
        for (plUInt32 e = rowStart[row]; e < rowStart[row + 1]; ++e)
          sum += entries[e].m_fValue * in[entries[e].m_uiCol];
        out[row] = sum;
      }
    };

    auto mulAt = [&](const plDynamicArray<double>& in, plDynamicArray<double>& out)
    {
      out.Clear();
      out.SetCount(uiCols, 0.0);
      for (plUInt32 row = 0; row < uiRows; ++row)
      {
        for (plUInt32 e = rowStart[row]; e < rowStart[row + 1]; ++e)
          out[entries[e].m_uiCol] += entries[e].m_fValue * in[row];
      }
    };

    auto dot = [](const plDynamicArray<double>& a, const plDynamicArray<double>& b)
    {
      double sum = 0.0;
      for (plUInt32 i = 0; i < a.GetCount(); ++i)
        sum += a[i] * b[i];
      return sum;
    };

    if (uiCols > 0)
    {
      // CGLS
      mulA(x, r);
      for (plUInt32 i = 0; i < uiRows; ++i)
        r[i] = rhs[i] - r[i];

      mulAt(r, s);
      p = s;
      double fGamma = dot(s, s);
      const double fGamma0 = fGamma;
      const plUInt32 uiMaxIterations = plMath::Min<plUInt32>(20000, 4 * uiCols + 200);

      for (plUInt32 it = 0; it < uiMaxIterations && fGamma > 1e-24 * plMath::Max(fGamma0, 1e-30); ++it)
      {
        mulA(p, qv);
        const double fQQ = dot(qv, qv);

        if (fQQ <= 0.0)
          break;

        const double fAlpha = fGamma / fQQ;

        for (plUInt32 i = 0; i < uiCols; ++i)
          x[i] += fAlpha * p[i];

        for (plUInt32 i = 0; i < uiRows; ++i)
          r[i] -= fAlpha * qv[i];

        mulAt(r, s);
        const double fGammaNew = dot(s, s);
        const double fBeta = fGammaNew / fGamma;
        fGamma = fGammaNew;

        for (plUInt32 i = 0; i < uiCols; ++i)
          p[i] = s[i] + fBeta * p[i];
      }
    }

    plDynamicArray<plVec2> vertexUV;
    vertexUV.SetCount(uiNumVertices);

    for (plUInt32 i = 0; i < uiNumVertices; ++i)
    {
      if (unknownOf[i] >= 0)
        vertexUV[i] = plVec2(static_cast<float>(x[unknownOf[i]]), static_cast<float>(x[unknownOf[i] + uiFree]));
      else
        vertexUV[i] = plVec2(static_cast<float>(i == pins[0] ? pinU[0] : pinU[1]), 0.0f);

      if (!vertexUV[i].IsValid())
        return false;
    }

    // scale to the 3D area, then check that nothing folded over
    float fArea3D = 0.0f, fAreaUV = 0.0f;
    for (plUInt32 f = 0; f < islandFaces.GetCount(); ++f)
    {
      plHybridArray<plVec2, 16> poly;
      for (plUInt32 uiVertex : cornerVertex[f])
        poly.PushBack(vertexUV[uiVertex]);

      fArea3D += mesh.ComputeFaceArea(islandFaces[f]);
      fAreaUV += plMath::Abs(UvPolygonArea(poly));
    }

    if (fAreaUV < 1e-12f)
      return false;

    const float fScale = plMath::Sqrt(fArea3D / fAreaUV);

    for (plUInt32 f = 0; f < islandFaces.GetCount(); ++f)
    {
      const plUInt32 uiFace = islandFaces[f];
      auto& uvs = inout_layout.m_FaceUVs[uiFace];
      uvs.SetCount(static_cast<plUInt16>(cornerVertex[f].GetCount()));

      for (plUInt32 c = 0; c < cornerVertex[f].GetCount(); ++c)
        uvs[c] = vertexUV[cornerVertex[f][c]] * fScale;

      // unmirrored faces have a positive Jacobian against their frame
      mesh.TriangulateFace(uiFace, cornerTriangles);
      const UvFaceFrame frame = MakeUvFaceFrame(mesh, uiFace);

      for (plUInt32 t = 0; t + 2 < cornerTriangles.GetCount(); t += 3)
      {
        const plVec2 q0 = frame.ToLocal(mesh.m_Vertices[mesh.m_Faces[uiFace].m_Corners[cornerTriangles[t]]]);
        const plVec2 q1 = frame.ToLocal(mesh.m_Vertices[mesh.m_Faces[uiFace].m_Corners[cornerTriangles[t + 1]]]);
        const plVec2 q2 = frame.ToLocal(mesh.m_Vertices[mesh.m_Faces[uiFace].m_Corners[cornerTriangles[t + 2]]]);
        const plVec2 u0 = uvs[cornerTriangles[t]], u1 = uvs[cornerTriangles[t + 1]], u2 = uvs[cornerTriangles[t + 2]];

        const float fLocal = (q1 - q0).x * (q2 - q0).y - (q1 - q0).y * (q2 - q0).x;
        const float fUV = (u1 - u0).x * (u2 - u0).y - (u1 - u0).y * (u2 - u0).x;

        if (plMath::Abs(fLocal) > 1e-10f && fLocal * fUV <= 0.0f)
          return false;
      }
    }

    return true;
  }

  /// Rotates an island so world up reads as texture up on its walls (or brush X along U for flat islands).
  void OrientUpright(const plEditableMesh& mesh, plArrayPtr<const plUInt32> islandFaces, plMeshUVLayout& inout_layout)
  {
    plVec2 vUp = plVec2::MakeZero();
    plVec2 vAlongX = plVec2::MakeZero();

    for (plUInt32 uiFace : islandFaces)
    {
      float fError = 0.0f;
      const plMeshUVMap map = plMeshUV::FitAffine(mesh, plArrayPtr<const plUInt32>(&uiFace, 1), inout_layout, fError);
      const plVec3 vNormal = mesh.ComputeFaceNormal(uiFace);
      const float fArea = mesh.ComputeFaceArea(uiFace);

      plVec3 vUp3 = plVec3(0, 0, 1) - vNormal * vNormal.z;
      if (vUp3.GetLengthSquared() > 0.25f)
      {
        vUp3.Normalize();
        plVec2 d(vUp3.Dot(map.m_vU), vUp3.Dot(map.m_vV));
        if (d.NormalizeIfNotZero().Succeeded())
          vUp += d * fArea;
      }

      plVec3 vX3 = plVec3(1, 0, 0) - vNormal * vNormal.x;
      if (vX3.GetLengthSquared() > 0.25f)
      {
        vX3.Normalize();
        plVec2 d(vX3.Dot(map.m_vU), vX3.Dot(map.m_vV));
        if (d.NormalizeIfNotZero().Succeeded())
          vAlongX += d * fArea;
      }
    }

    plAngle rotation;

    if (vUp.GetLengthSquared() > 1e-8f)
    {
      // texture up is -V
      rotation = plMath::ATan2(-1.0f, 0.0f) - plMath::ATan2(vUp.y, vUp.x);
    }
    else if (vAlongX.GetLengthSquared() > 1e-8f)
    {
      rotation = -plMath::ATan2(vAlongX.y, vAlongX.x);
    }
    else
    {
      return;
    }

    plMeshUV::TransformFaces(islandFaces, plMeshUVTransform::MakeRotation(rotation, plVec2::MakeZero()), inout_layout);
  }

  /// Lays islands out in shelves from a start point, in island order.
  void ArrangeIslands(plArrayPtr<const plDynamicArray<plUInt32>> islands, const plVec2& vStart, plMeshUVLayout& inout_layout)
  {
    float fArea = 0.0f, fMaxWidth = 0.0f, fMaxDim = 0.0f;

    for (const auto& faces : islands)
    {
      plVec2 vMin, vMax;
      UvBounds(faces, inout_layout, vMin, vMax);
      fArea += (vMax.x - vMin.x) * (vMax.y - vMin.y);
      fMaxWidth = plMath::Max(fMaxWidth, vMax.x - vMin.x);
      fMaxDim = plMath::Max(fMaxDim, vMax.x - vMin.x, vMax.y - vMin.y);
    }

    const float fGap = plMath::Max(0.01f, fMaxDim * 0.05f);
    const float fRowWidth = plMath::Max(fMaxWidth, plMath::Sqrt(fArea) * 1.6f);

    float fX = vStart.x, fY = vStart.y, fRowHeight = 0.0f;

    for (const auto& faces : islands)
    {
      plVec2 vMin, vMax;
      UvBounds(faces, inout_layout, vMin, vMax);
      const float w = vMax.x - vMin.x;
      const float h = vMax.y - vMin.y;

      if (fX > vStart.x && fX + w > vStart.x + fRowWidth)
      {
        fX = vStart.x;
        fY += fRowHeight + fGap;
        fRowHeight = 0.0f;
      }

      plMeshUV::TransformFaces(faces, plMeshUVTransform::MakeTranslation(plVec2(fX, fY) - vMin), inout_layout);

      fX += w + fGap;
      fRowHeight = plMath::Max(fRowHeight, h);
    }
  }
} // namespace plMeshUVInternal

void plMeshUV::Unwrap(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plUInt32> expanded;
  ExpandByFaceId(mesh, faces, expanded);

  if (expanded.IsEmpty())
    return;

  if (inout_layout.m_FaceUVs.GetCount() != mesh.m_Faces.GetCount())
    ComputeLayout(mesh, nullptr, inout_layout);

  // a whole-brush unwrap starts at the origin, a partial one where those faces were
  plUInt32 uiRenderedFaces = 0;
  for (const plBrushFace& face : mesh.m_Faces)
    uiRenderedFaces += IsInternal(face) ? 0 : 1;

  plVec2 vStart = plVec2::MakeZero();
  if (expanded.GetCount() < uiRenderedFaces)
  {
    plVec2 vMax;
    UvBounds(expanded, inout_layout, vStart, vMax);
  }

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  plDynamicArray<plHybridArray<plUInt32, 8>> linksOfFace;
  BuildLinksOfFace(mesh, links, linksOfFace);

  plDynamicArray<bool> listed;
  listed.SetCount(mesh.m_Faces.GetCount(), false);
  for (plUInt32 uiFace : expanded)
    listed[uiFace] = true;

  plMeshUVIslands islands;
  BuildSeamIslandsOver(mesh, links, seams, &listed, islands);

  plDynamicArray<plDynamicArray<plUInt32>> placed;
  plHashTable<plUInt32, plMeshUVMap> maps;

  for (const auto& islandFaces : islands.m_Faces)
  {
    if (!listed[islandFaces[0]])
      continue;

    const bool bDevelopable = UnfoldIsland(mesh, links, linksOfFace, islandFaces, seams, maps);

    bool bSolved = false;

    if (!bDevelopable)
    {
      bSolved = SolveLscm(mesh, islandFaces, inout_layout);

      if (bSolved)
        OrientUpright(mesh, islandFaces, inout_layout);
    }

    if (!bSolved)
    {
      // developable, or closed / unsolvable: the rigid unfold (its loose hinges become cuts)
      for (plUInt32 uiFace : islandFaces)
      {
        const plMeshUVMap& map = maps[uiFace];
        auto& uvs = inout_layout.m_FaceUVs[uiFace];
        uvs.SetCount(static_cast<plUInt16>(mesh.m_Faces[uiFace].m_Corners.GetCount()));

        for (plUInt32 c = 0; c < mesh.m_Faces[uiFace].m_Corners.GetCount(); ++c)
          uvs[c] = map.Evaluate(mesh.m_Vertices[mesh.m_Faces[uiFace].m_Corners[c]]);
      }
    }

    placed.PushBack(islandFaces);
  }

  ArrangeIslands(placed, vStart, inout_layout);
}

void plMeshUV::Project(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVProjection::Enum projection, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plUInt32> expanded;
  ExpandByFaceId(mesh, faces, expanded);

  if (expanded.IsEmpty())
    return;

  if (inout_layout.m_FaceUVs.GetCount() != mesh.m_Faces.GetCount())
    ComputeLayout(mesh, nullptr, inout_layout);

  plVec2 vStart, vOldMax;
  UvBounds(expanded, inout_layout, vStart, vOldMax);

  auto writeMap = [&](plUInt32 uiFace, const plMeshUVMap& map)
  {
    auto& uvs = inout_layout.m_FaceUVs[uiFace];
    uvs.SetCount(static_cast<plUInt16>(mesh.m_Faces[uiFace].m_Corners.GetCount()));
    for (plUInt32 c = 0; c < mesh.m_Faces[uiFace].m_Corners.GetCount(); ++c)
      uvs[c] = map.Evaluate(mesh.m_Vertices[mesh.m_Faces[uiFace].m_Corners[c]]);
  };

  if (projection == plMeshUVProjection::Planar)
  {
    plVec3 vNormal = plVec3::MakeZero();
    for (plUInt32 uiFace : expanded)
      vNormal += mesh.ComputeFaceNormal(uiFace) * mesh.ComputeFaceArea(uiFace);
    vNormal.NormalizeIfNotZero(plVec3(0, 0, 1)).IgnoreResult();

    const plMeshUVMap map = UprightMap(vNormal, plVec3::MakeZero());
    for (plUInt32 uiFace : expanded)
      writeMap(uiFace, map);
  }
  else if (projection == plMeshUVProjection::Box)
  {
    for (plUInt32 uiFace : expanded)
    {
      const plVec3 n = mesh.ComputeFaceNormal(uiFace);
      const plVec3 vAbs(plMath::Abs(n.x), plMath::Abs(n.y), plMath::Abs(n.z));

      plVec3 vAxis;
      if (vAbs.z >= vAbs.x && vAbs.z >= vAbs.y)
        vAxis = plVec3(0, 0, n.z >= 0 ? 1.0f : -1.0f);
      else if (vAbs.x >= vAbs.y)
        vAxis = plVec3(n.x >= 0 ? 1.0f : -1.0f, 0, 0);
      else
        vAxis = plVec3(0, n.y >= 0 ? 1.0f : -1.0f, 0);

      writeMap(uiFace, UprightMap(vAxis, plVec3::MakeZero()));
    }
  }
  else
  {
    // unrolled around the up axis through the faces' centre; side faces in angle order, caps from above
    plBoundingBox bounds = plBoundingBox::MakeInvalid();
    for (plUInt32 uiFace : expanded)
      for (plUInt32 uiCorner : mesh.m_Faces[uiFace].m_Corners)
        bounds.ExpandToInclude(mesh.m_Vertices[uiCorner]);

    const plVec3 vAxisCenter = bounds.GetCenter();

    struct Side
    {
      plUInt32 m_uiFace;
      float m_fAngle;
    };

    plDynamicArray<Side> sides;
    plDynamicArray<plUInt32> caps;

    for (plUInt32 uiFace : expanded)
    {
      const plVec3 n = mesh.ComputeFaceNormal(uiFace);

      if (plMath::Abs(n.z) >= 0.7f)
      {
        caps.PushBack(uiFace);
        continue;
      }

      const plVec3 c = mesh.ComputeFaceCenter(uiFace) - vAxisCenter;
      sides.PushBack({uiFace, plMath::ATan2(c.y, c.x).GetRadian()});
    }

    // a wall's U runs towards smaller angles, so the strip goes round that way
    sides.Sort([](const Side& a, const Side& b) { return a.m_fAngle > b.m_fAngle || (a.m_fAngle == b.m_fAngle && a.m_uiFace < b.m_uiFace); });

    float fCursor = 0.0f;
    float fMaxZ = bounds.m_vMax.z;

    for (const Side& side : sides)
    {
      plMeshUVMap map = UprightMap(mesh.ComputeFaceNormal(side.m_uiFace), plVec3::MakeZero());

      // V is -z everywhere, so all walls share one v; U runs on from the previous face
      float fMinU = plMath::MaxValue<float>(), fMaxU = -plMath::MaxValue<float>();
      for (plUInt32 uiCorner : mesh.m_Faces[side.m_uiFace].m_Corners)
      {
        const float u = mesh.m_Vertices[uiCorner].Dot(map.m_vU);
        fMinU = plMath::Min(fMinU, u);
        fMaxU = plMath::Max(fMaxU, u);
      }

      // v = maxZ - z puts the top edge at v = 0
      map.m_vOffset = plVec2(fCursor - fMinU, fMaxZ);
      writeMap(side.m_uiFace, map);
      fCursor += fMaxU - fMinU;
    }

    for (plUInt32 uiFace : caps)
    {
      writeMap(uiFace, UprightMap(mesh.ComputeFaceNormal(uiFace), vAxisCenter));
    }

    // caps go beside the strip
    if (!caps.IsEmpty())
    {
      plDynamicArray<plDynamicArray<plUInt32>> capIslands;
      for (plUInt32 uiFace : caps)
        capIslands.ExpandAndGetRef().PushBack(uiFace);

      plVec2 vStripMin, vStripMax;
      plDynamicArray<plUInt32> stripFaces;
      for (const Side& side : sides)
        stripFaces.PushBack(side.m_uiFace);
      UvBounds(stripFaces, inout_layout, vStripMin, vStripMax);

      ArrangeIslands(capIslands, plVec2(sides.IsEmpty() ? 0.0f : vStripMax.x + 0.1f, 0.0f), inout_layout);
    }
  }

  plVec2 vNewMin, vNewMax;
  UvBounds(expanded, inout_layout, vNewMin, vNewMax);
  TransformFaces(expanded, plMeshUVTransform::MakeTranslation(vStart - vNewMin), inout_layout);
}

//////////////////////////////////////////////////////////////////////////
// packing

namespace plMeshUVInternal
{
  /// Fallback packer: shelves in the unit square, tall islands turned on their side, the largest uniform
  /// scale that fits found by bisection.
  bool ShelfPack(plArrayPtr<const PackIsland> islands, const plMeshUVPackOptions& options, plDynamicArray<plMeshUVTransform>& out_transforms)
  {
    const float fMargin = options.m_fMarginTexels / plMath::Max<float>(1.0f, static_cast<float>(options.m_uiResolution));

    struct Item
    {
      plUInt32 m_uiIsland;
      plMeshUVTransform m_Base; ///< moves the island's bounds to the origin (rotated when tall)
      float m_fWidth;
      float m_fHeight;
    };

    plDynamicArray<Item> items;

    for (plUInt32 i = 0; i < islands.GetCount(); ++i)
    {
      plVec2 vMin(plMath::MaxValue<float>()), vMax(-plMath::MaxValue<float>());
      for (const plVec2& p : islands[i].m_Triangles)
      {
        vMin = vMin.CompMin(p);
        vMax = vMax.CompMax(p);
      }

      if (islands[i].m_Triangles.IsEmpty())
        vMin = vMax = plVec2::MakeZero();

      Item item;
      item.m_uiIsland = i;
      item.m_fWidth = vMax.x - vMin.x;
      item.m_fHeight = vMax.y - vMin.y;
      item.m_Base = plMeshUVTransform::MakeTranslation(-vMin);

      if (options.m_bRotate && item.m_fHeight > item.m_fWidth * 1.05f)
      {
        // a quarter turn, then back into the positive quadrant
        const plMeshUVTransform rot = plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(90.0f), plVec2::MakeZero());
        item.m_Base = item.m_Base.Then(rot).Then(plMeshUVTransform::MakeTranslation(plVec2(item.m_fHeight, 0.0f)));
        plMath::Swap(item.m_fWidth, item.m_fHeight);
      }

      items.PushBack(item);
    }

    items.Sort([](const Item& a, const Item& b) { return a.m_fHeight > b.m_fHeight || (a.m_fHeight == b.m_fHeight && a.m_uiIsland < b.m_uiIsland); });

    plDynamicArray<plVec2> positions;

    auto place = [&](float fScale) -> bool
    {
      positions.Clear();
      float x = fMargin, y = fMargin, fRow = 0.0f;

      for (const Item& item : items)
      {
        const float w = item.m_fWidth * fScale;
        const float h = item.m_fHeight * fScale;

        if (w > 1.0f - 2.0f * fMargin)
          return false;

        if (x + w > 1.0f - fMargin + 1e-6f)
        {
          x = fMargin;
          y += fRow + 2.0f * fMargin;
          fRow = 0.0f;
        }

        positions.PushBack(plVec2(x, y));
        x += w + 2.0f * fMargin;
        fRow = plMath::Max(fRow, h);
      }

      return y + fRow <= 1.0f - fMargin + 1e-6f;
    };

    float fLo = 0.0f, fHi = 1e6f;
    for (int it = 0; it < 80; ++it)
    {
      const float fMid = (fLo + fHi) * 0.5f;
      if (place(fMid))
        fLo = fMid;
      else
        fHi = fMid;
    }

    if (fLo <= 0.0f || !place(fLo))
      return false;

    out_transforms.Clear();
    out_transforms.SetCount(islands.GetCount());

    for (plUInt32 i = 0; i < items.GetCount(); ++i)
    {
      out_transforms[items[i].m_uiIsland] = items[i].m_Base.Then(plMeshUVTransform::MakeScale(plVec2(fLo), plVec2::MakeZero())).Then(plMeshUVTransform::MakeTranslation(positions[i]));
    }

    return true;
  }
} // namespace plMeshUVInternal

plStatus plMeshUV::Pack(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, const plMeshUVPackOptions& options, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plUInt32> expanded;
  ExpandByFaceId(mesh, faces, expanded);

  plDynamicArray<plDynamicArray<plUInt32>> islands;
  SelectLayoutIslands(mesh, inout_layout, expanded, islands);

  if (islands.IsEmpty())
    return plStatus("Nothing to pack.");

  plDynamicArray<PackIsland> packIslands;
  plDynamicArray<plUInt32> cornerTriangles;

  for (const auto& islandFaces : islands)
  {
    PackIsland& packIsland = packIslands.ExpandAndGetRef();

    for (plUInt32 uiFace : islandFaces)
    {
      mesh.TriangulateFace(uiFace, cornerTriangles);

      for (plUInt32 c : cornerTriangles)
        packIsland.m_Triangles.PushBack(inout_layout.m_FaceUVs[uiFace][c]);
    }
  }

  plDynamicArray<plMeshUVTransform> transforms;

  // xatlas first; when its turned charts do not fit once made exact, without turning; then the shelf packer
  plMeshUVPackOptions unturned = options;
  unturned.m_bRotate = false;

  const bool bPacked = PackWithAtlas(packIslands, options, transforms) || (options.m_bRotate && PackWithAtlas(packIslands, unturned, transforms)) ||
                       ShelfPack(packIslands, options, transforms);
  if (!bPacked)
    return plStatus("The islands do not fit into the texture.");

  for (plUInt32 i = 0; i < islands.GetCount(); ++i)
  {
    TransformFaces(islands[i], transforms[i], inout_layout);
  }

  return plStatus(PL_SUCCESS);
}

//////////////////////////////////////////////////////////////////////////
// island tools

void plMeshUV::TransformFaces(plArrayPtr<const plUInt32> faces, const plMeshUVTransform& transform, plMeshUVLayout& inout_layout)
{
  for (plUInt32 uiFace : faces)
  {
    for (plVec2& uv : inout_layout.m_FaceUVs[uiFace])
      uv = transform.Apply(uv);
  }
}

void plMeshUV::GetBounds(plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout, plVec2& out_vMin, plVec2& out_vMax)
{
  UvBounds(faces, layout, out_vMin, out_vMax);
}

void plMeshUV::Align(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, AlignMode::Enum mode, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plDynamicArray<plUInt32>> islands;
  SelectLayoutIslands(mesh, inout_layout, faces, islands);

  plDynamicArray<plUInt32> all;
  for (const auto& island : islands)
    all.PushBackRange(island);

  plVec2 vAllMin, vAllMax;
  UvBounds(all, inout_layout, vAllMin, vAllMax);

  for (const auto& island : islands)
  {
    plVec2 vMin, vMax;
    UvBounds(island, inout_layout, vMin, vMax);

    plVec2 vDelta = plVec2::MakeZero();

    switch (mode)
    {
      case AlignMode::MinU:
        vDelta.x = vAllMin.x - vMin.x;
        break;
      case AlignMode::CenterU:
        vDelta.x = (vAllMin.x + vAllMax.x) * 0.5f - (vMin.x + vMax.x) * 0.5f;
        break;
      case AlignMode::MaxU:
        vDelta.x = vAllMax.x - vMax.x;
        break;
      case AlignMode::MinV:
        vDelta.y = vAllMin.y - vMin.y;
        break;
      case AlignMode::CenterV:
        vDelta.y = (vAllMin.y + vAllMax.y) * 0.5f - (vMin.y + vMax.y) * 0.5f;
        break;
      case AlignMode::MaxV:
        vDelta.y = vAllMax.y - vMax.y;
        break;
    }

    TransformFaces(island, plMeshUVTransform::MakeTranslation(vDelta), inout_layout);
  }
}

void plMeshUV::Straighten(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plDynamicArray<plUInt32>> islands;
  SelectLayoutIslands(mesh, inout_layout, faces, islands);

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  plDynamicArray<plHybridArray<plUInt32, 8>> linksOfFace;
  BuildLinksOfFace(mesh, links, linksOfFace);

  for (const auto& island : islands)
  {
    plHashSet<plUInt32> inIsland;
    for (plUInt32 uiFace : island)
      inIsland.Insert(uiFace);

    plVec2 vLongest = plVec2::MakeZero();

    for (plUInt32 uiFace : island)
    {
      const plUInt32 n = mesh.m_Faces[uiFace].m_Corners.GetCount();

      for (plUInt32 c = 0; c < n; ++c)
      {
        bool bInner = false;
        for (plUInt32 uiLink : linksOfFace[uiFace])
        {
          const Link& link = links[uiLink];
          const bool bThisEdge = (link.m_uiFaceA == uiFace && link.m_uiCornerA == c) || (link.m_uiFaceB == uiFace && link.m_uiCornerB == c);
          const plUInt32 uiOther = link.m_uiFaceA == uiFace ? link.m_uiFaceB : link.m_uiFaceA;

          if (bThisEdge && inIsland.Contains(uiOther) && LinkUVsMatch(inout_layout, link))
          {
            bInner = true;
            break;
          }
        }

        if (bInner)
          continue;

        const plVec2 d = inout_layout.m_FaceUVs[uiFace][(c + 1) % n] - inout_layout.m_FaceUVs[uiFace][c];
        if (d.GetLengthSquared() > vLongest.GetLengthSquared())
          vLongest = d;
      }
    }

    if (vLongest.IsZero(1e-9f))
      continue;

    const float fAngle = plMath::ATan2(vLongest.y, vLongest.x).GetDegree();
    const float fTarget = plMath::Round(fAngle / 90.0f) * 90.0f;

    TransformFaces(island, plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(fTarget - fAngle), UvCenter(island, inout_layout)), inout_layout);
  }
}

void plMeshUV::FitToUnit(plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout)
{
  plVec2 vMin, vMax;
  UvBounds(faces, inout_layout, vMin, vMax);

  const float fSize = plMath::Max(vMax.x - vMin.x, vMax.y - vMin.y);

  if (fSize < 1e-9f)
    return;

  const float fScale = 0.96f / fSize;
  TransformFaces(faces, plMeshUVTransform::MakeTranslation(-vMin).Then(plMeshUVTransform::MakeScale(plVec2(fScale), plVec2::MakeZero())).Then(plMeshUVTransform::MakeTranslation(plVec2(0.02f))), inout_layout);
}

float plMeshUV::ComputeFaceDensity(const plEditableMesh& mesh, plUInt32 uiFace, const plMeshUVLayout& layout)
{
  return UvDensity(mesh, plArrayPtr<const plUInt32>(&uiFace, 1), layout);
}

void plMeshUV::SetTexelDensity(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, float fTexelsPerUnit, plUInt32 uiResolution, plMeshUVLayout& inout_layout)
{
  const float fTarget = fTexelsPerUnit / plMath::Max<float>(1.0f, static_cast<float>(uiResolution));

  plDynamicArray<plDynamicArray<plUInt32>> islands;
  SelectLayoutIslands(mesh, inout_layout, faces, islands);

  for (const auto& island : islands)
  {
    const float fDensity = UvDensity(mesh, island, inout_layout);

    if (fDensity > 1e-12f)
      TransformFaces(island, plMeshUVTransform::MakeScale(plVec2(fTarget / fDensity), UvCenter(island, inout_layout)), inout_layout);
  }
}

void plMeshUV::NormalizeDensity(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout)
{
  plDynamicArray<plDynamicArray<plUInt32>> islands;
  SelectLayoutIslands(mesh, inout_layout, faces, islands);

  plDynamicArray<plUInt32> all;
  for (const auto& island : islands)
    all.PushBackRange(island);

  const float fTarget = UvDensity(mesh, all, inout_layout);

  for (const auto& island : islands)
  {
    const float fDensity = UvDensity(mesh, island, inout_layout);

    if (fDensity > 1e-12f)
      TransformFaces(island, plMeshUVTransform::MakeScale(plVec2(fTarget / fDensity), UvCenter(island, inout_layout)), inout_layout);
  }
}

void plMeshUV::Stitch(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout)
{
  plMeshUVIslands all;
  BuildLayoutIslands(mesh, inout_layout, all);

  plDynamicArray<plUInt32> expanded;
  ExpandByFaceId(mesh, faces, expanded);

  plDynamicArray<bool> moving;
  moving.SetCount(all.m_Faces.GetCount(), false);
  for (plUInt32 uiFace : expanded)
  {
    if (all.m_IslandOfFace[uiFace] != plInvalidIndex)
      moving[all.m_IslandOfFace[uiFace]] = true;
  }

  plDynamicArray<Link> links;
  BuildLinks(mesh, links);

  for (plUInt32 uiIsland = 0; uiIsland < all.m_Faces.GetCount(); ++uiIsland)
  {
    if (!moving[uiIsland])
      continue;

    // the longest shared edge with an island that stays put
    const Link* pBest = nullptr;
    bool bBestIsA = true;
    float fBestLength = 0.0f;

    for (const Link& link : links)
    {
      const plUInt32 uiIslandA = all.m_IslandOfFace[link.m_uiFaceA];
      const plUInt32 uiIslandB = all.m_IslandOfFace[link.m_uiFaceB];
      const float fLength = (link.m_vP1 - link.m_vP0).GetLength();

      if (uiIslandA == uiIsland && uiIslandB != uiIsland && !moving[uiIslandB] && fLength > fBestLength)
      {
        pBest = &link;
        bBestIsA = true;
        fBestLength = fLength;
      }
      else if (uiIslandB == uiIsland && uiIslandA != uiIsland && !moving[uiIslandA] && fLength > fBestLength)
      {
        pBest = &link;
        bBestIsA = false;
        fBestLength = fLength;
      }
    }

    if (pBest == nullptr)
      continue;

    const Link& link = *pBest;
    const plVec2 vMine0 = bBestIsA ? EdgeUV(inout_layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA0) : EdgeUV(inout_layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB0);
    const plVec2 vMine1 = bBestIsA ? EdgeUV(inout_layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA1) : EdgeUV(inout_layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB1);
    const plVec2 vTheirs0 = bBestIsA ? EdgeUV(inout_layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB0) : EdgeUV(inout_layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA0);
    const plVec2 vTheirs1 = bBestIsA ? EdgeUV(inout_layout, link.m_uiFaceB, link.m_uiCornerB, link.m_fB1) : EdgeUV(inout_layout, link.m_uiFaceA, link.m_uiCornerA, link.m_fA1);

    // rotation and uniform scale taking my edge onto theirs
    const plVec2 vMineDir = vMine1 - vMine0;
    const plVec2 vTheirsDir = vTheirs1 - vTheirs0;
    const float fMineLength = vMineDir.GetLength();

    if (fMineLength < 1e-9f)
      continue;

    const plAngle rotation = plMath::ATan2(vTheirsDir.y, vTheirsDir.x) - plMath::ATan2(vMineDir.y, vMineDir.x);
    const float fScale = vTheirsDir.GetLength() / fMineLength;

    const plMeshUVTransform transform = plMeshUVTransform::MakeTranslation(-vMine0)
                                          .Then(plMeshUVTransform::MakeRotation(rotation, plVec2::MakeZero()))
                                          .Then(plMeshUVTransform::MakeScale(plVec2(fScale), plVec2::MakeZero()))
                                          .Then(plMeshUVTransform::MakeTranslation(vTheirs0));

    TransformFaces(all.m_Faces[uiIsland], transform, inout_layout);

    // once joined, it anchors the next ones
    moving[uiIsland] = false;
  }
}

//////////////////////////////////////////////////////////////////////////
// checks

namespace plMeshUVInternal
{
  bool UvTrianglesOverlap(const plVec2* a, const plVec2* b)
  {
    // separating axis test on two triangles; touching does not count
    const plVec2* tris[2] = {a, b};

    for (int t = 0; t < 2; ++t)
    {
      for (int e = 0; e < 3; ++e)
      {
        const plVec2 p = tris[t][e];
        const plVec2 q = tris[t][(e + 1) % 3];
        const plVec2 vAxis(-(q.y - p.y), q.x - p.x);

        float fMinA = plMath::MaxValue<float>(), fMaxA = -plMath::MaxValue<float>();
        float fMinB = plMath::MaxValue<float>(), fMaxB = -plMath::MaxValue<float>();

        for (int k = 0; k < 3; ++k)
        {
          const float fa = a[k].Dot(vAxis);
          const float fb = b[k].Dot(vAxis);
          fMinA = plMath::Min(fMinA, fa);
          fMaxA = plMath::Max(fMaxA, fa);
          fMinB = plMath::Min(fMinB, fb);
          fMaxB = plMath::Max(fMaxB, fb);
        }

        const float fEps = 1e-5f * (vAxis.GetLength() + 1e-6f) * (1.0f + plMath::Abs(fMaxA) + plMath::Abs(fMaxB));

        if (fMaxA <= fMinB + fEps || fMaxB <= fMinA + fEps)
          return false;
      }
    }

    return true;
  }
} // namespace plMeshUVInternal

void plMeshUV::ComputeMetrics(const plEditableMesh& mesh, const plMeshUVLayout& layout, plMeshUVMetrics& out_metrics)
{
  const plUInt32 uiNumFaces = mesh.m_Faces.GetCount();

  out_metrics = plMeshUVMetrics();
  out_metrics.m_FaceStretch.SetCount(uiNumFaces, 1.0f);
  out_metrics.m_FaceMirrored.SetCount(uiNumFaces, false);
  out_metrics.m_FaceOverlaps.SetCount(uiNumFaces, false);

  plDynamicArray<float> density, anisotropy;
  density.SetCount(uiNumFaces, 0.0f);
  anisotropy.SetCount(uiNumFaces, 1.0f);

  plDynamicArray<float> sortedDensities;

  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (IsInternal(mesh.m_Faces[uiFace]))
      continue;

    float fError = 0.0f;
    const plMeshUVMap map = FitAffine(mesh, plArrayPtr<const plUInt32>(&uiFace, 1), layout, fError);
    const UvFaceFrame frame = MakeUvFaceFrame(mesh, uiFace);

    float j[4];
    UvJacobian(map, frame, j);

    const float fDet = j[0] * j[3] - j[1] * j[2];
    const float fSum = j[0] * j[0] + j[1] * j[1] + j[2] * j[2] + j[3] * j[3];
    const float fDisc = plMath::Sqrt(plMath::Max(0.0f, fSum * fSum - 4.0f * fDet * fDet));
    const float fMax = plMath::Sqrt((fSum + fDisc) * 0.5f);
    const float fMin = plMath::Sqrt(plMath::Max(0.0f, (fSum - fDisc) * 0.5f));

    density[uiFace] = plMath::Sqrt(plMath::Abs(fDet));
    anisotropy[uiFace] = fMin > 1e-9f ? fMax / fMin : 100.0f;
    out_metrics.m_FaceMirrored[uiFace] = fDet < 0.0f;
    out_metrics.m_uiMirroredFaces += fDet < 0.0f ? 1 : 0;

    if (density[uiFace] > 1e-12f)
      sortedDensities.PushBack(density[uiFace]);

    for (const plVec2& uv : layout.m_FaceUVs[uiFace])
    {
      if (uv.x < -1e-5f || uv.y < -1e-5f || uv.x > 1.0f + 1e-5f || uv.y > 1.0f + 1e-5f)
      {
        out_metrics.m_uiFacesOutsideUnit++;
        break;
      }
    }
  }

  sortedDensities.Sort();
  out_metrics.m_fMedianDensity = sortedDensities.IsEmpty() ? 0.0f : sortedDensities[sortedDensities.GetCount() / 2];

  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (IsInternal(mesh.m_Faces[uiFace]))
      continue;

    float fStretch = anisotropy[uiFace];

    if (out_metrics.m_fMedianDensity > 0.0f && density[uiFace] > 1e-12f)
      fStretch = plMath::Max(fStretch, density[uiFace] / out_metrics.m_fMedianDensity, out_metrics.m_fMedianDensity / density[uiFace]);

    out_metrics.m_FaceStretch[uiFace] = fStretch;
    out_metrics.m_fMaxStretch = plMath::Max(out_metrics.m_fMaxStretch, fStretch);
  }

  // islands: overlaps between them, and the spread of their densities
  plMeshUVIslands islands;
  BuildLayoutIslands(mesh, layout, islands);

  float fMinIslandDensity = plMath::MaxValue<float>(), fMaxIslandDensity = 0.0f;
  for (const auto& island : islands.m_Faces)
  {
    const float fDensity = UvDensity(mesh, island, layout);
    if (fDensity > 1e-12f)
    {
      fMinIslandDensity = plMath::Min(fMinIslandDensity, fDensity);
      fMaxIslandDensity = plMath::Max(fMaxIslandDensity, fDensity);
    }
  }
  out_metrics.m_fDensitySpread = fMaxIslandDensity > 0.0f ? fMaxIslandDensity / fMinIslandDensity : 1.0f;

  struct Tri
  {
    plVec2 m_P[3];
    plVec2 m_vMin;
    plVec2 m_vMax;
    plUInt32 m_uiFace;
    plUInt32 m_uiIsland;
  };

  plDynamicArray<Tri> tris;
  plDynamicArray<plUInt32> cornerTriangles;

  for (plUInt32 uiFace = 0; uiFace < uiNumFaces; ++uiFace)
  {
    if (islands.m_IslandOfFace[uiFace] == plInvalidIndex)
      continue;

    mesh.TriangulateFace(uiFace, cornerTriangles);

    for (plUInt32 t = 0; t + 2 < cornerTriangles.GetCount(); t += 3)
    {
      Tri& tri = tris.ExpandAndGetRef();
      tri.m_uiFace = uiFace;
      tri.m_uiIsland = islands.m_IslandOfFace[uiFace];
      tri.m_vMin.Set(plMath::MaxValue<float>());
      tri.m_vMax.Set(-plMath::MaxValue<float>());

      for (int k = 0; k < 3; ++k)
      {
        tri.m_P[k] = layout.m_FaceUVs[uiFace][cornerTriangles[t + k]];
        tri.m_vMin = tri.m_vMin.CompMin(tri.m_P[k]);
        tri.m_vMax = tri.m_vMax.CompMax(tri.m_P[k]);
      }
    }
  }

  tris.Sort([](const Tri& a, const Tri& b) { return a.m_vMin.x < b.m_vMin.x || (a.m_vMin.x == b.m_vMin.x && a.m_uiFace < b.m_uiFace); });

  plHashSet<plUInt64> overlappingPairs;

  for (plUInt32 i = 0; i < tris.GetCount(); ++i)
  {
    for (plUInt32 j = i + 1; j < tris.GetCount() && tris[j].m_vMin.x < tris[i].m_vMax.x; ++j)
    {
      if (tris[i].m_uiIsland == tris[j].m_uiIsland)
        continue;

      if (tris[j].m_vMin.y >= tris[i].m_vMax.y || tris[i].m_vMin.y >= tris[j].m_vMax.y)
        continue;

      if (!UvTrianglesOverlap(tris[i].m_P, tris[j].m_P))
        continue;

      out_metrics.m_FaceOverlaps[tris[i].m_uiFace] = true;
      out_metrics.m_FaceOverlaps[tris[j].m_uiFace] = true;

      const plUInt32 uiLow = plMath::Min(tris[i].m_uiIsland, tris[j].m_uiIsland);
      const plUInt32 uiHigh = plMath::Max(tris[i].m_uiIsland, tris[j].m_uiIsland);
      overlappingPairs.Insert((static_cast<plUInt64>(uiHigh) << 32) | uiLow);
    }
  }

  out_metrics.m_uiOverlappingIslandPairs = overlappingPairs.GetCount();
}

//////////////////////////////////////////////////////////////////////////
// storing

void plMeshUV::StoreLayout(const plEditableMesh& mesh, const plMeshUVLayout& layout, plArrayPtr<const plUInt32> faces, plBrushFaceAttributeMap& inout_attributes,
  plDynamicArray<plUInt32>& out_failedFaceIds, float fTolerance)
{
  out_failedFaceIds.Clear();

  plDynamicArray<plUInt32> expanded;
  ExpandByFaceId(mesh, faces, expanded);

  // faces grouped by id, in id order
  plHashTable<plUInt32, plDynamicArray<plUInt32>> facesOfId;
  plDynamicArray<plUInt32> ids;

  for (plUInt32 uiFace : expanded)
  {
    const plUInt32 uiId = mesh.m_Faces[uiFace].m_uiFaceId;
    auto& list = facesOfId[uiId];

    if (list.IsEmpty())
      ids.PushBack(uiId);

    list.PushBack(uiFace);
  }

  ids.Sort();

  for (plUInt32 uiId : ids)
  {
    const auto& idFaces = *facesOfId.GetValue(uiId);

    float fError = 0.0f;
    const plMeshUVMap map = FitAffine(mesh, idFaces, layout, fError);

    // the tolerance scales with the size of the coordinates (world-scale layouts reach far from 0)
    float fScale = 1.0f;
    for (plUInt32 uiFace : idFaces)
      for (const plVec2& uv : layout.m_FaceUVs[uiFace])
        fScale = plMath::Max(fScale, plMath::Abs(uv.x), plMath::Abs(uv.y));

    if (fError > fTolerance * fScale)
    {
      out_failedFaceIds.PushBack(uiId);
      continue;
    }

    plBrushFaceAttributes& attr = inout_attributes[uiId];
    attr.m_uiMask |= plBrushFaceAttributes::UV;
    attr.m_UV = map.ToFaceUV();
  }
}

void plMeshUV::StoreCornerUVs(const plMeshUVLayout& layout, plArrayPtr<const plUInt32> faces, plEditableMesh& inout_mesh)
{
  for (plUInt32 uiFace : faces)
  {
    plBrushFace& face = inout_mesh.m_Faces[uiFace];
    const auto& uvs = layout.m_FaceUVs[uiFace];

    if (uvs.GetCount() != face.m_Corners.GetCount())
      continue;

    face.m_CornerUVs = uvs;
    face.m_uiFlags |= plBrushFaceFlags::ExplicitUV;
    face.m_uiFlags &= ~plBrushFaceFlags::UVStale;
  }
}


PL_STATICLINK_FILE(ModelingPlugin, ModelingPlugin_Modeling_Implementation_MeshUV);

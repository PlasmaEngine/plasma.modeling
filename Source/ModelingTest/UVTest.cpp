#include <ModelingTest/ModelingTestPCH.h>

#include <ModelingPlugin/Modeling/BrushFaceAttributes.h>
#include <Core/Graphics/Geometry.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <ModelingPlugin/Modeling/BrushGenerators.h>
#include <ModelingPlugin/Modeling/BrushObjWriter.h>
#include <ModelingPlugin/Modeling/MeshCSG.h>
#include <ModelingPlugin/Modeling/MeshUV.h>
#include <ModelingTest/TestHelpers.h>

PL_CREATE_SIMPLE_TEST_GROUP(UV);

using namespace plModelingTestUtils;

namespace
{
  plDynamicArray<plUInt32> AllFaces(const plEditableMesh& mesh)
  {
    plDynamicArray<plUInt32> faces;
    for (plUInt32 i = 0; i < mesh.m_Faces.GetCount(); ++i)
      faces.PushBack(i);
    return faces;
  }

  plUInt32 FaceWithId(const plEditableMesh& mesh, plUInt32 uiFaceId)
  {
    for (plUInt32 i = 0; i < mesh.m_Faces.GetCount(); ++i)
    {
      if (mesh.m_Faces[i].m_uiFaceId == uiFaceId)
        return i;
    }
    return plInvalidIndex;
  }

  /// Texture coordinates of the render geometry, one per corner in face order (single material slot).
  plDynamicArray<plVec2> RenderUVs(const plEditableMesh& mesh, const plTransform* pUVSpace = nullptr)
  {
    plGeometry geom;
    plDynamicArray<plBrushSubMeshRange> ranges;
    mesh.BuildRenderGeometry(geom, ranges, plAngle(), pUVSpace);

    plDynamicArray<plVec2> uvs;
    for (const auto& v : geom.GetVertices())
      uvs.PushBack(v.m_vTexCoord);
    return uvs;
  }

  plDynamicArray<plVec2> Flatten(const plMeshUVLayout& layout)
  {
    plDynamicArray<plVec2> uvs;
    for (const auto& face : layout.m_FaceUVs)
      uvs.PushBackRange(face);
    return uvs;
  }

  float MaxDifference(const plDynamicArray<plVec2>& a, const plDynamicArray<plVec2>& b)
  {
    if (a.GetCount() != b.GetCount())
      return plMath::MaxValue<float>();

    float fMax = 0.0f;
    for (plUInt32 i = 0; i < a.GetCount(); ++i)
      fMax = plMath::Max(fMax, (a[i] - b[i]).GetLength());
    return fMax;
  }

  plEditableMesh MakeColumn(plUInt32 uiSegments)
  {
    plBrushGeneratorParams params;
    params.m_fSizeNegZ = 0.0f;
    params.m_fSizePosZ = 2.0f;
    params.m_uiDetail = uiSegments;

    plEditableMesh mesh;
    plBrushGenerators::Generate(plBrushShape::Column, params, mesh);
    return mesh;
  }

  /// Whether every face shows the texture unmirrored from the front: in the left-handed world (X forward,
  /// Y right, Z up) U runs right and V down, so n . (U x V) > 0.
  bool AllFacesReadFromFront(const plEditableMesh& mesh, const plMeshUVLayout& layout)
  {
    for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
    {
      float fError = 0.0f;
      const plMeshUVMap map = plMeshUV::FitAffine(mesh, plArrayPtr<const plUInt32>(&uiFace, 1), layout, fError);

      if (mesh.ComputeFaceNormal(uiFace).Dot(map.m_vU.CrossRH(map.m_vV)) <= 0.0f)
        return false;
    }
    return true;
  }

  /// The map of the box side facing +Y: seen from there, +X is to the right and -Z is down.
  plMeshUVMap MapOfSideFacingY(const plEditableMesh& mesh, const plMeshUVLayout& layout)
  {
    for (plUInt32 uiFace = 0; uiFace < mesh.m_Faces.GetCount(); ++uiFace)
    {
      if (mesh.ComputeFaceNormal(uiFace).Dot(plVec3(0, 1, 0)) > 0.99f)
      {
        float fError = 0.0f;
        return plMeshUV::FitAffine(mesh, plArrayPtr<const plUInt32>(&uiFace, 1), layout, fError);
      }
    }
    return plMeshUVMap();
  }

  /// Unwraps, stores per face id, applies the overrides back and checks the mesh then renders the layout.
  bool StoresExactly(plEditableMesh& inout_mesh, const plMeshUVLayout& layout)
  {
    const plDynamicArray<plUInt32> faces = AllFaces(inout_mesh);

    plBrushFaceAttributeMap attributes;
    plDynamicArray<plUInt32> failed;
    plMeshUV::StoreLayout(inout_mesh, layout, faces, attributes, failed);

    if (!failed.IsEmpty())
      return false;

    plBrushFaceAttributeCodec::Apply(attributes, inout_mesh);

    plMeshUVLayout stored;
    plMeshUV::ComputeLayout(inout_mesh, nullptr, stored);
    return MaxDifference(Flatten(stored), Flatten(layout)) < 1e-3f;
  }
} // namespace

PL_CREATE_SIMPLE_TEST(UV, Transforms)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Rotation, scale and composition")
  {
    const plMeshUVTransform rot = plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(90), plVec2(1, 1));
    PL_TEST_VEC2(rot.Apply(plVec2(2, 1)), plVec2(1, 2), 1e-5f);
    PL_TEST_VEC2(rot.Apply(plVec2(1, 1)), plVec2(1, 1), 1e-5f);

    const plMeshUVTransform scale = plMeshUVTransform::MakeScale(plVec2(2, -1), plVec2(1, 0));
    PL_TEST_VEC2(scale.Apply(plVec2(2, 3)), plVec2(3, -3), 1e-5f);
    PL_TEST_BOOL(scale.GetDeterminant() < 0.0f);

    const plMeshUVTransform both = rot.Then(scale);
    PL_TEST_VEC2(both.Apply(plVec2(0.3f, 0.7f)), scale.Apply(rot.Apply(plVec2(0.3f, 0.7f))), 1e-5f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A transformed map evaluates like the transformed UV")
  {
    plMeshUVMap map;
    map.m_vU = plVec3(1, 0.5f, 0);
    map.m_vV = plVec3(0, 0, -2);
    map.m_vOffset = plVec2(0.25f, 3);

    const plMeshUVTransform t = plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(30), plVec2(0.5f)).Then(plMeshUVTransform::MakeTranslation(plVec2(4, -1)));
    const plVec3 p(0.3f, -1.2f, 2.0f);

    PL_TEST_VEC2(map.Transformed(t).Evaluate(p), t.Apply(map.Evaluate(p)), 1e-4f);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Reading)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "The layout matches the render geometry")
  {
    plEditableMesh mesh = MakeBox(plVec3(-1, -0.5f, 0), plVec3(2, 1.5f, 3));
    mesh.m_Faces[2].m_UV.m_Rotation = plAngle::MakeFromDegree(30);
    mesh.m_Faces[3].m_UV.m_vScale = plVec2(0.5f, 2.0f);
    mesh.m_Faces[4].m_UV.m_vOffset = plVec2(0.25f, -0.75f);

    plMeshUVLayout layout;
    plMeshUV::ComputeLayout(mesh, nullptr, layout);
    PL_TEST_FLOAT(MaxDifference(Flatten(layout), RenderUVs(mesh)), 0.0f, 1e-4f);

    // world-space tiling (Texture Lock off) with a rotated, scaled brush
    plTransform uvSpace(plVec3(10, -3, 2), plQuat::MakeFromAxisAndAngle(plVec3(0, 0, 1), plAngle::MakeFromDegree(90)), plVec3(2.0f));
    plMeshUV::ComputeLayout(mesh, &uvSpace, layout);
    PL_TEST_FLOAT(MaxDifference(Flatten(layout), RenderUVs(mesh, &uvSpace)), 0.0f, 1e-3f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Brush-space maps ignore world-space tiling")
  {
    plEditableMesh mesh = MakeBox(plVec3(-1), plVec3(1));
    for (plBrushFace& face : mesh.m_Faces)
    {
      face.m_UV.m_bWorldAligned = false;
      face.m_UV.m_bBrushSpace = true;
      face.m_UV.m_vUAxis = plVec3(0.5f, 0, 0);
      face.m_UV.m_vVAxis = plVec3(0, 0.25f, 0.25f);
    }

    plTransform uvSpace(plVec3(5, 6, 7), plQuat::MakeFromAxisAndAngle(plVec3(1, 0, 0), plAngle::MakeFromDegree(40)));
    PL_TEST_FLOAT(MaxDifference(RenderUVs(mesh, &uvSpace), RenderUVs(mesh)), 0.0f, 1e-5f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Face maps fit per-corner UVs")
  {
    plEditableMesh mesh = MakeBox(plVec3(-1), plVec3(1));
    const plUInt32 uiTop = FaceWithId(mesh, 1);

    mesh.m_Faces[uiTop].m_uiFlags |= plBrushFaceFlags::ExplicitUV;
    mesh.m_Faces[uiTop].m_CornerUVs.SetCount(4);
    for (plUInt32 c = 0; c < 4; ++c)
    {
      const plVec3 p = mesh.m_Vertices[mesh.m_Faces[uiTop].m_Corners[c]];
      mesh.m_Faces[uiTop].m_CornerUVs[c] = plVec2(p.x * 0.5f + 0.5f, -p.y * 0.5f + 0.5f);
    }

    const plMeshUVMap map = plMeshUV::GetFaceMap(mesh, uiTop, nullptr);
    for (plUInt32 c = 0; c < 4; ++c)
      PL_TEST_VEC2(map.Evaluate(mesh.m_Vertices[mesh.m_Faces[uiTop].m_Corners[c]]), mesh.m_Faces[uiTop].m_CornerUVs[c], 1e-5f);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Seams)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Seams live in the face attributes and round trip")
  {
    plBrushFaceAttributeMap attributes;
    PL_TEST_BOOL(plBrushSeams::Set(attributes, 7, 3, true));
    PL_TEST_BOOL(plBrushSeams::Set(attributes, 3, 9, true));
    PL_TEST_BOOL(!plBrushSeams::Set(attributes, 3, 7, true)); // already there

    PL_TEST_BOOL(plBrushSeams::Has(attributes, 3, 7));
    PL_TEST_BOOL(plBrushSeams::Has(attributes, 9, 3));
    PL_TEST_BOOL(!plBrushSeams::Has(attributes, 7, 9));

    // a slot override on the same face keeps its seams through a read-modify-write
    attributes[3].m_uiMask |= plBrushFaceAttributes::Slot;
    attributes[3].m_uiMaterialSlot = 2;

    plDataBuffer blob;
    plBrushFaceAttributeCodec::Write(attributes, blob);
    PL_TEST_INT(blob[0], 3);

    plBrushFaceAttributeMap loaded;
    plBrushFaceAttributeCodec::Parse(blob, loaded);

    plHashSet<plUInt64> seams;
    plBrushSeams::Gather(loaded, seams);
    PL_TEST_INT(seams.GetCount(), 2);
    PL_TEST_BOOL(seams.Contains(plBrushSeams::MakeKey(7, 3)));
    PL_TEST_INT(loaded[3].m_uiMaterialSlot, 2);

    plDataBuffer blob2;
    plBrushFaceAttributeCodec::Write(loaded, blob2);
    PL_TEST_BOOL(blob == blob2);

    // clearing the last seam of a seam-only entry removes it
    PL_TEST_BOOL(plBrushSeams::Set(loaded, 3, 9, false));
    PL_TEST_BOOL(plBrushSeams::Set(loaded, 3, 7, false));
    plBrushSeams::Gather(loaded, seams);
    PL_TEST_BOOL(seams.IsEmpty());
    PL_TEST_INT(loaded.GetCount(), 1);
    PL_TEST_INT(loaded[3].m_uiMaterialSlot, 2);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Face data without UV tools keeps version 2 bytes")
  {
    plBrushFaceAttributeMap attributes;
    attributes[4].m_uiMask = plBrushFaceAttributes::UV;
    attributes[4].m_UV.m_vScale = plVec2(2.0f);

    plDataBuffer blob;
    plBrushFaceAttributeCodec::Write(attributes, blob);
    PL_TEST_INT(blob[0], 2);

    attributes[4].m_UV.m_bBrushSpace = true;
    plBrushFaceAttributeCodec::Write(attributes, blob);
    PL_TEST_INT(blob[0], 3);

    plBrushFaceAttributeMap loaded;
    plBrushFaceAttributeCodec::Parse(blob, loaded);
    PL_TEST_BOOL(loaded[4].m_UV.m_bBrushSpace);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Replace swaps the whole seam set")
  {
    plBrushFaceAttributeMap attributes;
    plBrushSeams::Set(attributes, 1, 2, true);
    attributes[5].m_uiMask = plBrushFaceAttributes::Flags;

    plHashSet<plUInt64> seams;
    seams.Insert(plBrushSeams::MakeKey(5, 6));
    seams.Insert(plBrushSeams::MakeKey(2, 8));
    plBrushSeams::Replace(attributes, seams);

    plHashSet<plUInt64> gathered;
    plBrushSeams::Gather(attributes, gathered);
    PL_TEST_INT(gathered.GetCount(), 2);
    PL_TEST_BOOL(!plBrushSeams::Has(attributes, 1, 2));
    PL_TEST_BOOL(plBrushSeams::Has(attributes, 6, 5));
    PL_TEST_INT(attributes[5].m_uiMask & plBrushFaceAttributes::Flags, plBrushFaceAttributes::Flags);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Seam generators and edge lookup")
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);
    PL_TEST_INT(seams.GetCount(), 12);

    plMeshUV::SeamsFromHardEdges(box, plAngle::MakeFromDegree(30), seams);
    PL_TEST_INT(seams.GetCount(), 12);

    // the top front edge: between the top (1) and -Y (6)
    plHashSet<plUInt64> edge;
    plMeshUV::FindSeamsAlongEdge(box, plVec3(-1, -1, 1), plVec3(1, -1, 1), edge);
    PL_TEST_INT(edge.GetCount(), 1);
    PL_TEST_BOOL(edge.Contains(plBrushSeams::MakeKey(1, 6)));

    plDynamicArray<plVec3> lines;
    plMeshUV::GetSeamSegments(box, edge, lines);
    PL_TEST_INT(lines.GetCount(), 2);

    // a 16-sided column bends 22.5 degrees per side: smooth at 30, hard at 20
    const plEditableMesh column = MakeColumn(16);
    plMeshUV::SeamsFromAngle(column, plAngle::MakeFromDegree(30), seams);
    PL_TEST_INT(seams.GetCount(), 32); // the two cap rims
    plMeshUV::SeamsFromAngle(column, plAngle::MakeFromDegree(20), seams);
    PL_TEST_INT(seams.GetCount(), 48);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Seams from a layout find the cuts")
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);

    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);

    plHashSet<plUInt64> found;
    plMeshUV::SeamsFromLayout(box, layout, found);
    PL_TEST_INT(found.GetCount(), 12);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Unwrap)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Every face its own island: no distortion, upright, stored exactly")
  {
    plEditableMesh box = MakeBox(plVec3(-1, -0.5f, 0), plVec3(2, 1.5f, 3));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);

    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);

    plMeshUVIslands islands;
    plMeshUV::BuildLayoutIslands(box, layout, islands);
    PL_TEST_INT(islands.m_Faces.GetCount(), 6);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
    PL_TEST_FLOAT(metrics.m_fMedianDensity, 1.0f, 1e-3f);

    // the +X wall: world up is texture up (V falls as z rises)
    const plUInt32 uiWall = FaceWithId(box, 3);
    float fError = 0.0f;
    const plMeshUVMap map = plMeshUV::FitAffine(box, plArrayPtr<const plUInt32>(&uiWall, 1), layout, fError);
    PL_TEST_FLOAT(map.m_vV.z, -1.0f, 1e-4f);

    // readable from the front: on the side facing +Y, U runs along +X and V down
    PL_TEST_BOOL(AllFacesReadFromFront(box, layout));
    const plMeshUVMap side = MapOfSideFacingY(box, layout);
    PL_TEST_VEC3(side.m_vU, plVec3(1, 0, 0), 1e-4f);
    PL_TEST_VEC3(side.m_vV, plVec3(0, 0, -1), 1e-4f);

    PL_TEST_BOOL(StoresExactly(box, layout));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A strip of walls unfolds in one piece")
  {
    plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    // cut the caps off and open the ring along one vertical edge
    plHashSet<plUInt64> seams;
    for (plUInt32 uiWall = 3; uiWall <= 6; ++uiWall)
    {
      seams.Insert(plBrushSeams::MakeKey(1, uiWall));
      seams.Insert(plBrushSeams::MakeKey(2, uiWall));
    }
    seams.Insert(plBrushSeams::MakeKey(3, 5));

    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);

    plMeshUVIslands islands;
    plMeshUV::BuildLayoutIslands(box, layout, islands);
    PL_TEST_INT(islands.m_Faces.GetCount(), 3);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);

    // the strip is 8 long and 2 high
    const plUInt32 uiWall = FaceWithId(box, 3);
    const plUInt32 uiStrip = islands.m_IslandOfFace[uiWall];
    plVec2 vMin, vMax;
    plMeshUV::GetBounds(islands.m_Faces[uiStrip], layout, vMin, vMax);
    PL_TEST_FLOAT(plMath::Max(vMax.x - vMin.x, vMax.y - vMin.y), 8.0f, 1e-3f);
    PL_TEST_FLOAT(plMath::Min(vMax.x - vMin.x, vMax.y - vMin.y), 2.0f, 1e-3f);
    PL_TEST_BOOL(AllFacesReadFromFront(box, layout));

    PL_TEST_BOOL(StoresExactly(box, layout));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A column opens along one seam")
  {
    plEditableMesh column = MakeColumn(12);

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(column, plAngle::MakeFromDegree(60), seams); // the cap rims

    // one vertical seam, between the first two sides
    const plUInt32 uiSideA = plBrushFaceKind::MakeId(plBrushFaceKind::Side, 0);
    const plUInt32 uiSideB = plBrushFaceKind::MakeId(plBrushFaceKind::Side, 1);
    PL_TEST_BOOL(HasFaceId(column, uiSideA) && HasFaceId(column, uiSideB));
    seams.Insert(plBrushSeams::MakeKey(uiSideA, uiSideB));

    plMeshUVLayout layout;
    plMeshUV::Unwrap(column, seams, AllFaces(column), layout);

    plMeshUVIslands islands;
    plMeshUV::BuildLayoutIslands(column, layout, islands);
    PL_TEST_INT(islands.m_Faces.GetCount(), 3);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(column, layout, metrics);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
    PL_TEST_BOOL(AllFacesReadFromFront(column, layout));

    PL_TEST_BOOL(StoresExactly(column, layout));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A sphere without developable pieces solves without folds")
  {
    plBrushGeneratorParams params;
    params.m_uiDetail = 12;

    plEditableMesh sphere;
    plBrushGenerators::Generate(plBrushShape::Sphere, params, sphere);

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsAutomatic(sphere, seams);
    PL_TEST_BOOL(!seams.IsEmpty());

    plMeshUVLayout layout;
    plMeshUV::Unwrap(sphere, seams, AllFaces(sphere), layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(sphere, layout, metrics);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
    PL_TEST_BOOL(metrics.m_fMaxStretch < 4.0f);
    PL_TEST_BOOL(AllFacesReadFromFront(sphere, layout));

    for (const plVec2& uv : Flatten(layout))
      PL_TEST_BOOL(uv.IsValid());
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Unwrapping is deterministic")
  {
    plBrushGeneratorParams params;
    params.m_uiDetail = 10;

    plEditableMesh sphere;
    plBrushGenerators::Generate(plBrushShape::Sphere, params, sphere);

    plDynamicArray<plVec2> first;

    for (int run = 0; run < 2; ++run)
    {
      plHashSet<plUInt64> seams;
      plMeshUV::SeamsAutomatic(sphere, seams);

      plMeshUVLayout layout;
      plMeshUV::Unwrap(sphere, seams, AllFaces(sphere), layout);
      PL_TEST_BOOL(plMeshUV::Pack(sphere, AllFaces(sphere), plMeshUVPackOptions(), layout).Succeeded());

      if (run == 0)
        first = Flatten(layout);
      else
        PL_TEST_FLOAT(MaxDifference(first, Flatten(layout)), 0.0f, 0.0f);
    }
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "A partial unwrap leaves the other faces alone")
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plMeshUVLayout before;
    plMeshUV::ComputeLayout(box, nullptr, before);

    plMeshUVLayout layout = before;
    const plUInt32 uiTop = FaceWithId(box, 1);
    plHashSet<plUInt64> seams;
    plMeshUV::Unwrap(box, seams, plArrayPtr<const plUInt32>(&uiTop, 1), layout);

    for (plUInt32 i = 0; i < box.m_Faces.GetCount(); ++i)
    {
      if (i == uiTop)
        continue;

      for (plUInt32 c = 0; c < layout.m_FaceUVs[i].GetCount(); ++c)
        PL_TEST_VEC2(layout.m_FaceUVs[i][c], before.m_FaceUVs[i][c], 0.0f);
    }
  }
}

PL_CREATE_SIMPLE_TEST(UV, Projections)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Box projection is unmirrored on every side")
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plMeshUVLayout layout;
    plMeshUV::Project(box, AllFaces(box), plMeshUVProjection::Box, layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_BOOL(AllFacesReadFromFront(box, layout));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Cylinder projection unrolls the sides in order")
  {
    const plEditableMesh column = MakeColumn(8);

    plMeshUVLayout layout;
    plMeshUV::Project(column, AllFaces(column), plMeshUVProjection::Cylinder, layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(column, layout, metrics);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_BOOL(AllFacesReadFromFront(column, layout));

    // the sides join into one strip
    plMeshUVIslands islands;
    plMeshUV::BuildLayoutIslands(column, layout, islands);
    PL_TEST_INT(islands.m_Faces.GetCount(), 3);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Planar projection flattens along the average normal")
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));
    const plUInt32 uiTop = FaceWithId(box, 1);

    plMeshUVLayout layout;
    plMeshUV::Project(box, plArrayPtr<const plUInt32>(&uiTop, 1), plMeshUVProjection::Planar, layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_BOOL(!metrics.m_FaceMirrored[uiTop]);
    PL_TEST_FLOAT(plMeshUV::ComputeFaceDensity(box, uiTop, layout), 1.0f, 1e-4f);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Packing)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Packed islands fill 0..1 without overlaps")
  {
    plEditableMesh box = MakeBox(plVec3(-1, -0.5f, 0), plVec3(3, 1.5f, 1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);

    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);

    plMeshUVPackOptions options;
    options.m_uiResolution = 512;
    options.m_fMarginTexels = 4.0f;
    PL_TEST_BOOL(plMeshUV::Pack(box, AllFaces(box), options, layout).Succeeded());

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_INT(metrics.m_uiFacesOutsideUnit, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);

    // one common scale: the densities stay even
    PL_TEST_FLOAT(metrics.m_fDensitySpread, 1.0f, 1e-3f);

    // and the atlas is used
    plVec2 vMin, vMax;
    plMeshUV::GetBounds(AllFaces(box), layout, vMin, vMax);
    PL_TEST_BOOL(plMath::Max(vMax.x, vMax.y) > 0.8f);

    PL_TEST_BOOL(StoresExactly(box, layout));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Packing many islands")
  {
    const plEditableMesh column = MakeColumn(24);

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(column, plAngle(), seams);

    plMeshUVLayout layout;
    plMeshUV::Unwrap(column, seams, AllFaces(column), layout);
    PL_TEST_BOOL(plMeshUV::Pack(column, AllFaces(column), plMeshUVPackOptions(), layout).Succeeded());

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(column, layout, metrics);
    PL_TEST_INT(metrics.m_uiFacesOutsideUnit, 0);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 0);
  }
}

PL_CREATE_SIMPLE_TEST(UV, IslandTools)
{
  plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

  plHashSet<plUInt64> seams;
  plMeshUV::SeamsFromAngle(box, plAngle(), seams);

  plMeshUVLayout unwrapped;
  plMeshUV::Unwrap(box, seams, AllFaces(box), unwrapped);

  const plUInt32 uiTop = FaceWithId(box, 1);
  const plUInt32 uiFront = FaceWithId(box, 6);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Align lines islands up")
  {
    plMeshUVLayout layout = unwrapped;
    const plUInt32 faces[] = {uiTop, uiFront};
    plMeshUV::Align(box, faces, plMeshUV::AlignMode::MinU, layout);

    plVec2 vMinA, vMaxA, vMinB, vMaxB;
    plMeshUV::GetBounds(plArrayPtr<const plUInt32>(&uiTop, 1), layout, vMinA, vMaxA);
    plMeshUV::GetBounds(plArrayPtr<const plUInt32>(&uiFront, 1), layout, vMinB, vMaxB);
    PL_TEST_FLOAT(vMinA.x, vMinB.x, 1e-5f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Straighten turns an island square to the axes")
  {
    plMeshUVLayout layout = unwrapped;
    const plVec2 vCenter = layout.m_FaceUVs[uiTop][0];
    plMeshUV::TransformFaces(plArrayPtr<const plUInt32>(&uiTop, 1), plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(20), vCenter), layout);
    plMeshUV::Straighten(box, plArrayPtr<const plUInt32>(&uiTop, 1), layout);

    for (plUInt32 c = 0; c < 4; ++c)
    {
      const plVec2 d = layout.m_FaceUVs[uiTop][(c + 1) % 4] - layout.m_FaceUVs[uiTop][c];
      PL_TEST_FLOAT(plMath::Min(plMath::Abs(d.x), plMath::Abs(d.y)), 0.0f, 1e-4f);
    }
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Texel density and normalising")
  {
    plMeshUVLayout layout = unwrapped;
    plMeshUV::SetTexelDensity(box, plArrayPtr<const plUInt32>(&uiTop, 1), 256.0f, 1024, layout);
    PL_TEST_FLOAT(plMeshUV::ComputeFaceDensity(box, uiTop, layout), 0.25f, 1e-4f);

    plMeshUV::NormalizeDensity(box, AllFaces(box), layout);
    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_FLOAT(metrics.m_fDensitySpread, 1.0f, 1e-3f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Fit to unit")
  {
    plMeshUVLayout layout = unwrapped;
    plMeshUV::FitToUnit(AllFaces(box), layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_INT(metrics.m_uiFacesOutsideUnit, 0);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Stitch joins an island to its neighbour")
  {
    plMeshUVLayout layout = unwrapped;

    plMeshUVIslands before;
    plMeshUV::BuildLayoutIslands(box, layout, before);

    plMeshUV::Stitch(box, plArrayPtr<const plUInt32>(&uiTop, 1), layout);

    plMeshUVIslands after;
    plMeshUV::BuildLayoutIslands(box, layout, after);
    PL_TEST_INT(after.m_Faces.GetCount(), before.m_Faces.GetCount() - 1);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_FLOAT(metrics.m_fMaxStretch, 1.0f, 1e-3f);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 0);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Mirroring is reported")
  {
    plMeshUVLayout layout = unwrapped;
    plMeshUV::TransformFaces(plArrayPtr<const plUInt32>(&uiTop, 1), plMeshUVTransform::MakeScale(plVec2(-1, 1), plVec2::MakeZero()), layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_INT(metrics.m_uiMirroredFaces, 1);
    PL_TEST_BOOL(metrics.m_FaceMirrored[uiTop]);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Overlaps are reported")
  {
    plMeshUVLayout layout = unwrapped;

    plVec2 vMinA, vMaxA, vMinB, vMaxB;
    plMeshUV::GetBounds(plArrayPtr<const plUInt32>(&uiTop, 1), layout, vMinA, vMaxA);
    plMeshUV::GetBounds(plArrayPtr<const plUInt32>(&uiFront, 1), layout, vMinB, vMaxB);
    // laid exactly over the top (an offset would also reach the next island over)
    plMeshUV::TransformFaces(plArrayPtr<const plUInt32>(&uiFront, 1), plMeshUVTransform::MakeTranslation(vMinA - vMinB), layout);

    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(box, layout, metrics);
    PL_TEST_INT(metrics.m_uiOverlappingIslandPairs, 1);
    PL_TEST_BOOL(metrics.m_FaceOverlaps[uiTop]);
    PL_TEST_BOOL(metrics.m_FaceOverlaps[uiFront]);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Storing)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Non-affine layouts are refused and go to corner UVs")
  {
    plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));
    const plUInt32 uiTop = FaceWithId(box, 1);

    plMeshUVLayout layout;
    plMeshUV::ComputeLayout(box, nullptr, layout);
    layout.m_FaceUVs[uiTop][2] += plVec2(0.3f, -0.1f); // a keystone: no affine map holds

    plBrushFaceAttributeMap attributes;
    plDynamicArray<plUInt32> failed;
    plMeshUV::StoreLayout(box, layout, AllFaces(box), attributes, failed);
    PL_TEST_INT(failed.GetCount(), 1);
    PL_TEST_INT(failed[0], 1);
    PL_TEST_BOOL(!attributes.Contains(1));
    PL_TEST_INT(attributes.GetCount(), 5);

    plMeshUV::StoreCornerUVs(layout, plArrayPtr<const plUInt32>(&uiTop, 1), box);
    PL_TEST_BOOL((box.m_Faces[uiTop].m_uiFlags & plBrushFaceFlags::ExplicitUV) != 0);

    plMeshUVLayout stored;
    plMeshUV::ComputeLayout(box, nullptr, stored);
    PL_TEST_VEC2(stored.m_FaceUVs[uiTop][2], layout.m_FaceUVs[uiTop][2], 1e-6f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Stored maps are brush space and survive serialization")
  {
    plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);
    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);

    plBrushFaceAttributeMap attributes;
    plDynamicArray<plUInt32> failed;
    plMeshUV::StoreLayout(box, layout, AllFaces(box), attributes, failed);
    plBrushFaceAttributeCodec::Apply(attributes, box);

    for (const plBrushFace& face : box.m_Faces)
      PL_TEST_BOOL(face.m_UV.m_bBrushSpace);

    plDataBuffer blob;
    box.ToDataBuffer(blob);

    plEditableMesh loaded;
    PL_TEST_BOOL(loaded.FromDataBuffer(blob).Succeeded());

    // world-space tiling does not move them
    plTransform uvSpace(plVec3(3, 1, 0), plQuat::MakeFromAxisAndAngle(plVec3(0, 0, 1), plAngle::MakeFromDegree(33)));
    plMeshUVLayout reloaded;
    plMeshUV::ComputeLayout(loaded, &uvSpace, reloaded);
    PL_TEST_FLOAT(MaxDifference(Flatten(reloaded), Flatten(layout)), 0.0f, 1e-3f);
  }
}

PL_CREATE_SIMPLE_TEST(UV, Export)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Normals stay orthogonal and owner mirrors cancel the OBJ winding reversal")
  {
    plGeometry geom;
    const plVec3 normal = plVec3(1, 1, 0).GetNormalized();
    const plVec3 tangent(1, -1, 0);
    const plVec3 vertices[] = {plVec3::MakeZero(), plVec3::MakeAxisZ(), tangent};
    plUInt32 tri[] = {0, 1, 2};
    for (const auto& vertex : vertices)
      geom.AddVertex(vertex, normal, plVec2::MakeZero(), plColor::White);
    geom.AddPolygon(plArrayPtr<plUInt32>(tri, 3), false);

    plBrushSubMeshRange range;
    range.m_uiFirstTriangle = 0;
    range.m_uiNumTriangles = 1;
    plBrushObjMesh mesh;
    mesh.m_sName = "Slope";
    mesh.m_pGeometry = &geom;
    mesh.m_Ranges = plMakeArrayPtr(&range, 1);
    plStringBuilder text;
    for (float x : {2.0f, -2.0f, 0.0f, 1e-10f})
    {
      mesh.m_Transform.m_vScale = plVec3(x, 1, 1);
      plBrushObjWriter::Write(plMakeArrayPtr(&mesh, 1), {}, "Slope.mtl", text);
      if (plMath::Abs(x) < 0.001f)
      {
        PL_TEST_BOOL(text.IsEmpty());
        continue;
      }

      const plVec3 n = plBrushObjWriter::TransformNormal(mesh.m_Transform, normal);
      PL_TEST_FLOAT(n.Dot(mesh.m_Transform.TransformDirection(tangent)), 0.0f, 1e-5f);
      PL_TEST_FLOAT(n.GetLength(), 1.0f, 1e-5f);
      PL_TEST_BOOL(text.FindSubString(x < 0 ? "f 1/1/1 2/2/2 3/3/3" : "f 3/3/3 2/2/2 1/1/1") != nullptr);
    }
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "OBJ export writes the unwrapped UVs with V up")
  {
    plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);
    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, AllFaces(box), layout);
    PL_TEST_BOOL(plMeshUV::Pack(box, AllFaces(box), plMeshUVPackOptions(), layout).Succeeded());
    PL_TEST_BOOL(StoresExactly(box, layout));

    // as a baked brush with Texture Lock off: the world transform must not move brush-space UVs
    const plTransform uvSpace(plVec3(4, 5, 6), plQuat::MakeFromAxisAndAngle(plVec3(0, 0, 1), plAngle::MakeFromDegree(30)));
    plGeometry geom;
    plDynamicArray<plBrushSubMeshRange> ranges;
    box.BuildRenderGeometry(geom, ranges, plAngle(), &uvSpace);

    const plUInt32 uiMaterial = 0;
    plDynamicArray<plUInt32> rangeMaterials;
    rangeMaterials.SetCount(ranges.GetCount(), uiMaterial);

    plBrushObjMesh mesh;
    mesh.m_sName = "Box";
    mesh.m_pGeometry = &geom;
    mesh.m_Ranges = ranges;
    mesh.m_RangeMaterials = rangeMaterials;

    const plString materialNames[] = {"Wall"};
    plStringBuilder sObj;
    plBrushObjWriter::Write(plArrayPtr<const plBrushObjMesh>(&mesh, 1), materialNames, "Box.mtl", sObj);

    // every written vt is 1 - v of the layout, in corner order
    const plDynamicArray<plVec2> expected = Flatten(layout);
    plUInt32 uiTexCoord = 0;

    plHybridArray<plStringView, 8> parts;
    plDynamicArray<plStringView> lines;
    sObj.Split(false, lines, "\n");

    for (plStringView sLine : lines)
    {
      if (!sLine.StartsWith("vt "))
        continue;

      plStringBuilder sCopy = sLine;
      sCopy.Split(false, parts, " ");
      PL_TEST_INT(parts.GetCount(), 3);

      double u = 0, v = 0;
      plConversionUtils::StringToFloat(parts[1], u).IgnoreResult();
      plConversionUtils::StringToFloat(parts[2], v).IgnoreResult();

      if (uiTexCoord < expected.GetCount())
      {
        PL_TEST_FLOAT(static_cast<float>(u), expected[uiTexCoord].x, 1e-5f);
        PL_TEST_FLOAT(static_cast<float>(v), 1.0f - expected[uiTexCoord].y, 1e-5f);
      }

      ++uiTexCoord;
    }

    PL_TEST_INT(uiTexCoord, expected.GetCount());
    PL_TEST_BOOL(sObj.FindSubString("usemtl m0_Wall") != nullptr);
  }
}

PL_CREATE_SIMPLE_TEST(UV, CSG)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Cut pieces keep their face's unwrapped map; new cap faces are reported")
  {
    const plEditableMesh wall = MakeBox(plVec3(-2, -0.25f, 0), plVec3(2, 0.25f, 3));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(wall, plAngle(), seams);
    plMeshUVLayout layout;
    plMeshUV::Unwrap(wall, seams, AllFaces(wall), layout);

    plBrushFaceAttributeMap attributes;
    plDynamicArray<plUInt32> failed;
    plMeshUV::StoreLayout(wall, layout, AllFaces(wall), attributes, failed);
    PL_TEST_BOOL(failed.IsEmpty());

    // the map each face id renders with before the cut
    plHashTable<plUInt32, plMeshUVMap> mapOfId;
    {
      plEditableMesh unwrapped = wall;
      plBrushFaceAttributeCodec::Apply(attributes, unwrapped);
      for (plUInt32 i = 0; i < unwrapped.m_Faces.GetCount(); ++i)
        mapOfId[unwrapped.m_Faces[i].m_uiFaceId] = plMeshUV::GetFaceMap(unwrapped, i, nullptr);
    }

    const plEditableMesh door = MakeBox(plVec3(-0.5f, -1, 0), plVec3(0.5f, 1, 2));
    plEditableMesh result;
    PL_TEST_BOOL(plMeshCSG::SubtractCutter(wall, door, plTransform::MakeIdentity(), 0, result, 42).Succeeded());

    // overrides apply after the cut, by face id
    plBrushFaceAttributeCodec::Apply(attributes, result);

    plMeshUVLayout cut;
    plMeshUV::ComputeLayout(result, nullptr, cut);

    plUInt32 uiCapFaces = 0;
    for (plUInt32 i = 0; i < result.m_Faces.GetCount(); ++i)
    {
      const plBrushFace& face = result.m_Faces[i];

      if ((face.m_uiFlags & plBrushFaceFlags::Internal) != 0)
        continue;

      const plMeshUVMap* pMap = mapOfId.GetValue(face.m_uiFaceId);
      if (pMap == nullptr)
      {
        PL_TEST_BOOL(!face.m_UV.m_bBrushSpace);
        ++uiCapFaces;
        continue;
      }

      PL_TEST_BOOL(face.m_UV.m_bBrushSpace);
      for (plUInt32 c = 0; c < face.m_Corners.GetCount(); ++c)
        PL_TEST_VEC2(cut.m_FaceUVs[i][c], pMap->Evaluate(result.m_Vertices[face.m_Corners[c]]), 1e-4f);
    }

    // the jambs and the lintel underside
    PL_TEST_BOOL(uiCapFaces >= 3);
  }
}

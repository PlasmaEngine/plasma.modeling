#include <ModelingTest/ModelingTestPCH.h>

#include <ModelingPlugin/Modeling/MeshUV.h>
#include <ModelingPlugin/Modeling/UvEditModel.h>
#include <ModelingTest/TestHelpers.h>

PL_CREATE_SIMPLE_TEST_GROUP(UvEditor);

using namespace plModelingTestUtils;

namespace
{
  plDynamicArray<plUInt32> EveryFace(const plEditableMesh& mesh)
  {
    plDynamicArray<plUInt32> faces;
    for (plUInt32 i = 0; i < mesh.m_Faces.GetCount(); ++i)
      faces.PushBack(i);
    return faces;
  }

  /// A box cut along every edge: six 2x2 islands side by side.
  void SetUpCutBox(plUvEditModel& ref_model)
  {
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));

    plHashSet<plUInt64> seams;
    plMeshUV::SeamsFromAngle(box, plAngle(), seams);

    plMeshUVLayout layout;
    plMeshUV::Unwrap(box, seams, EveryFace(box), layout);

    ref_model.SetMesh(box, layout, seams);
  }

  plVec2 FaceCenter(const plMeshUVLayout& layout, plUInt32 uiFace)
  {
    plVec2 vSum = plVec2::MakeZero();
    for (const plVec2& uv : layout.m_FaceUVs[uiFace])
      vSum += uv;
    return vSum / static_cast<float>(layout.m_FaceUVs[uiFace].GetCount());
  }

  float MaxCornerDifference(const plMeshUVLayout& a, const plMeshUVLayout& b)
  {
    float fMax = 0.0f;
    for (plUInt32 f = 0; f < a.m_FaceUVs.GetCount(); ++f)
    {
      for (plUInt32 c = 0; c < a.m_FaceUVs[f].GetCount(); ++c)
        fMax = plMath::Max(fMax, (a.m_FaceUVs[f][c] - b.m_FaceUVs[f][c]).GetLength());
    }
    return fMax;
  }

  void SelectFace(plUvEditModel& ref_model, plUInt32 uiFace, plUvSelectOp::Enum op = plUvSelectOp::Replace)
  {
    plDynamicArray<plUInt64> corners;
    ref_model.Pick(FaceCenter(ref_model.GetLayout(), uiFace), 0.01f, corners);
    ref_model.Select(corners, op);
  }
} // namespace

PL_CREATE_SIMPLE_TEST(UvEditor, Selection)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Faces and islands")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    PL_TEST_INT(model.GetIslands().m_Faces.GetCount(), 6);
    PL_TEST_INT(model.GetSeamEdges().GetCount(), 24);

    model.SetSelectMode(plUvSelectMode::Face);
    SelectFace(model, 2);
    PL_TEST_INT(model.GetSelection().GetCount(), 4);

    plHashSet<plUInt32> ids;
    model.GetSelectedFaceIds(ids);
    PL_TEST_INT(ids.GetCount(), 1);
    PL_TEST_BOOL(ids.Contains(model.GetMesh().m_Faces[2].m_uiFaceId));

    // add, toggle off, nothing under an empty point
    SelectFace(model, 4, plUvSelectOp::Add);
    PL_TEST_INT(model.GetSelection().GetCount(), 8);
    SelectFace(model, 4, plUvSelectOp::Toggle);
    PL_TEST_INT(model.GetSelection().GetCount(), 4);

    plDynamicArray<plUInt64> miss;
    model.Pick(plVec2(-100.0f, -100.0f), 0.01f, miss);
    PL_TEST_BOOL(miss.IsEmpty());

    // round trip through face ids, as the 3D view's selection
    plHashSet<plUInt32> both;
    both.Insert(model.GetMesh().m_Faces[0].m_uiFaceId);
    both.Insert(model.GetMesh().m_Faces[5].m_uiFaceId);
    model.SelectFaceIds(both);
    model.GetSelectedFaceIds(ids);
    PL_TEST_INT(ids.GetCount(), 2);

    plDynamicArray<plUInt32> affected;
    model.GetAffectedFaces(affected);
    PL_TEST_INT(affected.GetCount(), 2);
    PL_TEST_INT(affected[0], 0);
    PL_TEST_INT(affected[1], 5);

    model.SelectAll();
    PL_TEST_INT(model.GetSelection().GetCount(), 24);
    model.ClearSelection();
    PL_TEST_BOOL(!model.HasSelection());
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Marquee")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);

    // a rect around one face's centre takes only that face
    const plVec2 vCenter = FaceCenter(model.GetLayout(), 3);
    model.SelectInRect(vCenter - plVec2(0.1f), vCenter + plVec2(0.1f), plUvSelectOp::Replace);
    PL_TEST_INT(model.GetSelection().GetCount(), 4);
    PL_TEST_BOOL(model.IsCornerSelected(3, 0));

    // everything, then remove the same face
    plVec2 vMin, vMax;
    plMeshUV::GetBounds(EveryFace(model.GetMesh()), model.GetLayout(), vMin, vMax);
    model.SelectInRect(vMin - plVec2(1.0f), vMax + plVec2(1.0f), plUvSelectOp::Replace);
    PL_TEST_INT(model.GetSelection().GetCount(), 24);
    model.SelectInRect(vCenter - plVec2(0.1f), vCenter + plVec2(0.1f), plUvSelectOp::Remove);
    PL_TEST_INT(model.GetSelection().GetCount(), 20);

    // vertex mode takes corners inside the rect
    model.SetSelectMode(plUvSelectMode::Vertex);
    const plVec2 vCorner = model.GetLayout().m_FaceUVs[3][0];
    model.SelectInRect(vCorner - plVec2(0.01f), vCorner + plVec2(0.01f), plUvSelectOp::Replace);
    PL_TEST_BOOL(model.IsCornerSelected(3, 0));
    PL_TEST_BOOL(!model.IsCornerSelected(3, 2));
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "UV vertices and edges")
  {
    // a planar projection gives corners at one position one UV, so the three faces of a box corner share it
    const plEditableMesh box = MakeBox(plVec3(-1), plVec3(1));
    plMeshUVLayout layout;
    plMeshUV::ComputeLayout(box, nullptr, layout);
    plMeshUV::Project(box, EveryFace(box), plMeshUVProjection::Planar, layout);

    plUvEditModel model;
    model.SetMesh(box, layout, plHashSet<plUInt64>());
    model.SetSelectMode(plUvSelectMode::Vertex);

    plDynamicArray<plUInt64> corners;
    model.Pick(layout.m_FaceUVs[0][0], 0.01f, corners);
    PL_TEST_INT(corners.GetCount(), 3);

    model.SetSelectMode(plUvSelectMode::Edge);
    const plVec2 vMid = (layout.m_FaceUVs[0][0] + layout.m_FaceUVs[0][1]) * 0.5f;
    model.Pick(vMid, 0.01f, corners);
    PL_TEST_INT(corners.GetCount(), 2);
    model.Select(corners, plUvSelectOp::Replace);

    // moving an edge moves every corner of its UV vertices
    plDynamicArray<plUInt32> affected;
    model.GetAffectedFaces(affected);
    PL_TEST_BOOL(affected.GetCount() >= 2);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Island mode")
  {
    // on the cut box every island is one face
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Island);
    SelectFace(model, 1);
    PL_TEST_INT(model.GetSelection().GetCount(), 4);

    // switching to face mode keeps whole faces
    model.SetSelectMode(plUvSelectMode::Face);
    PL_TEST_INT(model.GetSelection().GetCount(), 4);
  }
}

PL_CREATE_SIMPLE_TEST(UvEditor, Transforms)
{
  const plAngle snap = plAngle::MakeFromDegree(15.0f);

  PL_TEST_BLOCK(plTestBlock::Enabled, "Move, snap, fine, cancel")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);
    SelectFace(model, 0);

    const plMeshUVLayout before = model.GetLayout();
    const plVec2 vStart = model.GetGizmoPivot();

    model.BeginDrag(plUvGizmoHandle::MoveFree, vStart);
    plUvDragReadout readout = model.UpdateDrag(vStart + plVec2(0.33f, 0.12f), {}, 10, snap);
    PL_TEST_VEC2(readout.m_vMove, plVec2(0.33f, 0.12f), 1e-5f);
    PL_TEST_VEC2(model.GetLayout().m_FaceUVs[0][0], before.m_FaceUVs[0][0] + plVec2(0.33f, 0.12f), 1e-5f);
    PL_TEST_VEC2(model.GetLayout().m_FaceUVs[1][0], before.m_FaceUVs[1][0], 0.0f);

    // Ctrl snaps to the texture's pixels (1/10 here), Shift moves a tenth
    plUvDragModifiers snapMods;
    snapMods.m_bSnap = true;
    readout = model.UpdateDrag(vStart + plVec2(0.33f, 0.12f), snapMods, 10, snap);
    PL_TEST_VEC2(readout.m_vMove, plVec2(0.3f, 0.1f), 1e-5f);

    plUvDragModifiers fineMods;
    fineMods.m_bFine = true;
    readout = model.UpdateDrag(vStart + plVec2(1.0f, 0.0f), fineMods, 10, snap);
    PL_TEST_VEC2(readout.m_vMove, plVec2(0.1f, 0.0f), 1e-5f);

    // an axis handle keeps the other axis
    model.CancelDrag();
    PL_TEST_FLOAT(MaxCornerDifference(model.GetLayout(), before), 0.0f, 0.0f);

    model.BeginDrag(plUvGizmoHandle::MoveV, vStart);
    model.UpdateDrag(vStart + plVec2(0.5f, 0.25f), {}, 10, snap);
    PL_TEST_VEC2(model.GetLayout().m_FaceUVs[0][0], before.m_FaceUVs[0][0] + plVec2(0.0f, 0.25f), 1e-5f);
    PL_TEST_BOOL(model.EndDrag());

    model.BeginDrag(plUvGizmoHandle::MoveU, vStart);
    PL_TEST_BOOL(!model.EndDrag());
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Rotate around the selection centre")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);
    SelectFace(model, 0);

    const plMeshUVLayout before = model.GetLayout();
    const plVec2 vPivot = model.GetGizmoPivot();

    model.BeginDrag(plUvGizmoHandle::Rotate, vPivot + plVec2(1, 0));
    plUvDragReadout readout = model.UpdateDrag(vPivot + plVec2(0, 1), {}, 1024, snap);
    PL_TEST_FLOAT(readout.m_fAngle, 90.0f, 1e-3f);

    // the face turned around its centre: same centre, corners rotated
    PL_TEST_VEC2(FaceCenter(model.GetLayout(), 0), FaceCenter(before, 0), 1e-4f);
    const plVec2 d0 = before.m_FaceUVs[0][0] - vPivot;
    PL_TEST_VEC2(model.GetLayout().m_FaceUVs[0][0] - vPivot, plVec2(-d0.y, d0.x), 1e-4f);

    // Ctrl snaps to 15 degrees
    plUvDragModifiers snapMods;
    snapMods.m_bSnap = true;
    const plAngle fifty = plAngle::MakeFromDegree(50.0f);
    readout = model.UpdateDrag(vPivot + plVec2(plMath::Cos(fifty), plMath::Sin(fifty)), snapMods, 1024, snap);
    PL_TEST_FLOAT(readout.m_fAngle, 45.0f, 1e-3f);
    model.CancelDrag();
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Scale handles and pivots")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);
    SelectFace(model, 0);

    const plMeshUVLayout before = model.GetLayout();
    const plVec2 vPivot = model.GetGizmoPivot();

    model.BeginDrag(plUvGizmoHandle::ScaleU, vPivot + plVec2(1, 1));
    plUvDragReadout readout = model.UpdateDrag(vPivot + plVec2(2, 5), {}, 1024, plAngle());
    PL_TEST_VEC2(readout.m_vScale, plVec2(2, 1), 1e-5f);

    plVec2 vMinA, vMaxA, vMinB, vMaxB;
    const plUInt32 face0[] = {0};
    plMeshUV::GetBounds(face0, before, vMinA, vMaxA);
    plMeshUV::GetBounds(face0, model.GetLayout(), vMinB, vMaxB);
    PL_TEST_FLOAT(vMaxB.x - vMinB.x, 2.0f * (vMaxA.x - vMinA.x), 1e-4f);
    PL_TEST_FLOAT(vMaxB.y - vMinB.y, vMaxA.y - vMinA.y, 1e-4f);

    plUvDragModifiers snapMods;
    snapMods.m_bSnap = true;
    readout = model.UpdateDrag(vPivot + plVec2(1.37f, 1), snapMods, 1024, plAngle());
    PL_TEST_FLOAT(readout.m_vScale.x, 1.4f, 1e-5f);
    model.EndDrag();

    // each island scales around its own centre
    SetUpCutBox(model);
    SelectFace(model, 0);
    SelectFace(model, 3, plUvSelectOp::Add);
    model.SetPivotMode(plUvPivotMode::EachIsland);
    model.ApplyTransform(plVec2::MakeZero(), plAngle(), plVec2(0.5f, 0.5f));
    PL_TEST_VEC2(FaceCenter(model.GetLayout(), 0), FaceCenter(before, 0), 1e-4f);
    PL_TEST_VEC2(FaceCenter(model.GetLayout(), 3), FaceCenter(before, 3), 1e-4f);

    // a custom pivot
    model.SetCustomPivot(plVec2(10, 10));
    PL_TEST_VEC2(model.GetGizmoPivot(), plVec2(10, 10), 0.0f);
    const plVec2 vCornerBefore = model.GetLayout().m_FaceUVs[0][0];
    model.ApplyTransform(plVec2::MakeZero(), plAngle(), plVec2(2, 2));
    PL_TEST_VEC2(model.GetLayout().m_FaceUVs[0][0], plVec2(10, 10) + (vCornerBefore - plVec2(10, 10)) * 2.0f, 1e-4f);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "Rotate 90 and flip undo themselves")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);
    SelectFace(model, 2);
    const plMeshUVLayout before = model.GetLayout();

    model.Rotate90(true);
    PL_TEST_BOOL(MaxCornerDifference(model.GetLayout(), before) > 0.1f);
    model.Rotate90(false);
    PL_TEST_FLOAT(MaxCornerDifference(model.GetLayout(), before), 0.0f, 1e-5f);

    model.Flip(true);
    model.Flip(true);
    model.Flip(false);
    model.Flip(false);
    PL_TEST_FLOAT(MaxCornerDifference(model.GetLayout(), before), 0.0f, 1e-5f);

    // a flip mirrors: the face's UV winding turns
    model.Flip(true);
    plMeshUVMetrics metrics;
    plMeshUV::ComputeMetrics(model.GetMesh(), model.GetLayout(), metrics);
    PL_TEST_BOOL(metrics.m_FaceMirrored[2]);
  }
}

PL_CREATE_SIMPLE_TEST(UvEditor, GizmoAndView)
{
  PL_TEST_BLOCK(plTestBlock::Enabled, "Handles")
  {
    plUvEditModel model;
    SetUpCutBox(model);
    model.SetSelectMode(plUvSelectMode::Face);

    plUvView view;
    view.m_vOrigin = plVec2(100, 100);
    view.m_fZoom = 100.0f;

    // no selection, no gizmo
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Move, view.ToScreen(plVec2::MakeZero())), plUvGizmoHandle::None);

    SelectFace(model, 0);
    const plVec2 p = view.ToScreen(model.GetGizmoPivot());

    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Select, p), plUvGizmoHandle::None);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Move, p + plVec2(2, -3)), plUvGizmoHandle::MoveFree);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Move, p + plVec2(40, 2)), plUvGizmoHandle::MoveU);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Move, p + plVec2(-2, 40)), plUvGizmoHandle::MoveV);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Move, p + plVec2(40, 40)), plUvGizmoHandle::None);

    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Rotate, p + plVec2(0, -plUvEditModel::s_fRingRadius)), plUvGizmoHandle::Rotate);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Rotate, p), plUvGizmoHandle::None);

    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Scale, p), plUvGizmoHandle::ScaleUniform);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Scale, p + plVec2(plUvEditModel::s_fAxisLength, 0)), plUvGizmoHandle::ScaleU);
    PL_TEST_INT(model.HitGizmo(view, plUvGizmoMode::Scale, p + plVec2(0, plUvEditModel::s_fAxisLength)), plUvGizmoHandle::ScaleV);
  }

  PL_TEST_BLOCK(plTestBlock::Enabled, "View")
  {
    plUvView view;
    view.m_vOrigin = plVec2(10, 20);
    view.m_fZoom = 200.0f;

    const plVec2 vScreen(150, 90);
    const plVec2 vUV = view.ToUV(vScreen);
    PL_TEST_VEC2(view.ToScreen(vUV), vScreen, 1e-4f);

    view.ZoomAt(vScreen, 2.0f);
    PL_TEST_FLOAT(view.m_fZoom, 400.0f, 1e-4f);
    PL_TEST_VEC2(view.ToUV(vScreen), vUV, 1e-5f);

    view.Frame(plVec2(0, 0), plVec2(1, 1), plVec2(0, 0), plVec2(548, 448));
    PL_TEST_FLOAT(view.m_fZoom, 400.0f, 1e-3f);
    PL_TEST_VEC2(view.ToScreen(plVec2(0.5f, 0.5f)), plVec2(274, 224), 1e-3f);
  }
}

#include <ModelingPlugin/ModelingPluginPCH.h>

#include <Foundation/Algorithm/HashingUtils.h>
#include <ModelingPlugin/Modeling/Implementation/MeshUVInternal.h>
#include <ModelingPlugin/Modeling/UvEditModel.h>

namespace
{
  plUInt64 UvVertexKey(const plVec3& vPos, const plVec2& vUV)
  {
    const plInt32 key[5] = {
      static_cast<plInt32>(plMath::Round(vPos.x * 1e4f)),
      static_cast<plInt32>(plMath::Round(vPos.y * 1e4f)),
      static_cast<plInt32>(plMath::Round(vPos.z * 1e4f)),
      static_cast<plInt32>(plMath::Round(vUV.x * 1e5f)),
      static_cast<plInt32>(plMath::Round(vUV.y * 1e5f)),
    };
    return plHashingUtils::xxHash64(key, sizeof(key));
  }

  float DistanceToSegment(const plVec2& p, const plVec2& a, const plVec2& b)
  {
    const plVec2 ab = b - a;
    const float fLenSq = ab.GetLengthSquared();
    float t = fLenSq > 1e-12f ? (p - a).Dot(ab) / fLenSq : 0.0f;
    t = plMath::Clamp(t, 0.0f, 1.0f);
    return (a + ab * t - p).GetLength();
  }

  bool InRect(const plVec2& p, const plVec2& vMin, const plVec2& vMax)
  {
    return p.x >= vMin.x && p.y >= vMin.y && p.x <= vMax.x && p.y <= vMax.y;
  }

  float SnapTo(float fValue, float fStep)
  {
    return fStep > 0.0f ? plMath::Round(fValue / fStep) * fStep : fValue;
  }

  /// scale factor along one axis from the pivot, guarded against starting on the pivot
  float AxisFactor(float fCurrent, float fStart)
  {
    if (plMath::Abs(fStart) < 1e-6f)
      return 1.0f;
    return fCurrent / fStart;
  }
} // namespace

// ---- view ----------------------------------------------------------------

void plUvView::ZoomAt(const plVec2& vScreen, float fFactor)
{
  const plVec2 vUV = ToUV(vScreen);
  m_fZoom = plMath::Clamp(m_fZoom * fFactor, 4.0f, 65536.0f);
  m_vOrigin = vScreen - vUV * m_fZoom;
}

void plUvView::Frame(const plVec2& vMinUV, const plVec2& vMaxUV, const plVec2& vScreenPos, const plVec2& vScreenSize)
{
  const plVec2 vSize(plMath::Max(vMaxUV.x - vMinUV.x, 1e-3f), plMath::Max(vMaxUV.y - vMinUV.y, 1e-3f));
  const float fMargin = 24.0f;
  const float fAvailX = plMath::Max(vScreenSize.x - 2.0f * fMargin, 16.0f);
  const float fAvailY = plMath::Max(vScreenSize.y - 2.0f * fMargin, 16.0f);

  m_fZoom = plMath::Clamp(plMath::Min(fAvailX / vSize.x, fAvailY / vSize.y), 4.0f, 65536.0f);

  const plVec2 vCenterUV = (vMinUV + vMaxUV) * 0.5f;
  const plVec2 vCenterScreen = vScreenPos + vScreenSize * 0.5f;
  m_vOrigin = vCenterScreen - vCenterUV * m_fZoom;
}

// ---- mesh ----------------------------------------------------------------

void plUvEditModel::SetMesh(const plEditableMesh& mesh, const plMeshUVLayout& layout, const plHashSet<plUInt64>& seams)
{
  bool bSameFaces = mesh.m_Faces.GetCount() == m_Mesh.m_Faces.GetCount();
  for (plUInt32 i = 0; bSameFaces && i < mesh.m_Faces.GetCount(); ++i)
  {
    bSameFaces = mesh.m_Faces[i].m_Corners.GetCount() == m_Mesh.m_Faces[i].m_Corners.GetCount() && mesh.m_Faces[i].m_uiFaceId == m_Mesh.m_Faces[i].m_uiFaceId;
  }

  m_Mesh = mesh;
  m_Layout = layout;
  m_Seams = seams;
  m_DragStart = layout;
  m_DragHandle = plUvGizmoHandle::None;

  if (!bSameFaces)
    m_Selection.Clear();

  RebuildDerived();
}

void plUvEditModel::RebuildDerived()
{
  plMeshUV::BuildLayoutIslands(m_Mesh, m_Layout, m_Islands);

  // UV vertices: corners with the same position and the same UV
  m_GroupOfCorner.Clear();
  m_Groups.Clear();

  plHashTable<plUInt64, plUInt32> groupOfKey;
  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    const plBrushFace& face = m_Mesh.m_Faces[f];
    if (plMeshUVInternal::IsInternal(face) || m_Layout.m_FaceUVs[f].GetCount() != face.m_Corners.GetCount())
      continue;

    for (plUInt32 c = 0; c < face.m_Corners.GetCount(); ++c)
    {
      const plUInt64 uiKey = UvVertexKey(m_Mesh.m_Vertices[face.m_Corners[c]], m_Layout.m_FaceUVs[f][c]);

      plUInt32 uiGroup = 0;
      if (!groupOfKey.TryGetValue(uiKey, uiGroup))
      {
        uiGroup = m_Groups.GetCount();
        groupOfKey.Insert(uiKey, uiGroup);
        m_Groups.ExpandAndGetRef();
      }

      m_Groups[uiGroup].PushBack(MakeCornerRef(f, c));
      m_GroupOfCorner.Insert(MakeCornerRef(f, c), uiGroup);
    }
  }

  // seam edges: both sides of every link across a seam
  m_SeamEdges.Clear();
  if (!m_Seams.IsEmpty())
  {
    plDynamicArray<plMeshUVInternal::Link> links;
    plMeshUVInternal::BuildLinks(m_Mesh, links);

    for (const auto& link : links)
    {
      const plUInt32 uiIdA = m_Mesh.m_Faces[link.m_uiFaceA].m_uiFaceId;
      const plUInt32 uiIdB = m_Mesh.m_Faces[link.m_uiFaceB].m_uiFaceId;
      if (uiIdA == uiIdB || !m_Seams.Contains(plBrushSeams::MakeKey(uiIdA, uiIdB)))
        continue;

      m_SeamEdges.Insert(MakeCornerRef(link.m_uiFaceA, link.m_uiCornerA));
      m_SeamEdges.Insert(MakeCornerRef(link.m_uiFaceB, link.m_uiCornerB));
    }
  }
}

// ---- selection ----------------------------------------------------------------

void plUvEditModel::SetSelectMode(plUvSelectMode::Enum mode)
{
  if (mode == m_SelectMode)
    return;

  m_SelectMode = mode;

  if (mode == plUvSelectMode::Face)
  {
    // keep the faces that were whole
    plHashSet<plUInt32> ids;
    GetSelectedFaceIds(ids);
    SelectFaceIds(ids);
  }
  else if (mode == plUvSelectMode::Island)
  {
    ExpandToWholeFaces(m_Selection);
  }
}

void plUvEditModel::ClearSelection()
{
  m_Selection.Clear();
}

void plUvEditModel::SelectAll()
{
  m_Selection.Clear();
  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    if (m_Islands.m_IslandOfFace[f] == plInvalidIndex)
      continue;

    for (plUInt32 c = 0; c < m_Mesh.m_Faces[f].m_Corners.GetCount(); ++c)
      m_Selection.Insert(MakeCornerRef(f, c));
  }
}

bool plUvEditModel::PointInFace(plUInt32 uiFace, const plVec2& vUV) const
{
  const auto& uvs = m_Layout.m_FaceUVs[uiFace];
  const plUInt32 uiCount = uvs.GetCount();
  if (uiCount < 3)
    return false;

  bool bInside = false;
  for (plUInt32 i = 0, j = uiCount - 1; i < uiCount; j = i++)
  {
    const plVec2& a = uvs[i];
    const plVec2& b = uvs[j];
    if ((a.y > vUV.y) != (b.y > vUV.y) && vUV.x < (b.x - a.x) * (vUV.y - a.y) / (b.y - a.y) + a.x)
      bInside = !bInside;
  }
  return bInside;
}

void plUvEditModel::Pick(const plVec2& vUV, float fRadius, plDynamicArray<plUInt64>& out_corners) const
{
  out_corners.Clear();

  const plUInt32 uiNumFaces = m_Mesh.m_Faces.GetCount();

  switch (m_SelectMode)
  {
    case plUvSelectMode::Vertex:
    {
      float fBest = fRadius;
      plUInt32 uiBestGroup = plInvalidIndex;
      for (plUInt32 g = 0; g < m_Groups.GetCount(); ++g)
      {
        const plUInt64 uiRef = m_Groups[g][0];
        const float fDist = (m_Layout.m_FaceUVs[GetFace(uiRef)][GetCorner(uiRef)] - vUV).GetLength();
        if (fDist <= fBest)
        {
          fBest = fDist;
          uiBestGroup = g;
        }
      }

      if (uiBestGroup != plInvalidIndex)
        out_corners = m_Groups[uiBestGroup];
      return;
    }

    case plUvSelectMode::Edge:
    {
      float fBest = fRadius;
      plUInt32 uiBestFace = plInvalidIndex;
      plUInt32 uiBestCorner = 0;
      for (plUInt32 f = 0; f < uiNumFaces; ++f)
      {
        if (m_Islands.m_IslandOfFace[f] == plInvalidIndex)
          continue;

        const auto& uvs = m_Layout.m_FaceUVs[f];
        for (plUInt32 c = 0; c < uvs.GetCount(); ++c)
        {
          const float fDist = DistanceToSegment(vUV, uvs[c], uvs[(c + 1) % uvs.GetCount()]);
          if (fDist <= fBest)
          {
            fBest = fDist;
            uiBestFace = f;
            uiBestCorner = c;
          }
        }
      }

      if (uiBestFace != plInvalidIndex)
      {
        out_corners.PushBack(MakeCornerRef(uiBestFace, uiBestCorner));
        out_corners.PushBack(MakeCornerRef(uiBestFace, (uiBestCorner + 1) % m_Layout.m_FaceUVs[uiBestFace].GetCount()));
      }
      return;
    }

    case plUvSelectMode::Face:
    case plUvSelectMode::Island:
    {
      // the face drawn last (highest index) is on top
      for (plUInt32 f = uiNumFaces; f-- > 0;)
      {
        if (m_Islands.m_IslandOfFace[f] == plInvalidIndex || !PointInFace(f, vUV))
          continue;

        plHashSet<plUInt64> corners;
        for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
          corners.Insert(MakeCornerRef(f, c));

        ExpandToWholeFaces(corners);

        for (auto it = corners.GetIterator(); it.IsValid(); ++it)
          out_corners.PushBack(it.Key());

        out_corners.Sort();
        return;
      }
      return;
    }
  }
}

void plUvEditModel::Select(plArrayPtr<const plUInt64> corners, plUvSelectOp::Enum op)
{
  switch (op)
  {
    case plUvSelectOp::Replace:
      m_Selection.Clear();
      [[fallthrough]];

    case plUvSelectOp::Add:
      for (plUInt64 uiRef : corners)
        m_Selection.Insert(uiRef);
      break;

    case plUvSelectOp::Remove:
      for (plUInt64 uiRef : corners)
        m_Selection.Remove(uiRef);
      break;

    case plUvSelectOp::Toggle:
    {
      bool bAllSelected = !corners.IsEmpty();
      for (plUInt64 uiRef : corners)
        bAllSelected = bAllSelected && m_Selection.Contains(uiRef);

      for (plUInt64 uiRef : corners)
      {
        if (bAllSelected)
          m_Selection.Remove(uiRef);
        else
          m_Selection.Insert(uiRef);
      }
      break;
    }
  }
}

void plUvEditModel::SelectInRect(const plVec2& vMinIn, const plVec2& vMaxIn, plUvSelectOp::Enum op)
{
  const plVec2 vMin(plMath::Min(vMinIn.x, vMaxIn.x), plMath::Min(vMinIn.y, vMaxIn.y));
  const plVec2 vMax(plMath::Max(vMinIn.x, vMaxIn.x), plMath::Max(vMinIn.y, vMaxIn.y));

  plHashSet<plUInt64> hits;

  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    if (m_Islands.m_IslandOfFace[f] == plInvalidIndex)
      continue;

    const auto& uvs = m_Layout.m_FaceUVs[f];
    const plUInt32 uiCount = uvs.GetCount();

    switch (m_SelectMode)
    {
      case plUvSelectMode::Vertex:
        for (plUInt32 c = 0; c < uiCount; ++c)
        {
          if (InRect(uvs[c], vMin, vMax))
            hits.Insert(MakeCornerRef(f, c));
        }
        break;

      case plUvSelectMode::Edge:
        for (plUInt32 c = 0; c < uiCount; ++c)
        {
          const plUInt32 n = (c + 1) % uiCount;
          if (InRect(uvs[c], vMin, vMax) && InRect(uvs[n], vMin, vMax))
          {
            hits.Insert(MakeCornerRef(f, c));
            hits.Insert(MakeCornerRef(f, n));
          }
        }
        break;

      case plUvSelectMode::Face:
      case plUvSelectMode::Island:
      {
        plVec2 vCenter = plVec2::MakeZero();
        for (const plVec2& uv : uvs)
          vCenter += uv;
        vCenter /= static_cast<float>(plMath::Max(uiCount, 1u));

        if (InRect(vCenter, vMin, vMax))
        {
          for (plUInt32 c = 0; c < uiCount; ++c)
            hits.Insert(MakeCornerRef(f, c));
        }
        break;
      }
    }
  }

  if (m_SelectMode == plUvSelectMode::Face || m_SelectMode == plUvSelectMode::Island)
    ExpandToWholeFaces(hits);

  plDynamicArray<plUInt64> corners;
  corners.Reserve(hits.GetCount());
  for (auto it = hits.GetIterator(); it.IsValid(); ++it)
    corners.PushBack(it.Key());

  if (op == plUvSelectOp::Toggle)
  {
    // a marquee toggles each item on its own
    for (plUInt64 uiRef : corners)
    {
      if (!m_Selection.Remove(uiRef))
        m_Selection.Insert(uiRef);
    }
    return;
  }

  Select(corners, op);
}

void plUvEditModel::ExpandToWholeFaces(plHashSet<plUInt64>& inout_corners) const
{
  plHashSet<plUInt32> ids;
  plHashSet<plUInt32> islands;
  for (auto it = inout_corners.GetIterator(); it.IsValid(); ++it)
  {
    const plUInt32 uiFace = GetFace(it.Key());
    ids.Insert(m_Mesh.m_Faces[uiFace].m_uiFaceId);
    if (m_SelectMode == plUvSelectMode::Island)
      islands.Insert(m_Islands.m_IslandOfFace[uiFace]);
  }

  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    const plUInt32 uiIsland = m_Islands.m_IslandOfFace[f];
    if (uiIsland == plInvalidIndex)
      continue;

    if (!ids.Contains(m_Mesh.m_Faces[f].m_uiFaceId) && !islands.Contains(uiIsland))
      continue;

    for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
      inout_corners.Insert(MakeCornerRef(f, c));
  }

  // faces with one id share one map, so an island pulls in the islands of its ids' other faces as well
  if (m_SelectMode == plUvSelectMode::Island)
  {
    bool bGrew = true;
    while (bGrew)
    {
      bGrew = false;
      const plUInt32 uiBefore = inout_corners.GetCount();

      plHashSet<plUInt32> moreIds;
      plHashSet<plUInt32> moreIslands;
      for (auto it = inout_corners.GetIterator(); it.IsValid(); ++it)
      {
        const plUInt32 uiFace = GetFace(it.Key());
        moreIds.Insert(m_Mesh.m_Faces[uiFace].m_uiFaceId);
        moreIslands.Insert(m_Islands.m_IslandOfFace[uiFace]);
      }

      for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
      {
        const plUInt32 uiIsland = m_Islands.m_IslandOfFace[f];
        if (uiIsland == plInvalidIndex || (!moreIds.Contains(m_Mesh.m_Faces[f].m_uiFaceId) && !moreIslands.Contains(uiIsland)))
          continue;

        for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
          inout_corners.Insert(MakeCornerRef(f, c));
      }

      bGrew = inout_corners.GetCount() != uiBefore;
    }
  }
}

void plUvEditModel::ExpandToVertices(plHashSet<plUInt64>& inout_corners) const
{
  plDynamicArray<plUInt64> seeds;
  for (auto it = inout_corners.GetIterator(); it.IsValid(); ++it)
    seeds.PushBack(it.Key());

  for (plUInt64 uiRef : seeds)
  {
    plUInt32 uiGroup = 0;
    if (!m_GroupOfCorner.TryGetValue(uiRef, uiGroup))
      continue;

    for (plUInt64 uiOther : m_Groups[uiGroup])
      inout_corners.Insert(uiOther);
  }
}

void plUvEditModel::GetSelectedFaceIds(plHashSet<plUInt32>& out_ids) const
{
  out_ids.Clear();

  // an id counts when every corner of every face carrying it is selected
  plHashSet<plUInt32> partial;
  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    if (m_Islands.m_IslandOfFace[f] == plInvalidIndex)
      continue;

    bool bAll = true;
    bool bAny = false;
    for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
    {
      const bool bSelected = m_Selection.Contains(MakeCornerRef(f, c));
      bAll = bAll && bSelected;
      bAny = bAny || bSelected;
    }

    const plUInt32 uiId = m_Mesh.m_Faces[f].m_uiFaceId;
    if (bAll && bAny)
      out_ids.Insert(uiId);
    else
      partial.Insert(uiId);
  }

  for (auto it = partial.GetIterator(); it.IsValid(); ++it)
    out_ids.Remove(it.Key());
}

void plUvEditModel::SelectFaceIds(const plHashSet<plUInt32>& ids)
{
  m_Selection.Clear();
  for (plUInt32 f = 0; f < m_Mesh.m_Faces.GetCount(); ++f)
  {
    if (m_Islands.m_IslandOfFace[f] == plInvalidIndex || !ids.Contains(m_Mesh.m_Faces[f].m_uiFaceId))
      continue;

    for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
      m_Selection.Insert(MakeCornerRef(f, c));
  }

  if (m_SelectMode == plUvSelectMode::Island)
    ExpandToWholeFaces(m_Selection);
}

void plUvEditModel::GetAffectedFaces(plDynamicArray<plUInt32>& out_faces) const
{
  plHashSet<plUInt32> faces;
  for (auto it = m_Selection.GetIterator(); it.IsValid(); ++it)
    faces.Insert(GetFace(it.Key()));

  if (m_SelectMode == plUvSelectMode::Vertex || m_SelectMode == plUvSelectMode::Edge)
  {
    // shared UV vertices move with the selection, so their faces change too
    plHashSet<plUInt64> moving = m_Selection;
    ExpandToVertices(moving);
    for (auto it = moving.GetIterator(); it.IsValid(); ++it)
      faces.Insert(GetFace(it.Key()));
  }

  out_faces.Clear();
  for (auto it = faces.GetIterator(); it.IsValid(); ++it)
    out_faces.PushBack(it.Key());
  out_faces.Sort();
}

bool plUvEditModel::GetSelectionBounds(plVec2& out_vMin, plVec2& out_vMax) const
{
  if (m_Selection.IsEmpty())
    return false;

  out_vMin = plVec2(plMath::MaxValue<float>());
  out_vMax = plVec2(-plMath::MaxValue<float>());
  for (auto it = m_Selection.GetIterator(); it.IsValid(); ++it)
  {
    const plVec2& uv = m_Layout.m_FaceUVs[GetFace(it.Key())][GetCorner(it.Key())];
    out_vMin = out_vMin.CompMin(uv);
    out_vMax = out_vMax.CompMax(uv);
  }
  return true;
}

// ---- pivot and gizmo ----------------------------------------------------------------

void plUvEditModel::SetCustomPivot(const plVec2& vUV)
{
  m_vCustomPivot = vUV;
  m_PivotMode = plUvPivotMode::Custom;
}

plVec2 plUvEditModel::GetSelectionCenter(const plMeshUVLayout& layout) const
{
  plVec2 vMin(plMath::MaxValue<float>());
  plVec2 vMax(-plMath::MaxValue<float>());
  for (auto it = m_Selection.GetIterator(); it.IsValid(); ++it)
  {
    const plVec2& uv = layout.m_FaceUVs[GetFace(it.Key())][GetCorner(it.Key())];
    vMin = vMin.CompMin(uv);
    vMax = vMax.CompMax(uv);
  }

  if (vMin.x > vMax.x)
    return plVec2::MakeZero();

  return (vMin + vMax) * 0.5f;
}

plVec2 plUvEditModel::GetGizmoPivot() const
{
  if (IsDragging())
    return m_vDragPivot;

  if (m_PivotMode == plUvPivotMode::Custom)
    return m_vCustomPivot;

  return GetSelectionCenter(m_Layout);
}

plVec2 plUvEditModel::GetIslandPivot(plUInt32 uiIsland, const plMeshUVLayout& layout) const
{
  plVec2 vMin(plMath::MaxValue<float>());
  plVec2 vMax(-plMath::MaxValue<float>());
  for (auto it = m_Selection.GetIterator(); it.IsValid(); ++it)
  {
    const plUInt32 uiFace = GetFace(it.Key());
    if (m_Islands.m_IslandOfFace[uiFace] != uiIsland)
      continue;

    const plVec2& uv = layout.m_FaceUVs[uiFace][GetCorner(it.Key())];
    vMin = vMin.CompMin(uv);
    vMax = vMax.CompMax(uv);
  }

  if (vMin.x > vMax.x)
    return GetSelectionCenter(layout);

  return (vMin + vMax) * 0.5f;
}

plUvGizmoHandle::Enum plUvEditModel::HitGizmo(const plUvView& view, plUvGizmoMode::Enum mode, const plVec2& vScreen) const
{
  if (mode == plUvGizmoMode::Select || !HasSelection())
    return plUvGizmoHandle::None;

  const plVec2 vPivot = view.ToScreen(GetGizmoPivot());
  const plVec2 d = vScreen - vPivot;

  // +U points right, +V points down (as V grows on screen)
  const plVec2 vUEnd = vPivot + plVec2(s_fAxisLength, 0.0f);
  const plVec2 vVEnd = vPivot + plVec2(0.0f, s_fAxisLength);

  const bool bCenter = plMath::Abs(d.x) <= s_fCenterHalf && plMath::Abs(d.y) <= s_fCenterHalf;

  switch (mode)
  {
    case plUvGizmoMode::Move:
      if (bCenter)
        return plUvGizmoHandle::MoveFree;
      if (DistanceToSegment(vScreen, vPivot, vUEnd) <= s_fHitTolerance)
        return plUvGizmoHandle::MoveU;
      if (DistanceToSegment(vScreen, vPivot, vVEnd) <= s_fHitTolerance)
        return plUvGizmoHandle::MoveV;
      return plUvGizmoHandle::None;

    case plUvGizmoMode::Rotate:
      if (plMath::Abs(d.GetLength() - s_fRingRadius) <= s_fHitTolerance)
        return plUvGizmoHandle::Rotate;
      return plUvGizmoHandle::None;

    case plUvGizmoMode::Scale:
    {
      if (bCenter)
        return plUvGizmoHandle::ScaleUniform;

      const plVec2 dU = vScreen - vUEnd;
      if (plMath::Abs(dU.x) <= s_fHandleHalf + 2.0f && plMath::Abs(dU.y) <= s_fHandleHalf + 2.0f)
        return plUvGizmoHandle::ScaleU;

      const plVec2 dV = vScreen - vVEnd;
      if (plMath::Abs(dV.x) <= s_fHandleHalf + 2.0f && plMath::Abs(dV.y) <= s_fHandleHalf + 2.0f)
        return plUvGizmoHandle::ScaleV;

      if (DistanceToSegment(vScreen, vPivot, vUEnd) <= s_fHitTolerance)
        return plUvGizmoHandle::ScaleU;
      if (DistanceToSegment(vScreen, vPivot, vVEnd) <= s_fHitTolerance)
        return plUvGizmoHandle::ScaleV;
      return plUvGizmoHandle::None;
    }

    default:
      return plUvGizmoHandle::None;
  }
}

// ---- transforms ----------------------------------------------------------------

void plUvEditModel::ApplyAroundPivots(const plMeshUVLayout& from, const plMeshUVTransform& aroundOrigin, const plVec2& vMove)
{
  m_Layout = from;

  plHashSet<plUInt64> moving = m_Selection;
  if (m_SelectMode == plUvSelectMode::Vertex || m_SelectMode == plUvSelectMode::Edge)
    ExpandToVertices(moving);

  const bool bEachIsland = m_PivotMode == plUvPivotMode::EachIsland;
  const plVec2 vSharedPivot = IsDragging() ? m_vDragPivot : (m_PivotMode == plUvPivotMode::Custom ? m_vCustomPivot : GetSelectionCenter(from));

  plHashTable<plUInt32, plVec2> islandPivots;

  for (auto it = moving.GetIterator(); it.IsValid(); ++it)
  {
    const plUInt32 uiFace = GetFace(it.Key());
    const plUInt32 uiCorner = GetCorner(it.Key());

    plVec2 vPivot = vSharedPivot;
    if (bEachIsland)
    {
      const plUInt32 uiIsland = m_Islands.m_IslandOfFace[uiFace];
      if (!islandPivots.TryGetValue(uiIsland, vPivot))
      {
        vPivot = GetIslandPivot(uiIsland, from);
        islandPivots.Insert(uiIsland, vPivot);
      }
    }

    // move first, then rotate and scale around the moved pivot
    const plVec2 uv = from.m_FaceUVs[uiFace][uiCorner];
    m_Layout.m_FaceUVs[uiFace][uiCorner] = vPivot + vMove + aroundOrigin.Apply(uv - vPivot);
  }
}

void plUvEditModel::BeginDrag(plUvGizmoHandle::Enum handle, const plVec2& vStartUV)
{
  m_vDragPivot = GetGizmoPivot();
  m_DragStart = m_Layout;
  m_vDragStart = vStartUV;
  m_DragHandle = handle;
}

plUvDragReadout plUvEditModel::UpdateDrag(const plVec2& vCurrentUV, const plUvDragModifiers& modifiers, plUInt32 uiResolution, plAngle snapAngle)
{
  plUvDragReadout readout;
  if (!IsDragging())
    return readout;

  const float fFine = modifiers.m_bFine ? 0.1f : 1.0f;

  plVec2 vMove = plVec2::MakeZero();
  plMeshUVTransform linear;

  switch (m_DragHandle)
  {
    case plUvGizmoHandle::MoveFree:
    case plUvGizmoHandle::MoveU:
    case plUvGizmoHandle::MoveV:
    {
      vMove = (vCurrentUV - m_vDragStart) * fFine;
      if (m_DragHandle == plUvGizmoHandle::MoveU)
        vMove.y = 0.0f;
      if (m_DragHandle == plUvGizmoHandle::MoveV)
        vMove.x = 0.0f;

      if (modifiers.m_bSnap && uiResolution > 0)
      {
        const float fPixel = 1.0f / static_cast<float>(uiResolution);
        vMove.x = SnapTo(vMove.x, fPixel);
        vMove.y = SnapTo(vMove.y, fPixel);
      }

      readout.m_vMove = vMove;
      break;
    }

    case plUvGizmoHandle::Rotate:
    {
      const plVec2 s = m_vDragStart - m_vDragPivot;
      const plVec2 c = vCurrentUV - m_vDragPivot;
      if (s.GetLengthSquared() < 1e-12f || c.GetLengthSquared() < 1e-12f)
        break;

      float fDegrees = (plMath::ATan2(c.y, c.x) - plMath::ATan2(s.y, s.x)).GetDegree();
      while (fDegrees > 180.0f)
        fDegrees -= 360.0f;
      while (fDegrees < -180.0f)
        fDegrees += 360.0f;

      fDegrees *= fFine;
      if (modifiers.m_bSnap)
        fDegrees = SnapTo(fDegrees, snapAngle.GetDegree());

      readout.m_fAngle = fDegrees;
      linear = plMeshUVTransform::MakeRotation(plAngle::MakeFromDegree(fDegrees), plVec2::MakeZero());
      break;
    }

    case plUvGizmoHandle::ScaleUniform:
    case plUvGizmoHandle::ScaleU:
    case plUvGizmoHandle::ScaleV:
    {
      const plVec2 s = m_vDragStart - m_vDragPivot;
      const plVec2 c = vCurrentUV - m_vDragPivot;

      plVec2 vScale(1, 1);
      if (m_DragHandle == plUvGizmoHandle::ScaleUniform)
      {
        const float fStart = s.GetLength();
        const float fFactor = fStart > 1e-6f ? c.GetLength() / fStart : 1.0f;
        vScale = plVec2(fFactor, fFactor);
      }
      else if (m_DragHandle == plUvGizmoHandle::ScaleU)
      {
        vScale.x = AxisFactor(c.x, s.x);
      }
      else
      {
        vScale.y = AxisFactor(c.y, s.y);
      }

      vScale.x = 1.0f + (vScale.x - 1.0f) * fFine;
      vScale.y = 1.0f + (vScale.y - 1.0f) * fFine;

      if (modifiers.m_bSnap)
      {
        vScale.x = SnapTo(vScale.x, 0.1f);
        vScale.y = SnapTo(vScale.y, 0.1f);
      }

      readout.m_vScale = vScale;
      linear = plMeshUVTransform::MakeScale(vScale, plVec2::MakeZero());
      break;
    }

    default:
      break;
  }

  ApplyAroundPivots(m_DragStart, linear, vMove);
  return readout;
}

void plUvEditModel::CancelDrag()
{
  if (!IsDragging())
    return;

  m_Layout = m_DragStart;
  m_DragHandle = plUvGizmoHandle::None;
}

bool plUvEditModel::EndDrag()
{
  if (!IsDragging())
    return false;

  m_DragHandle = plUvGizmoHandle::None;

  bool bChanged = false;
  for (plUInt32 f = 0; !bChanged && f < m_Layout.m_FaceUVs.GetCount(); ++f)
  {
    for (plUInt32 c = 0; c < m_Layout.m_FaceUVs[f].GetCount(); ++c)
    {
      if (m_Layout.m_FaceUVs[f][c] != m_DragStart.m_FaceUVs[f][c])
      {
        bChanged = true;
        break;
      }
    }
  }

  m_DragStart = m_Layout;
  return bChanged;
}

void plUvEditModel::ApplyTransform(const plVec2& vMove, plAngle rotation, const plVec2& vScale)
{
  if (!HasSelection())
    return;

  const plMeshUVTransform linear = plMeshUVTransform::MakeScale(vScale, plVec2::MakeZero()).Then(plMeshUVTransform::MakeRotation(rotation, plVec2::MakeZero()));
  const plMeshUVLayout from = m_Layout;
  ApplyAroundPivots(from, linear, vMove);
  m_DragStart = m_Layout;
}

void plUvEditModel::Rotate90(bool bClockwise)
{
  // V grows downwards on screen, so a turn that is clockwise on screen is counter-clockwise in UV coordinates
  ApplyTransform(plVec2::MakeZero(), plAngle::MakeFromDegree(bClockwise ? 90.0f : -90.0f), plVec2(1, 1));
}

void plUvEditModel::Flip(bool bFlipU)
{
  ApplyTransform(plVec2::MakeZero(), plAngle(), bFlipU ? plVec2(-1, 1) : plVec2(1, -1));
}

PL_STATICLINK_FILE(ModelingPlugin, ModelingPlugin_Modeling_Implementation_UvEditModel);

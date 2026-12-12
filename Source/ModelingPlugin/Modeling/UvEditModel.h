#pragma once

#include <ModelingPlugin/Modeling/MeshUV.h>

/// \brief What a click and a marquee select in the UV editor (keys 1 to 4).
struct plUvSelectMode
{
  enum Enum : plUInt8
  {
    Vertex, ///< UV vertices: corners that share a position and a UV
    Edge,
    Face, ///< whole faces (all faces carrying the clicked face's id)
    Island,
  };
};

/// \brief The UV editor's transform gizmo (keys Q, W, E, R).
struct plUvGizmoMode
{
  enum Enum : plUInt8
  {
    Select,
    Move,
    Rotate,
    Scale,
  };
};

/// \brief Where rotation and scale pivot.
struct plUvPivotMode
{
  enum Enum : plUInt8
  {
    SelectionCenter, ///< the centre of the selection's UV bounds
    EachIsland,      ///< each island around the centre of its own selected part
    Custom,          ///< a point the user placed (Alt+drag)
  };
};

/// \brief A part of the gizmo under the pointer.
struct plUvGizmoHandle
{
  enum Enum : plUInt8
  {
    None,
    MoveFree,
    MoveU,
    MoveV,
    Rotate,
    ScaleUniform,
    ScaleU,
    ScaleV,
  };
};

/// \brief How a pick or marquee combines with the selection.
struct plUvSelectOp
{
  enum Enum : plUInt8
  {
    Replace,
    Add,
    Toggle,
    Remove,
  };
};

/// \brief The UV editor's view: UV (0, 0) at m_vOrigin in surface pixels, m_fZoom pixels per UV unit. V grows
/// downwards, as texture rows do.
struct PL_MODELINGPLUGIN_DLL plUvView
{
  plVec2 m_vOrigin = plVec2::MakeZero();
  float m_fZoom = 256.0f;

  plVec2 ToScreen(const plVec2& vUV) const { return m_vOrigin + vUV * m_fZoom; }
  plVec2 ToUV(const plVec2& vScreen) const { return (vScreen - m_vOrigin) / m_fZoom; }

  /// \brief Zooms by the factor keeping the UV under the screen point in place.
  void ZoomAt(const plVec2& vScreen, float fFactor);

  /// \brief Fits the UV rect into the screen rect (x, y, width, height) with a margin.
  void Frame(const plVec2& vMinUV, const plVec2& vMaxUV, const plVec2& vScreenPos, const plVec2& vScreenSize);
};

/// \brief The readout of a drag: what it does so far.
struct plUvDragReadout
{
  plVec2 m_vMove = plVec2::MakeZero(); ///< UV units
  float m_fAngle = 0.0f;               ///< degrees, counter-clockwise in UV coordinates (clockwise on screen)
  plVec2 m_vScale = plVec2(1, 1);
};

/// \brief Modifier state for drags.
struct plUvDragModifiers
{
  bool m_bSnap = false; ///< Ctrl: move by pixels of the texture, rotate by the rotation snap, scale in 0.1 steps
  bool m_bFine = false; ///< Shift: a tenth of the movement
};

/// \brief The UV editor without its drawing: the mesh's layout, the selection, picking, the gizmo's handles and
/// the maths of every drag. The editor panel draws it and feeds it input; tests drive it directly.
///
/// The selection is a set of corners (face index << 32 | corner). Face and island modes select every corner of
/// their faces, and faces with the same id always together, since one map serves them.
class PL_MODELINGPLUGIN_DLL plUvEditModel
{
public:
  /// \name Gizmo geometry, in surface pixels from the pivot.
  ///@{
  static constexpr float s_fAxisLength = 64.0f;
  static constexpr float s_fCenterHalf = 7.0f;
  static constexpr float s_fRingRadius = 56.0f;
  static constexpr float s_fHandleHalf = 6.0f;
  static constexpr float s_fHitTolerance = 6.0f;
  ///@}

  static plUInt64 MakeCornerRef(plUInt32 uiFace, plUInt32 uiCorner) { return (static_cast<plUInt64>(uiFace) << 32) | uiCorner; }
  static plUInt32 GetFace(plUInt64 uiRef) { return static_cast<plUInt32>(uiRef >> 32); }
  static plUInt32 GetCorner(plUInt64 uiRef) { return static_cast<plUInt32>(uiRef & 0xFFFFFFFFu); }

  /// \brief Takes a new mesh and layout. The selection stays when the mesh has the same faces (an edit of the
  /// UVs came back), otherwise it is cleared.
  void SetMesh(const plEditableMesh& mesh, const plMeshUVLayout& layout, const plHashSet<plUInt64>& seams);

  const plEditableMesh& GetMesh() const { return m_Mesh; }
  const plMeshUVLayout& GetLayout() const { return m_Layout; }
  const plMeshUVIslands& GetIslands() const { return m_Islands; }
  const plHashSet<plUInt64>& GetSeams() const { return m_Seams; }

  /// \brief The UV edges that lie on seams (face index << 32 | corner of the edge's start), for drawing.
  const plHashSet<plUInt64>& GetSeamEdges() const { return m_SeamEdges; }

  // ---- selection ----------------------------------------------------------------

  void SetSelectMode(plUvSelectMode::Enum mode);
  plUvSelectMode::Enum GetSelectMode() const { return m_SelectMode; }

  void ClearSelection();
  void SelectAll();

  /// \brief The corners a click at the UV point picks in the current mode (radius in UV units); empty for a miss.
  void Pick(const plVec2& vUV, float fRadius, plDynamicArray<plUInt64>& out_corners) const;

  void Select(plArrayPtr<const plUInt64> corners, plUvSelectOp::Enum op);

  /// \brief Selects what lies in the UV rect in the current mode.
  void SelectInRect(const plVec2& vMin, const plVec2& vMax, plUvSelectOp::Enum op);

  /// \brief Faces whose corners are all selected, as the 3D view highlights them; one id per entry.
  void GetSelectedFaceIds(plHashSet<plUInt32>& out_ids) const;

  /// \brief Selects every face carrying one of the ids (the 3D view's face selection).
  void SelectFaceIds(const plHashSet<plUInt32>& ids);

  const plHashSet<plUInt64>& GetSelection() const { return m_Selection; }
  bool HasSelection() const { return !m_Selection.IsEmpty(); }
  bool IsCornerSelected(plUInt32 uiFace, plUInt32 uiCorner) const { return m_Selection.Contains(MakeCornerRef(uiFace, uiCorner)); }

  /// \brief Faces with at least one selected corner, ascending.
  void GetAffectedFaces(plDynamicArray<plUInt32>& out_faces) const;

  /// \brief The UV bounds of the selected corners; false without a selection.
  bool GetSelectionBounds(plVec2& out_vMin, plVec2& out_vMax) const;

  // ---- pivot and gizmo ----------------------------------------------------------------

  void SetPivotMode(plUvPivotMode::Enum mode) { m_PivotMode = mode; }
  plUvPivotMode::Enum GetPivotMode() const { return m_PivotMode; }

  /// \brief Places the custom pivot and switches to it.
  void SetCustomPivot(const plVec2& vUV);

  /// \brief Where the gizmo stands: the custom pivot, or the centre of the selection.
  plVec2 GetGizmoPivot() const;

  plUvGizmoHandle::Enum HitGizmo(const plUvView& view, plUvGizmoMode::Enum mode, const plVec2& vScreen) const;

  // ---- transforms ----------------------------------------------------------------

  /// \brief Starts a drag of the selection with a handle: the layout is remembered, UpdateDrag works from it.
  void BeginDrag(plUvGizmoHandle::Enum handle, const plVec2& vStartUV);

  /// \brief Applies the drag up to the UV point (from the remembered layout). The pixel grid for Ctrl is the texture
  /// resolution; rotation snaps to snapAngle.
  plUvDragReadout UpdateDrag(const plVec2& vCurrentUV, const plUvDragModifiers& modifiers, plUInt32 uiResolution, plAngle snapAngle);

  /// \brief Restores the remembered layout.
  void CancelDrag();

  /// \brief Keeps the result; returns whether anything moved.
  bool EndDrag();

  bool IsDragging() const { return m_DragHandle != plUvGizmoHandle::None; }

  /// \brief The layout before the current drag (equals the layout outside drags).
  const plMeshUVLayout& GetDragStartLayout() const { return m_DragStart; }

  /// \brief Applies a transform to the selection around the pivot (each island's for EachIsland): move first, then
  /// rotation and scale around the pivot.
  void ApplyTransform(const plVec2& vMove, plAngle rotation, const plVec2& vScale);

  /// \brief Turns the selection by 90 degrees around the pivot, clockwise or not as seen on screen.
  void Rotate90(bool bClockwise);

  /// \brief Mirrors the selection across the pivot along U (bFlipU) or V.
  void Flip(bool bFlipU);

  /// \brief Replaces the layout of the faces (results of the island tools), keeping the selection.
  void SetLayout(const plMeshUVLayout& layout) { m_Layout = layout; }

private:
  void RebuildDerived();
  void ExpandToWholeFaces(plHashSet<plUInt64>& inout_corners) const;
  void ExpandToVertices(plHashSet<plUInt64>& inout_corners) const;
  void ApplyAroundPivots(const plMeshUVLayout& from, const plMeshUVTransform& aroundOrigin, const plVec2& vMove);
  plVec2 GetIslandPivot(plUInt32 uiIsland, const plMeshUVLayout& layout) const;
  plVec2 GetSelectionCenter(const plMeshUVLayout& layout) const;
  bool PointInFace(plUInt32 uiFace, const plVec2& vUV) const;

  plEditableMesh m_Mesh;
  plMeshUVLayout m_Layout;
  plMeshUVIslands m_Islands;
  plHashSet<plUInt64> m_Seams;
  plHashSet<plUInt64> m_SeamEdges;

  /// corners sharing a position and a UV (one UV vertex), by any member corner
  plHashTable<plUInt64, plUInt32> m_GroupOfCorner;
  plDynamicArray<plDynamicArray<plUInt64>> m_Groups;

  plUvSelectMode::Enum m_SelectMode = plUvSelectMode::Face;
  plHashSet<plUInt64> m_Selection;

  plUvPivotMode::Enum m_PivotMode = plUvPivotMode::SelectionCenter;
  plVec2 m_vCustomPivot = plVec2::MakeZero();

  plUvGizmoHandle::Enum m_DragHandle = plUvGizmoHandle::None;
  plVec2 m_vDragStart = plVec2::MakeZero();
  plVec2 m_vDragPivot = plVec2::MakeZero();
  plMeshUVLayout m_DragStart;
};

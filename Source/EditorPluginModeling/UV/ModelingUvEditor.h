#pragma once

#include <EditorPluginModeling/Brush/BrushUVCommands.h>
#include <EditorPluginModeling/EditorPluginModelingDLL.h>
#include <EditorUi/Content.h>
#include <GameUiPlugin/Elements/UiDrawList.h>
#include <ModelingPlugin/Modeling/UvEditModel.h>
#include <ToolsFoundation/Document/DocumentManager.h>

class plDocumentObject;
class plGameObjectDocument;
class plUiElement;
struct plDocumentObjectPropertyEvent;
struct plEditorUiKeyEvent;
struct plEditorUiPointerEvent;
struct plBrushSelectionEvent;
struct plSelectionManagerEvent;
struct plMsgUiEvent;

/// \brief The UV editor: a dock panel of the scene window that shows the UVs of one brush and edits them.
namespace plModelingUvEditor
{
  /// \brief Opens the panel beside the scene's views, or closes it when it is open.
  PL_EDITORPLUGINMODELING_DLL void Toggle(plGameObjectDocument* pDocument);

  /// \brief Whether the document's scene window shows the panel.
  PL_EDITORPLUGINMODELING_DLL bool IsOpen(const plGameObjectDocument* pDocument);
} // namespace plModelingUvEditor

/// \brief The UV editor panel.
///
/// It shows the brush the Brush tool edits, or else the first selected brush: its faces in UV space over the 0..1
/// tile, seams in red, and the selection. The strip at the top holds the gizmo (Select Q, Move W, Rotate E, Scale R),
/// what clicks select (Vertex 1, Edge 2, Face 3, Island 4), the pivot (selection centre, each island, or a point placed
/// with Alt+drag) and the island tools. The row at the bottom applies exact moves, turns and scales and shows what a
/// drag does.
///
/// Drags write their result into the brush as they go (temporary commands, so the views follow) and become one undo
/// step when the button comes up; Escape or a right click takes them back. Ctrl snaps (texture pixels, 15 degrees,
/// steps of 0.1), Shift moves a tenth. G and S move and scale with the pointer until a click; F frames the selection,
/// A selects everything and Alt+A nothing.
///
/// Face and island selections go to the Brush tool's Face mode when it edits the same brush, and its face selection
/// comes back.
class PL_EDITORPLUGINMODELING_DLL plModelingUvEditorView : public plEditorUiContent
{
public:
  explicit plModelingUvEditorView(plGameObjectDocument* pDocument);
  ~plModelingUvEditorView() override;

  const plUvEditModel& GetModel() const { return m_Model; }

protected:
  void OnUiUpdate() override;
  void OnUiEvent(const plMsgUiEvent& event) override;
  void OnFocusLost() override;
  void OnPointerCancelled() override;

private:
  enum class Gesture : plUInt8
  {
    None,
    Press,   ///< left button down on the canvas, not moved yet: a click or a marquee
    Marquee,
    Gizmo,   ///< a gizmo handle (or a selected face) is dragged
    Modal,   ///< G or S: the transform follows the pointer until a click
    Pivot,   ///< Alt+drag places the custom pivot
    Pan,
  };

  // document
  void AttachDocument(plGameObjectDocument* pDocument);
  void DocumentManagerEventHandler(const plDocumentManager::Event& e);
  void PropertyEventHandler(const plDocumentObjectPropertyEvent& e);
  void BrushSelectionEventHandler(const plBrushSelectionEvent& e);
  void SelectionEventHandler(const plSelectionManagerEvent& e);
  const plDocumentObject* FindTarget() const;
  const plDocumentObject* GetTargetObject() const;
  void Reload();
  void PushSelectionToBrushTool();
  void PullSelectionFromBrushTool();

  // edits
  void BeginPreview(plStringView sName);
  void WritePreview();
  void EndPreview(bool bCommit);
  plStatus StoreLayout(const plMeshUVLayout& layout, plStringView sName);
  void RunIslandTool(plStringView sId);
  void ApplyFields();
  void SetStatus(plStringView sText);

  // view
  plRectFloat GetCanvasRect() const;
  void FrameSelection();
  void BuildDocument();
  void PublishTexts();
  void Draw();
  void DrawGrid(const plRectFloat& canvas);
  void DrawFaces();
  void DrawGizmo();

  // input
  void OnPointer(const plEditorUiPointerEvent& e);
  void OnKey(const plEditorUiKeyEvent& e);
  void OnCanvasPress(const plEditorUiPointerEvent& e);
  void OnCanvasDrag(const plEditorUiPointerEvent& e);
  void OnCanvasRelease(const plEditorUiPointerEvent& e, bool bDragged);
  void BeginModal(plUvGizmoHandle::Enum handle);
  void UpdateDrag(const plVec2& vSurface, plUInt8 uiModifiers);
  void FinishDrag(bool bCommit);
  plVec2 ToSurface(const plVec2& vUV) const { return m_View.ToScreen(vUV); }

  plGameObjectDocument* m_pDocument = nullptr;
  plUuid m_TargetGuid;
  plBrushUVState m_State;
  bool m_bHasTarget = false;
  plString m_sTargetName;

  plUvEditModel m_Model;
  plUvView m_View;
  plUvGizmoMode::Enum m_GizmoMode = plUvGizmoMode::Move;
  plUvGizmoHandle::Enum m_HoverHandle = plUvGizmoHandle::None;
  plUvDragReadout m_Readout;
  plUInt32 m_uiResolution = 1024;

  Gesture m_Gesture = Gesture::None;
  plVec2 m_vPressSurface = plVec2::MakeZero();
  plVec2 m_vPointer = plVec2::MakeZero();
  plVec2 m_vPanStart = plVec2::MakeZero();
  plUInt8 m_uiPressModifiers = 0;

  bool m_bPreview = false;       ///< temporary commands are open
  bool m_bPreviewDirty = false;  ///< the model changed since the last preview write
  bool m_bWriting = false;       ///< our own writes raise property events
  bool m_bSyncingSelection = false;
  bool m_bReload = true;
  bool m_bFramed = false;
  bool m_bRebuild = true;
  bool m_bDrawDirty = true;
  bool m_bTextsDirty = true;
  plVec2 m_vBuiltSize = plVec2::MakeZero();
  float m_fStripHeight = 64.0f; ///< the tool strip wraps to the panel's width
  plString m_sStatus;

  plUiDrawListWriter m_Writer;
  plEventSubscriptionID m_PointerSubscription = 0;
  plEventSubscriptionID m_KeySubscription = 0;
  plEventSubscriptionID m_ThemeSubscription = 0;
};

#pragma once

#include <EditorPluginModeling/Brush/BrushActions.h>
#include <EditorPluginModeling/Brush/BrushToolContext.h>
#include <EditorPluginModeling/EditorPluginModelingDLL.h>
#include <EditorUi/Runtime.h>

class plDocument;
class plEditorUiContent;
class plEditorUiEngineViewPanel;
class plEngineViewWidget;
class plEngineModelingView;
class plModelingPanel;

/// \brief The marking menu, drawn by the engine UI as wedges around the cursor (W5-D11): Face Mode, Extrude, Object
/// Mode, Clip, Edge Mode, Bevel, Vertex Mode and Loop Cut, clockwise from the top, each with its current key; the
/// current mode has the accent edge. It shows in a popup window of the engine shell, shaped to its wedges and labels, so
/// the view shows between them.
///
/// Moving toward an item highlights it. A press picks the highlighted item, and so does releasing the key that opened
/// the menu after moving toward an item; a press near the centre, Esc or the menu key again close it.
namespace plModelingEngineUi
{
  /// \brief Opens the marking menu at the cursor. Picking an item runs its command on the document. False when there
  /// is no engine window.
  PL_EDITORPLUGINMODELING_DLL bool ShowShellMarkingMenu(plDocument* pDocument, plBrushSubMode::Enum currentMode);

  /// Whether the marking menu is open.
  PL_EDITORPLUGINMODELING_DLL bool IsShellMarkingMenuOpen();

  /// The items of the marking menu.
  constexpr plUInt32 MarkingMenuItemCount = 8;
} // namespace plModelingEngineUi

/// \brief Puts the modeling overlay (plEngineModelingView) in a view's top-left corner while the Brush tool is active.
///
/// The overlay is a child content of the view's panel in the engine shell, set as the panel's overlay over the view slot
/// and covering only its plates, so the view shows around them. It follows the view into whichever panel shows it. In a
/// window with several views only the active one (the view last pressed in) shows the section row and the plate; the
/// others show the mode row. The overlay takes no keys, except while it edits a texture field.
class PL_EDITORPLUGINMODELING_DLL plEngineModelingOverlay
{
  PL_DISALLOW_COPY_AND_ASSIGN(plEngineModelingOverlay);

public:
  plEngineModelingOverlay(plEngineViewWidget* pView, plBrushToolContext* pContext, plModelingPanel* pPanel);
  ~plEngineModelingOverlay();

  /// Whether this view shows the whole overlay (it is the active view, or the window's only one).
  bool IsFull() const { return m_bFull; }

private:
  void ViewDestroyingHandler(plEngineViewWidget& ref_view);
  void Poll();

  /// Shows the overlay in the panel that shows the view now, when that is another panel than before; false without one.
  bool FollowPanel();
  void Detach();
  void UpdateFull();

  plEngineViewWidget* m_pView = nullptr;
  plBrushToolContext* m_pContext = nullptr;
  plModelingPanel* m_pModelingPanel = nullptr;
  plEditorUiEngineViewPanel* m_pPanel = nullptr; ///< the view's panel the overlay shows in
  plEngineModelingView* m_pContent = nullptr;    ///< a child of m_pPanel
  plEventSubscriptionID m_ViewSubscription = 0;
  plEditorUiTimerGroup m_Timers; ///< the poll every 100 ms and deferred focus changes
  bool m_bFull = true;
};

/// \brief A chip in a view's top-left corner that counts the problems of the scene's brushes while the Brush tool is
/// off: "2 brush issues". A click turns the Brush tool on with its Health plate open.
class PL_EDITORPLUGINMODELING_DLL plEngineModelingHealthChip
{
  PL_DISALLOW_COPY_AND_ASSIGN(plEngineModelingHealthChip);

public:
  plEngineModelingHealthChip(plEngineViewWidget* pView, plModelingPanel* pPanel);
  ~plEngineModelingHealthChip();

  plEngineViewWidget* GetView() const { return m_pView; }

  /// The issue count changed: the chip is rebuilt.
  void Invalidate();

private:
  void ViewDestroyingHandler(plEngineViewWidget& ref_view);
  bool FollowPanel();
  void Detach();
  void Rebuild();

  plEngineViewWidget* m_pView = nullptr;
  plModelingPanel* m_pModelingPanel = nullptr;
  plEditorUiEngineViewPanel* m_pPanel = nullptr;
  plEditorUiContent* m_pContent = nullptr; ///< a child of m_pPanel
  plEventSubscriptionID m_ViewSubscription = 0;
  plEditorUiTimerGroup m_Timers; ///< follows the panel and runs the click after its event
  plUInt32 m_uiShownCount = 0;
};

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

/// \brief The marking menu (ModelingMarkingMenu.cpp): every modeling tool, reached from a ring of eight around the
/// cursor and a list under it, with sub-menus. The ring follows the sub-mode: its most used tools, Modes at the bottom
/// and, in the sub-object modes, Select at the bottom left. The list holds the rest, the CSG, Pivot, Texture and Output
/// sub-menus, the toggles, Health and Leave Brush Tool. Tools that cannot run right now are dimmed. It shows in a popup
/// window of the engine shell, shaped to its wedges, plates and list, so the view shows between them.
///
/// Resting on a sub-menu item or moving past its label opens it at the cursor. Releasing the menu key over an item picks
/// it; a tap leaves the menu open for clicks. A press in the centre or Esc goes back a level, the menu key again or a
/// press beside the menu closes it.
namespace plModelingEngineUi
{
  /// \brief Opens the marking menu at the cursor. Picking an item runs it on the document's modeling panel. False when
  /// there is no engine window.
  PL_EDITORPLUGINMODELING_DLL bool ShowShellMarkingMenu(plDocument* pDocument, plBrushSubMode::Enum currentMode);

  /// Whether the marking menu is open.
  PL_EDITORPLUGINMODELING_DLL bool IsShellMarkingMenuOpen();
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

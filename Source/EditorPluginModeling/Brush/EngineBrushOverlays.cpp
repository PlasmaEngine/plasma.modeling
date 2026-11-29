#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorFramework/DocumentWindow/EngineDocumentWindow.h>
#include <EditorFramework/DocumentWindow/EngineViewWidget.h>
#include <EditorFramework/EngineShell/EngineViewPanel.h>
#include <EditorPluginModeling/Brush/EngineBrushOverlays.h>
#include <EditorPluginModeling/Brush/EngineModelingPanel.h>
#include <EditorPluginModeling/Brush/ModelingPanel.h>
#include <EditorUi/Content.h>
#include <EditorUi/Drawings.h>
#include <EditorUi/KeyChord.h>
#include <EditorUi/PopupMenu.h>
#include <EditorUi/Runtime.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Widgets.h>
#include <EditorUi/WindowHost.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <GameUiPlugin/Components/UiMessages.h>
#include <GameUiPlugin/Elements/UiDrawList.h>
#include <GameUiPlugin/Elements/UiElements.h>

namespace
{
  /// The overlay's place over the view slot, from its top-left.
  constexpr float s_fOverlayMargin = 10.0f;

  // health chip
  constexpr float s_fHealthChipHeight = 26.0f;
  constexpr plUInt32 s_uiHealthFontSize = plEditorUi::FontSize - 1;

  void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  /// The health chip's content: what it draws, and its click.
  class plEditorUiModelingHealthChip : public plEditorUiContent
  {
  public:
    plEditorUiModelingHealthChip()
      : plEditorUiContent("Modeling.HealthChip")
    {
    }

    plDelegate<void()> m_OnClick;

  protected:
    void OnUiEvent(const plMsgUiEvent& event) override
    {
      if (event.m_sIdentifier.GetView() == "Mo.health" && m_OnClick.IsValid())
        m_OnClick();
    }
  };

  /// The view the overlay shows the section row and plate in: the one last pressed in, else the window's first.
  bool IsActiveView(const plEngineViewWidget* pView)
  {
    const plEngineDocumentWindow* pWindow = pView->GetDocumentWindow();
    if (pWindow == nullptr || pWindow->GetViewWidgets().GetCount() <= 1)
      return true;

    const plEngineViewWidget* pFocused = plEngineViewWidget::GetEngineShellFocusedView();
    for (const plEngineViewWidget* pOther : pWindow->GetViewWidgets())
    {
      if (pOther == pFocused)
        return pOther == pView;
    }

    return pWindow->GetViewWidgets()[0] == pView;
  }
} // namespace

//////////////////////////////////////////////////////////////////////////
// modeling overlay

plEngineModelingOverlay::plEngineModelingOverlay(plEngineViewWidget* pView, plBrushToolContext* pContext, plModelingPanel* pPanel)
  : m_pView(pView)
  , m_pContext(pContext)
  , m_pModelingPanel(pPanel)
{
  m_ViewSubscription = m_pView->m_Destroying.AddEventHandler(plMakeDelegate(&plEngineModelingOverlay::ViewDestroyingHandler, this));

  // handle occlusion follows the camera, the overlay follows the view into the panel that shows it, and the full overlay
  // follows the active view
  m_Timers.Start(plTime::MakeFromMilliseconds(100), [this]()
    { Poll(); }, true);

  UpdateFull();
  FollowPanel();
}

plEngineModelingOverlay::~plEngineModelingOverlay()
{
  m_Timers.StopAll();
  Detach();

  if (m_pView != nullptr)
    m_pView->m_Destroying.RemoveEventHandler(m_ViewSubscription);
}

void plEngineModelingOverlay::ViewDestroyingHandler(plEngineViewWidget& ref_view)
{
  PL_IGNORE_UNUSED(ref_view);

  // the view goes with its window before the tool does; its event goes with it
  Detach();
  m_pView = nullptr;
  m_ViewSubscription = 0;
}

bool plEngineModelingOverlay::FollowPanel()
{
  plEditorUiEngineViewPanel* pPanel = m_pView != nullptr ? plEditorUiEngineViewPanel::FindForView(m_pView) : nullptr;
  if (pPanel == m_pPanel)
    return m_pPanel != nullptr;

  // a panel that no longer shows the view may be gone, and its children with it: the overlay only forgets it
  m_pPanel = pPanel;
  m_pContent = nullptr;

  // the scene's panel goes when the scene closes, which can be before the tool
  m_pModelingPanel = plModelingPanelManager::GetPanel(m_pContext->GetDocument());

  if (m_pPanel == nullptr || m_pModelingPanel == nullptr)
    return false;

  plEngineModelingView* pContent = PL_DEFAULT_NEW(plEngineModelingView, m_pModelingPanel, m_pContext);
  pContent->SetCompact(!m_bFull);

  // the overlay covers only its plates: the view shows around them
  pContent->m_OnLayout = [this](const plVec2& vSize, plArrayPtr<const plRectFloat> coverRects)
  {
    if (m_pPanel != nullptr && m_pContent != nullptr)
      m_pPanel->SetOverlayChild(*m_pContent, plRectFloat(s_fOverlayMargin, s_fOverlayMargin, vSize.x, vSize.y), coverRects);
  };

  // the keys move after the event that asked for them
  pContent->m_OnHoldKeys = [this](bool bHold)
  {
    m_Timers.Start(plTime::MakeZero(), [this, bHold]()
      {
        if (m_pPanel != nullptr && m_pContent != nullptr)
          m_pPanel->SetOverlayChildFocus(*m_pContent, bHold);
      });
  };

  m_pContent = static_cast<plEngineModelingView*>(m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pContent, plFoundation::GetDefaultAllocator())));
  return true;
}

void plEngineModelingOverlay::Detach()
{
  // removing the child also ends it being an overlay and gives back the keys it held
  if (m_pPanel != nullptr && m_pContent != nullptr && m_pView != nullptr && plEditorUiEngineViewPanel::FindForView(m_pView) == m_pPanel)
  {
    m_pPanel->SetOverlayChildFocus(*m_pContent, false);
    m_pPanel->RemoveChild(m_pContent);
  }

  m_pPanel = nullptr;
  m_pContent = nullptr;
}

void plEngineModelingOverlay::UpdateFull()
{
  m_bFull = m_pView == nullptr || IsActiveView(m_pView);
}

void plEngineModelingOverlay::Poll()
{
  m_pContext->UpdateForCamera();

  if (!FollowPanel() || m_pContent == nullptr)
    return;

  UpdateFull();
  m_pContent->SetCompact(!m_bFull);

  // the room the rows wrap in and the plate fits in
  const plVec2 vView = m_pView->GetViewportSize();
  m_pContent->SetAvailableSize(plVec2(vView.x - 2.0f * s_fOverlayMargin, vView.y - 2.0f * s_fOverlayMargin));
}

//////////////////////////////////////////////////////////////////////////
// health chip

plEngineModelingHealthChip::plEngineModelingHealthChip(plEngineViewWidget* pView, plModelingPanel* pPanel)
  : m_pView(pView)
  , m_pModelingPanel(pPanel)
{
  m_ViewSubscription = m_pView->m_Destroying.AddEventHandler(plMakeDelegate(&plEngineModelingHealthChip::ViewDestroyingHandler, this));

  m_Timers.Start(plTime::MakeFromMilliseconds(250), [this]()
    {
      const plEditorUiContent* pShown = m_pContent;
      if (FollowPanel() && (m_pContent != pShown || m_uiShownCount != m_pModelingPanel->GetHealthIssues().GetCount()))
        Rebuild();
    }, true);

  FollowPanel();
  Rebuild();
}

plEngineModelingHealthChip::~plEngineModelingHealthChip()
{
  m_Timers.StopAll();
  Detach();

  if (m_pView != nullptr)
    m_pView->m_Destroying.RemoveEventHandler(m_ViewSubscription);
}

void plEngineModelingHealthChip::Invalidate()
{
  Rebuild();
}

void plEngineModelingHealthChip::ViewDestroyingHandler(plEngineViewWidget& ref_view)
{
  PL_IGNORE_UNUSED(ref_view);

  Detach();
  m_pView = nullptr;
  m_ViewSubscription = 0;
}

bool plEngineModelingHealthChip::FollowPanel()
{
  plEditorUiEngineViewPanel* pPanel = m_pView != nullptr ? plEditorUiEngineViewPanel::FindForView(m_pView) : nullptr;
  if (pPanel == m_pPanel)
    return m_pPanel != nullptr;

  m_pPanel = pPanel;
  m_pContent = nullptr;

  if (m_pPanel == nullptr)
    return false;

  // the click turns the tool on, which puts the modeling overlay into this panel: it runs after the click's event
  plEditorUiModelingHealthChip* pContent = PL_DEFAULT_NEW(plEditorUiModelingHealthChip);
  pContent->m_OnClick = [this]()
  {
    plModelingPanel* pModelingPanel = m_pModelingPanel;
    plEditorUiRuntime::RunAfterFrame([pModelingPanel]()
      {
        // the panel may have gone with its scene in the meantime
        for (plDocumentManager* pManager : plDocumentManager::GetAllDocumentManagers())
        {
          for (plDocument* pDocument : pManager->GetAllOpenDocuments())
          {
            if (plModelingPanelManager::GetPanel(pDocument) == pModelingPanel)
              pModelingPanel->OpenHealth();
          }
        }
      });
  };

  m_pContent = m_pPanel->AddChild(plUniquePtr<plEditorUiContent>(pContent, plFoundation::GetDefaultAllocator()));
  return true;
}

void plEngineModelingHealthChip::Detach()
{
  if (m_pPanel != nullptr && m_pContent != nullptr && m_pView != nullptr && plEditorUiEngineViewPanel::FindForView(m_pView) == m_pPanel)
    m_pPanel->RemoveChild(m_pContent);

  m_pPanel = nullptr;
  m_pContent = nullptr;
}

void plEngineModelingHealthChip::Rebuild()
{
  using namespace plEditorUi;

  if (m_pContent == nullptr || !m_pContent->IsReady())
    return;

  m_uiShownCount = m_pModelingPanel->GetHealthIssues().GetCount();

  plStringBuilder sLabel;
  sLabel.SetFormat(m_uiShownCount == 1 ? "{} brush issue" : "{} brush issues", m_uiShownCount);

  const float fLabel = plMath::Ceil(MeasureText(sLabel, s_uiHealthFontSize));
  const float fWidth = 8.0f + 14.0f + 6.0f + fLabel + 10.0f;

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = plColorGammaUB(0, 0, 0, 0);

  // a pill in the warning colour; the button fills it
  plUiButton* pButton = Button(pRoot, {}, "Mo.health");
  pButton->ClearChildren();
  Place(pButton, 0.0f, 0.0f, fWidth, s_fHealthChipHeight);
  pButton->m_Color = Background();
  pButton->m_HoverColor = Raised();
  pButton->m_PressedColor = Raised();
  pButton->m_fBorderWidth = 1.0f;
  pButton->m_BorderColor = Line();
  pButton->m_vCornerRadius = plVec4(6);
  pButton->m_hStyle = GetGhostStyle();

  plUiImage* pIcon = SvgImage(pButton, IconPath(Icon::Warning));
  Place(pIcon, 8.0f, (s_fHealthChipHeight - 14.0f) * 0.5f, 14.0f, 14.0f);
  pIcon->m_Color = Warning();

  plUiText* pText = Text(pButton, sLabel);
  Place(pText, 8.0f + 14.0f + 6.0f, 0.0f, fLabel + 2.0f, s_fHealthChipHeight);
  pText->m_uiFontSize = s_uiHealthFontSize;
  pText->m_Color = Warning();

  SetToolTip(m_pContent->GetSurface()->GetBlackboard(), "Mo.health", "Problems in this scene's brushes: click to open the Brush tool's Health list");

  m_pContent->SetDocument(Finish(pRoot));

  const plRectFloat cover[] = {plRectFloat(0.0f, 0.0f, fWidth, s_fHealthChipHeight)};
  m_pPanel->SetOverlayChild(*m_pContent, plRectFloat(s_fOverlayMargin, s_fOverlayMargin, fWidth, s_fHealthChipHeight), cover);
}

PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_EngineBrushOverlays);

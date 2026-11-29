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
  using plModelingEngineUi::MarkingMenuItemCount;

  /// The overlay's place over the view slot, from its top-left.
  constexpr float s_fOverlayMargin = 10.0f;

  // health chip
  constexpr float s_fHealthChipHeight = 26.0f;
  constexpr plUInt32 s_uiHealthFontSize = plEditorUi::FontSize - 1;

  // marking menu
  constexpr float s_fMenuWidth = 420.0f;
  constexpr float s_fMenuHeight = 280.0f;

  /// clockwise from the top
  const plModelingCommand::Enum c_MenuEntries[MarkingMenuItemCount] = {
    plModelingCommand::ModeFace,
    plModelingCommand::Extrude,
    plModelingCommand::ModeObject,
    plModelingCommand::Clip,
    plModelingCommand::ModeEdge,
    plModelingCommand::Bevel,
    plModelingCommand::ModeVertex,
    plModelingCommand::LoopCut,
  };

  void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  plVec2 GetMenuCenter()
  {
    return plVec2(s_fMenuWidth * 0.5f, s_fMenuHeight * 0.5f);
  }

  bool IsCurrentMode(plModelingCommand::Enum cmd, plBrushSubMode::Enum currentMode)
  {
    return (cmd == plModelingCommand::ModeObject && currentMode == plBrushSubMode::Object) || (cmd == plModelingCommand::ModeVertex && currentMode == plBrushSubMode::Vertex) ||
           (cmd == plModelingCommand::ModeEdge && currentMode == plBrushSubMode::Edge) || (cmd == plModelingCommand::ModeFace && currentMode == plBrushSubMode::Face);
  }

  /// An item's label plate in logical units of the menu, as plEditorUiDraw::MarkingMenu places it, with its shadow.
  plRectFloat GetPlateRect(const plVec2& vCenter, plUInt32 uiItem, plStringView sLabel, plStringView sShortcut)
  {
    constexpr float fPlateHeight = 22.0f;
    const float fStep = 2.0f * plMath::Pi<float>() / MarkingMenuItemCount;
    const float fLabel = plMath::Ceil(plEditorUi::MeasureText(sLabel, plEditorUi::FontSize - 1));
    const float fKey = sShortcut.IsEmpty() ? 0.0f : plMath::Ceil(plEditorUi::MeasureCodeText(sShortcut, plEditorUi::MinFontSize)) + 8.0f;
    const float fWidth = 12.0f + fLabel + (fKey > 0.0f ? 6.0f + fKey : 0.0f);
    const float fAngle = -plMath::Pi<float>() * 0.5f + uiItem * fStep;
    const float fX = vCenter.x + plMath::Cos(plAngle::MakeFromRadian(fAngle)) * 128.0f;
    const float fY = vCenter.y + plMath::Sin(plAngle::MakeFromRadian(fAngle)) * 128.0f * 0.86f;
    return plRectFloat(plMath::Round(fX - fWidth * 0.5f) - 2.0f, plMath::Round(fY - fPlateHeight * 0.5f), fWidth + 4.0f, fPlateHeight + 4.0f);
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

//////////////////////////////////////////////////////////////////////////
// marking menu in the engine shell

namespace
{
  /// The marking menu in a popup window of the engine shell, at the cursor over a view (see plModelingEngineUi). The
  /// pointer is followed wherever it is, so moving toward an item highlights it also over the view; a press anywhere picks the highlighted item or, near the centre, closes the menu.
  /// The keys come through the popup key handler of the windows (and the view slots): Esc or the menu key again close
  /// it, releasing the menu key after moving toward an item picks it.
  class plShellMarkingMenu
  {
  public:
    static bool Show(plDocument* pDocument, plBrushSubMode::Enum currentMode);
    static void Close();
    static plShellMarkingMenu* GetOpen() { return s_pOpen; }

    ~plShellMarkingMenu()
    {
      if (m_pHost != nullptr && m_UpdateSubscription != 0)
        m_pHost->m_BeforeUpdate.RemoveEventHandler(m_UpdateSubscription);
    }

  private:
    void Publish();
    void ApplyShape();
    void FollowPointer();
    void Pick();
    bool IsMenuKey(const plEditorPlatformEvent& event) const;

    void OnBeforeUpdate(plEditorUiWindowHost& ref_host) { FollowPointer(); }
    static bool HandleKey(const plEditorPlatformEvent& event);
    static void OnPointerPressed(plEditorUiWindowHost& ref_host);
    static void OnFocusLost(plEditorUiWindowHost& ref_host);
    static void DeleteLater(plShellMarkingMenu* pMenu);

    static plShellMarkingMenu* s_pOpen;
    static bool s_bListening;

    plEditorUiWindowHost* m_pOwner = nullptr;
    plUniquePtr<plEditorUiWindowHost> m_pHost;
    plEventSubscriptionID m_UpdateSubscription = 0;
    plDocument* m_pDocument = nullptr;
    plString m_Labels[MarkingMenuItemCount];
    plString m_Shortcuts[MarkingMenuItemCount];
    bool m_Current[MarkingMenuItemCount] = {};
    plKeyChord m_MenuKey;
    plInt32 m_iHovered = -1;
  };

  plShellMarkingMenu* plShellMarkingMenu::s_pOpen = nullptr;
  bool plShellMarkingMenu::s_bListening = false;

  bool plShellMarkingMenu::Show(plDocument* pDocument, plBrushSubMode::Enum currentMode)
  {
    plEditorUiWindowHost* pOwner = plEditorUiWindowHost::FindHost(plEditorUiWindowHost::GetDialogOwner());
    if (pOwner == nullptr)
      return false;

    Close();
    plEditorUiPopupMenu::CloseAll();

    plEditorPlatformWindowDesc desc;
    desc.m_sTitle = "Marking Menu";
    desc.m_Kind = plEditorPlatformWindowKind::Popup;
    desc.m_pOwner = &pOwner->GetWindow();
    desc.m_Size = plSizeU32(static_cast<plUInt32>(s_fMenuWidth), static_cast<plUInt32>(s_fMenuHeight));

    plShellMarkingMenu* pMenu = PL_DEFAULT_NEW(plShellMarkingMenu);
    pMenu->m_pHost = PL_DEFAULT_NEW(plEditorUiWindowHost, desc, "Modeling.MarkingMenu");
    if (!pMenu->m_pHost->IsReady())
    {
      PL_DEFAULT_DELETE(pMenu);
      return false;
    }

    pMenu->m_pOwner = pOwner;
    pMenu->m_pDocument = pDocument;
    plKeyChord::Parse(plBrushActions::GetShortcutText(plModelingCommand::MarkingMenu), pMenu->m_MenuKey).IgnoreResult();
    for (plUInt32 i = 0; i < MarkingMenuItemCount; ++i)
    {
      const plModelingCommand::Enum cmd = c_MenuEntries[i];
      pMenu->m_Labels[i] = plBrushActions::GetDisplayName(cmd);
      pMenu->m_Shortcuts[i] = plBrushActions::GetShortcutText(cmd);
      pMenu->m_Current[i] = IsCurrentMode(cmd, currentMode);
    }

    pMenu->m_pHost->SetUiScale(pOwner->GetUiScale());

    plUiPanel* pRoot = plEditorUi::Panel();
    pRoot->m_Color = plEditorUi::Background();
    plEditorUi::DrawList(pRoot, "MarkingMenu", "MarkingMenu.Drawing");
    pMenu->m_pHost->SetDocument(plEditorUi::Finish(pRoot));
    pMenu->Publish();

    // centred on the cursor
    const plVec2 vPixels = pOwner->LogicalToPixels(plVec2(s_fMenuWidth, s_fMenuHeight)) - pOwner->LogicalToPixels(plVec2::MakeZero());
    const plInt32 iWidth = static_cast<plInt32>(plMath::Ceil(vPixels.x));
    const plInt32 iHeight = static_cast<plInt32>(plMath::Ceil(vPixels.y));
    const plVec2I32 vCursor = plEditorPlatform::GetCursorScreenPosition();
    pMenu->m_pHost->GetWindow().SetClientScreenRect(plRectI32(vCursor.x - iWidth / 2, vCursor.y - iHeight / 2, iWidth, iHeight));
    pMenu->ApplyShape();
    pMenu->m_pHost->GetWindow().Show(false);

    // presses and focus changes are followed from the first menu on (a handler cannot be added or removed while the
    // event that opens or closes a menu is broadcast); keys go to the menu while it is open
    if (!s_bListening)
    {
      s_bListening = true;
      plEditorUiWindowHost::s_PointerPressed.AddEventHandler(plMakeDelegate(&plShellMarkingMenu::OnPointerPressed));
      plEditorUiWindowHost::s_FocusLost.AddEventHandler(plMakeDelegate(&plShellMarkingMenu::OnFocusLost));
    }
    plEditorUiWindowHost::SetPopupKeyHandler(plEditorUiWindowHost::PopupKeyHandler(&plShellMarkingMenu::HandleKey));

    pMenu->m_UpdateSubscription = pMenu->m_pHost->m_BeforeUpdate.AddEventHandler(plMakeDelegate(&plShellMarkingMenu::OnBeforeUpdate, pMenu));

    s_pOpen = pMenu;
    return true;
  }

  void plShellMarkingMenu::Close()
  {
    plShellMarkingMenu* pMenu = s_pOpen;
    if (pMenu == nullptr)
      return;

    s_pOpen = nullptr;
    plEditorUiWindowHost::SetPopupKeyHandler({});
    pMenu->m_pHost->GetWindow().Hide();
    DeleteLater(pMenu);
  }

  void plShellMarkingMenu::DeleteLater(plShellMarkingMenu* pMenu)
  {
    // after the frame, or later while its window is still delivering an event
    plEditorUiRuntime::RunAfterFrame([pMenu]() mutable
      {
        if (pMenu->m_pHost->GetWindow().IsDeliveringEvent())
          DeleteLater(pMenu);
        else
          PL_DEFAULT_DELETE(pMenu);
      });
  }

  void plShellMarkingMenu::Publish()
  {
    plHybridArray<plEditorUiDraw::MarkingMenuItem, MarkingMenuItemCount> items;
    for (plUInt32 i = 0; i < MarkingMenuItemCount; ++i)
    {
      plEditorUiDraw::MarkingMenuItem& item = items.ExpandAndGetRef();
      item.m_sLabel = m_Labels[i];
      item.m_sShortcut = m_Shortcuts[i];
      item.m_bCurrent = m_Current[i];
    }

    plUiDrawListWriter writer;
    plEditorUiDraw::MarkingMenu(writer, GetMenuCenter(), items, m_iHovered);
    writer.Publish(m_pHost->GetSurface().GetBlackboard(), plMakeHashedString("MarkingMenu.Drawing"));
    m_pHost->RequestRedraw();
  }

  void plShellMarkingMenu::ApplyShape()
  {
    // the window keeps the ring of wedges, the centre dot and the label plates, row by row; the view shows elsewhere
    const plVec2 vCenter = GetMenuCenter();
    const float fPixels = (m_pHost->LogicalToPixels(plVec2(1, 0)) - m_pHost->LogicalToPixels(plVec2::MakeZero())).x;
    const plRectI32 client = m_pHost->GetWindow().GetClientScreenRect();

    plDynamicArray<plRectI32> shape;
    auto addSpan = [&](plInt32 y, float fLeft, float fRight)
    {
      const plInt32 x0 = static_cast<plInt32>(plMath::Floor(fLeft * fPixels));
      const plInt32 x1 = static_cast<plInt32>(plMath::Ceil(fRight * fPixels));
      if (x1 > x0)
        shape.PushBack(plRectI32(x0, y, x1 - x0, 1));
    };

    const float fOuter = plEditorUiDraw::MarkingMenuOuterRadius + 1.5f;
    const float fInner = plEditorUiDraw::MarkingMenuInnerRadius - 1.5f;
    constexpr float fDot = 8.0f;
    for (plInt32 y = 0; y < client.height; ++y)
    {
      const float fDy = (y + 0.5f) / fPixels - vCenter.y;
      if (plMath::Abs(fDy) >= fOuter)
        continue;

      const float fOut = plMath::Sqrt(fOuter * fOuter - fDy * fDy);
      if (plMath::Abs(fDy) < fInner)
      {
        const float fIn = plMath::Sqrt(fInner * fInner - fDy * fDy);
        addSpan(y, vCenter.x - fOut, vCenter.x - fIn);
        addSpan(y, vCenter.x + fIn, vCenter.x + fOut);
      }
      else
      {
        addSpan(y, vCenter.x - fOut, vCenter.x + fOut);
      }

      if (plMath::Abs(fDy) < fDot)
      {
        const float fHalf = plMath::Sqrt(fDot * fDot - fDy * fDy);
        addSpan(y, vCenter.x - fHalf, vCenter.x + fHalf);
      }
    }

    for (plUInt32 k = 0; k < MarkingMenuItemCount; ++k)
    {
      const plRectFloat plate = GetPlateRect(vCenter, k, m_Labels[k], m_Shortcuts[k]);
      const plInt32 x = static_cast<plInt32>(plMath::Floor(plate.x * fPixels));
      const plInt32 y = static_cast<plInt32>(plMath::Floor(plate.y * fPixels));
      shape.PushBack(plRectI32(x, y, static_cast<plInt32>(plMath::Ceil(plate.Right() * fPixels)) - x, static_cast<plInt32>(plMath::Ceil(plate.Bottom() * fPixels)) - y));
    }

    m_pHost->GetWindow().SetShape(shape);
  }

  void plShellMarkingMenu::FollowPointer()
  {
    const plRectI32 client = m_pHost->GetWindow().GetClientScreenRect();
    const plVec2I32 vCursor = plEditorPlatform::GetCursorScreenPosition();
    const plVec2 vLocal = m_pHost->PixelsToLogical(plVec2(static_cast<float>(vCursor.x - client.x), static_cast<float>(vCursor.y - client.y)));

    const plInt32 iHovered = plEditorUiDraw::MarkingMenuItemAt(GetMenuCenter(), MarkingMenuItemCount, vLocal);
    if (iHovered == m_iHovered)
      return;

    m_iHovered = iHovered;
    Publish();
  }

  void plShellMarkingMenu::Pick()
  {
    FollowPointer();

    // run once the menu is gone: the command may change the selection and the views
    plDocument* pDocument = m_pDocument;
    const plInt32 iItem = m_iHovered;
    Close();

    if (iItem >= 0)
    {
      const plModelingCommand::Enum cmd = c_MenuEntries[iItem];
      plEditorUiRuntime::RunAfterFrame([pDocument, cmd]()
        { plBrushActions::Execute(pDocument, cmd).IgnoreResult(); });
    }
  }

  bool plShellMarkingMenu::IsMenuKey(const plEditorPlatformEvent& event) const
  {
    // a release's modifiers can differ from the press's
    return m_MenuKey.IsValid() && event.m_Key == m_MenuKey.m_Key;
  }

  bool plShellMarkingMenu::HandleKey(const plEditorPlatformEvent& event)
  {
    plShellMarkingMenu* pMenu = s_pOpen;
    if (pMenu == nullptr)
      return false;

    // the menu has the keyboard: every key stops here
    if (event.m_bRepeat)
      return true;

    if (event.m_Type == plEditorPlatformEvent::Type::KeyDown && (event.m_Key == plEditorPlatformKey::Escape || pMenu->IsMenuKey(event)))
    {
      Close();
    }
    else if (event.m_Type == plEditorPlatformEvent::Type::KeyUp && pMenu->IsMenuKey(event))
    {
      // a flick: hold the menu key, move toward an item, let go
      pMenu->FollowPointer();
      if (pMenu->m_iHovered >= 0)
        pMenu->Pick();
    }

    return true;
  }

  void plShellMarkingMenu::OnPointerPressed(plEditorUiWindowHost& ref_host)
  {
    // a press toward an item picks it, wherever it is; one near the centre closes the menu
    if (s_pOpen != nullptr)
      s_pOpen->Pick();
  }

  void plShellMarkingMenu::OnFocusLost(plEditorUiWindowHost& ref_host)
  {
    // the window the menu belongs to lost the keyboard to another application or window
    if (s_pOpen != nullptr && &ref_host == s_pOpen->m_pOwner)
      Close();
  }
} // namespace

bool plModelingEngineUi::ShowShellMarkingMenu(plDocument* pDocument, plBrushSubMode::Enum currentMode)
{
  return plShellMarkingMenu::Show(pDocument, currentMode);
}

bool plModelingEngineUi::IsShellMarkingMenuOpen()
{
  return plShellMarkingMenu::GetOpen() != nullptr;
}


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_EngineBrushOverlays);

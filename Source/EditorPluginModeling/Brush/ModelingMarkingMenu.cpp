#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorPluginModeling/Brush/BrushEditTool.h>
#include <EditorPluginModeling/Brush/EngineBrushOverlays.h>
#include <EditorPluginModeling/Brush/ModelingPanel.h>
#include <EditorPluginModeling/Brush/ModelingPanelContent.h>
#include <EditorUi/Content.h>
#include <EditorUi/KeyChord.h>
#include <EditorUi/PopupMenu.h>
#include <EditorUi/Runtime.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Widgets.h>
#include <EditorUi/WindowHost.h>
#include <GameUiPlugin/Elements/UiDrawList.h>
#include <GameUiPlugin/Elements/UiElements.h>

#include <functional>

namespace
{
  using Cmd = plModelingCommand;

  constexpr plUInt32 s_uiRingSlots = 8;

  // the ring, in logical units around its centre
  constexpr float s_fInner = 34.0f;
  constexpr float s_fOuter = 104.0f;
  constexpr float s_fLabelRadius = 128.0f;
  constexpr float s_fLabelSquash = 0.86f;
  constexpr float s_fPlateHeight = 22.0f;
  constexpr float s_fGap = 0.02f;
  constexpr plUInt32 s_uiArcSteps = 10;

  /// Moving this far from the centre toward a sub-menu item opens it straight away (a flick past its label).
  constexpr float s_fFlickRadius = s_fLabelRadius + 30.0f;

  /// Resting this long on a sub-menu item opens it.
  constexpr plInt64 s_iDwellMilliseconds = 280;

  // the list under (or over) the ring
  constexpr float s_fListWidth = 230.0f;
  constexpr float s_fListGap = 136.0f; ///< from the ring's centre to the list's near edge
  constexpr float s_fRowHeight = 22.0f;
  constexpr float s_fSeparatorHeight = 9.0f;
  constexpr float s_fListPadding = 4.0f;

  constexpr plUInt32 s_uiLabelSize = plEditorUi::FontSize - 1;
  constexpr plUInt32 s_uiKeySize = plEditorUi::MinFontSize;

  struct Menu;

  /// An entry of the marking menu: a command, a toggle, or a sub-menu. An empty ring slot has no label.
  struct MenuItem
  {
    plString m_sLabel;
    plString m_sKey;
    bool m_bEnabled = true;
    bool m_bChecked = false;
    bool m_bWarning = false;
    bool m_bSeparator = false;

    /// Fills the sub-menu this item opens.
    std::function<void(Menu&)> m_OpenSub;

    /// What picking it does, once the menu is gone.
    std::function<void(plModelingPanel&)> m_Run;

    bool IsUsed() const { return !m_sLabel.IsEmpty(); }
    bool IsSub() const { return m_OpenSub != nullptr; }
  };

  /// One level of the marking menu: up to eight items on the ring, clockwise from the top, and the rest in a list.
  struct Menu
  {
    plString m_sTitle;
    MenuItem m_Ring[s_uiRingSlots];
    plDynamicArray<MenuItem> m_List;
  };

  //////////////////////////////////////////////////////////////////////////
  // what the menu offers

  MenuItem CommandItem(const plModelingPanel& panel, Cmd::Enum cmd)
  {
    MenuItem item;
    item.m_sLabel = plBrushActions::GetDisplayName(cmd);
    item.m_sKey = plBrushActions::GetShortcutText(cmd);
    item.m_bEnabled = panel.IsCommandEnabled(cmd);
    item.m_bChecked = cmd == Cmd::EditPivot && panel.IsPivotEditActive();
    item.m_Run = [cmd](plModelingPanel& ref_panel)
    { ref_panel.RunCommand(cmd); };
    return item;
  }

  MenuItem SubItem(plStringView sLabel, std::function<void(Menu&)> openSub)
  {
    MenuItem item;
    item.m_sLabel = sLabel;
    item.m_OpenSub = std::move(openSub);
    return item;
  }

  MenuItem ActionItem(plStringView sLabel, plStringView sKey, bool bEnabled, bool bChecked, std::function<void(plModelingPanel&)> run)
  {
    MenuItem item;
    item.m_sLabel = sLabel;
    item.m_sKey = sKey;
    item.m_bEnabled = bEnabled;
    item.m_bChecked = bChecked;
    item.m_Run = std::move(run);
    return item;
  }

  MenuItem Separator()
  {
    MenuItem item;
    item.m_bSeparator = true;
    return item;
  }

  /// The first eight items on the ring, the rest in the list.
  void Spread(Menu& ref_menu, plArrayPtr<const MenuItem> items)
  {
    for (plUInt32 i = 0; i < items.GetCount(); ++i)
    {
      if (i < s_uiRingSlots)
        ref_menu.m_Ring[i] = items[i];
      else
        ref_menu.m_List.PushBack(items[i]);
    }
  }

  void AddGroup(plDynamicArray<MenuItem>& ref_items, const plModelingPanel& panel, plInt32 iGroup, plInt32 iMode)
  {
    for (Cmd::Enum cmd : plModelingPanelContent::GetCommandGroups()[iGroup].m_Commands)
    {
      if (plModelingPanelContent::AppliesToMode(cmd, iMode))
        ref_items.PushBack(CommandItem(panel, cmd));
    }
  }

  void FillModes(Menu& ref_menu, const plModelingPanel& panel)
  {
    // on the compass points, the same in every mode: Space, S, N is always Face mode
    const Cmd::Enum commands[] = {Cmd::ModeObject, Cmd::ModeVertex, Cmd::ModeEdge, Cmd::ModeFace};
    const plUInt32 uiSlots[] = {4, 6, 2, 0};

    ref_menu.m_sTitle = "Modes";
    for (plInt32 i = 0; i < 4; ++i)
    {
      MenuItem item = CommandItem(panel, commands[i]);
      item.m_bChecked = panel.GetCheckedMode() == i;

      // picking the mode the tool is in changes nothing (Object Mode would leave the tool)
      item.m_Run = [i](plModelingPanel& ref_panel)
      {
        if (ref_panel.GetCheckedMode() != i)
          ref_panel.PickMode(i);
      };

      ref_menu.m_Ring[uiSlots[i]] = item;
    }
  }

  void FillDraw(Menu& ref_menu, const plModelingPanel& panel)
  {
    plHybridArray<MenuItem, 16> items;
    for (const plModelingPanelContent::Shape& shape : plModelingPanelContent::GetShapes())
    {
      const plInt32 iShape = shape.m_iShape;
      items.PushBack(ActionItem(shape.m_szLabel, {}, true, panel.GetArmedShape() == iShape, [iShape](plModelingPanel& ref_panel)
        { ref_panel.PickShape(iShape); }));
    }

    ref_menu.m_sTitle = "Draw";
    Spread(ref_menu, items);
  }

  void FillGroup(Menu& ref_menu, const plModelingPanel& panel, plInt32 iGroup, plInt32 iMode)
  {
    plHybridArray<MenuItem, 16> items;
    AddGroup(items, panel, iGroup, iMode);

    ref_menu.m_sTitle = plModelingPanelContent::GetCommandGroups()[iGroup].m_szTitle;
    Spread(ref_menu, items);
  }

  /// Select is a list: its names are long and its order is the panel's.
  void FillSelect(Menu& ref_menu, const plModelingPanel& panel, plInt32 iMode)
  {
    ref_menu.m_sTitle = "Select";
    AddGroup(ref_menu.m_List, panel, 0, iMode);
  }

  void FillJustify(Menu& ref_menu, const plModelingPanel& panel)
  {
    plHybridArray<MenuItem, 8> items;
    for (const plModelingPanelContent::JustifyMode& justify : plModelingPanelContent::GetJustifyModes())
    {
      const char cMode = justify.m_cMode;
      const char* szLabel = cMode == 'L' ? "Left" : cMode == 'R' ? "Right" : cMode == 'T' ? "Top" : cMode == 'B' ? "Bottom" : cMode == 'C' ? "Centre" : "Fit";
      items.PushBack(ActionItem(szLabel, {}, panel.HasTextureSelection(), false, [cMode](plModelingPanel& ref_panel)
        { ref_panel.Justify(cMode); }));
    }

    ref_menu.m_sTitle = "Justify";
    Spread(ref_menu, items);
  }

  void FillTexture(Menu& ref_menu, const plModelingPanel& panel)
  {
    const bool bFaces = panel.HasTextureSelection();
    const plModelingTextureSettings& settings = panel.GetTextureSettings();

    plHybridArray<MenuItem, 8> items;
    items.PushBack(ActionItem("Pick Texture", {}, bFaces, false, [](plModelingPanel& ref_panel)
      { ref_panel.SampleFace(); }));
    items.PushBack(ActionItem("Apply Texture", {}, bFaces, false, [](plModelingPanel& ref_panel)
      { ref_panel.ApplySample(); }));
    items.PushBack(ActionItem("Reset Projection", {}, bFaces, false, [](plModelingPanel& ref_panel)
      { ref_panel.ResetTexture(); }));
    items.PushBack(SubItem("Justify", [pPanel = &panel](Menu& ref_sub)
      { FillJustify(ref_sub, *pPanel); }));
    items.PushBack(ActionItem("World Aligned", {}, bFaces, bFaces && settings.m_bWorldAligned, [](plModelingPanel& ref_panel)
      {
        plModelingTextureSettings changed = ref_panel.GetTextureSettings();
        changed.m_bWorldAligned = !changed.m_bWorldAligned;
        ref_panel.ApplyTextureSettings(changed);
      }));
    items.PushBack(ActionItem("Hard Edges", {}, bFaces, bFaces && settings.m_bHardEdges, [](plModelingPanel& ref_panel)
      {
        plModelingTextureSettings changed = ref_panel.GetTextureSettings();
        changed.m_bHardEdges = !changed.m_bHardEdges;
        ref_panel.ApplyTextureSettings(changed);
      }));
    items.PushBack(ActionItem("Texture Settings...", {}, true, false, [](plModelingPanel& ref_panel)
      {
        // the overlay's Texture plate, for the tiling, offset and rotation fields
        ref_panel.SetSectionsShown(true);
        if (ref_panel.GetOpenSection(plBrushSubMode::Face) != plModelingPanelContent::Section::Texture)
          ref_panel.ToggleSection(plBrushSubMode::Face, plModelingPanelContent::Section::Texture);
      }));

    ref_menu.m_sTitle = "Texture";
    Spread(ref_menu, items);
  }

  void FillFacePicking(Menu& ref_menu, const plModelingPanel& panel)
  {
    const plInt32 iGranularity = panel.GetFaceGranularity();

    plHybridArray<MenuItem, 2> items;
    items.PushBack(ActionItem("CSG Faces", {}, true, iGranularity == plBrushFaceGranularity::Surface, [](plModelingPanel& ref_panel)
      { ref_panel.SetFaceGranularity(plBrushFaceGranularity::Surface); }));
    items.PushBack(ActionItem("Mesh Faces", {}, true, iGranularity == plBrushFaceGranularity::Polygon, [](plModelingPanel& ref_panel)
      { ref_panel.SetFaceGranularity(plBrushFaceGranularity::Polygon); }));

    // east and west, so the two sit apart
    ref_menu.m_sTitle = "Face Picking";
    ref_menu.m_Ring[6] = items[0];
    ref_menu.m_Ring[2] = items[1];
  }

  void FillOutput(Menu& ref_menu)
  {
    plHybridArray<MenuItem, 4> items;
    const plArrayPtr<const plModelingPanelContent::Output> outputs = plModelingPanelContent::GetOutputs();
    for (plUInt32 i = 0; i < outputs.GetCount(); ++i)
    {
      items.PushBack(ActionItem(outputs[i].m_szLabel, {}, true, false, [i](plModelingPanel& ref_panel)
        { ref_panel.RunOutput(i); }));
    }

    ref_menu.m_sTitle = "Output";
    Spread(ref_menu, items);
  }

  /// Health is a list: an issue's text is long. Each issue selects its brush, and its fix follows it.
  void FillHealth(Menu& ref_menu, const plModelingPanel& panel)
  {
    ref_menu.m_sTitle = "Health";

    const plDynamicArray<plModelingHealthIssue>& issues = panel.GetHealthIssues();
    for (plUInt32 i = 0; i < issues.GetCount(); ++i)
    {
      MenuItem& issue = ref_menu.m_List.ExpandAndGetRef();
      issue = ActionItem(issues[i].m_sText, {}, true, false, [i](plModelingPanel& ref_panel)
        { ref_panel.SelectHealthIssue(i); });
      issue.m_bWarning = true;

      if (!issues[i].m_sFix.IsEmpty())
      {
        ref_menu.m_List.PushBack(ActionItem(plStringBuilder("Fix: ", issues[i].m_sFix), {}, true, false, [i](plModelingPanel& ref_panel)
          { ref_panel.FixHealthIssue(i); }));
      }
    }
  }

  /// The main menu follows the mode: its most used tools on the ring, Modes always at the bottom and, in the sub-object
  /// modes, Select always at the bottom left. CSG is a capability of every mode, so each reaches its tools.
  void FillRoot(Menu& ref_menu, const plModelingPanel& panel, plInt32 iMode)
  {
    const plModelingPanel* pPanel = &panel;
    auto command = [&](Cmd::Enum cmd)
    { return CommandItem(panel, cmd); };
    auto modes = [pPanel]()
    { return SubItem("Modes", [pPanel](Menu& ref_sub)
        { FillModes(ref_sub, *pPanel); }); };
    auto select = [pPanel, iMode]()
    { return SubItem("Select", [pPanel, iMode](Menu& ref_sub)
        { FillSelect(ref_sub, *pPanel, iMode); }); };
    auto group = [pPanel, iMode](plInt32 iGroup)
    { return SubItem(plModelingPanelContent::GetCommandGroups()[iGroup].m_szTitle, [pPanel, iGroup, iMode](Menu& ref_sub)
        { FillGroup(ref_sub, *pPanel, iGroup, iMode); }); };
    constexpr plInt32 iCsg = 2;
    constexpr plInt32 iPivot = 3;
    constexpr plInt32 iUv = 4;

    plDynamicArray<MenuItem>& list = ref_menu.m_List;

    switch (iMode)
    {
      case plBrushSubMode::Vertex:
      {
        const MenuItem ring[] = {command(Cmd::Weld), command(Cmd::Connect), command(Cmd::Delete), command(Cmd::Grab), modes(), select(), command(Cmd::Scale), group(iPivot)};
        Spread(ref_menu, ring);
        list.PushBack(group(iCsg));
        break;
      }

      case plBrushSubMode::Edge:
      {
        const MenuItem ring[] = {command(Cmd::Bevel), command(Cmd::LoopCut), command(Cmd::FillHole), command(Cmd::Weld), modes(), select(), command(Cmd::Delete), command(Cmd::SelectLoop)};
        Spread(ref_menu, ring);
        list.PushBack(command(Cmd::SelectRing));
        list.PushBack(command(Cmd::Grab));
        list.PushBack(command(Cmd::Scale));
        list.PushBack(group(iCsg));
        list.PushBack(group(iPivot));
        list.PushBack(group(iUv));
        break;
      }

      case plBrushSubMode::Face:
      {
        const MenuItem ring[] = {command(Cmd::Extrude), command(Cmd::Inset), command(Cmd::Bridge), command(Cmd::Detach), modes(), select(), command(Cmd::Flip), command(Cmd::Subdivide)};
        Spread(ref_menu, ring);
        list.PushBack(command(Cmd::Triangulate));
        list.PushBack(command(Cmd::Flatten));
        list.PushBack(command(Cmd::Delete));
        list.PushBack(command(Cmd::Grab));
        list.PushBack(group(iCsg));
        list.PushBack(SubItem("Texture", [pPanel](Menu& ref_sub)
          { FillTexture(ref_sub, *pPanel); }));
        list.PushBack(SubItem("Face Picking", [pPanel](Menu& ref_sub)
          { FillFacePicking(ref_sub, *pPanel); }));
        list.PushBack(group(iPivot));
        list.PushBack(group(iUv));
        break;
      }

      default:
      {
        const MenuItem ring[] = {SubItem("Draw", [pPanel](Menu& ref_sub)
                                   { FillDraw(ref_sub, *pPanel); }),
          command(Cmd::ToggleCutter), command(Cmd::Clip), command(Cmd::Hollow), modes(), group(iPivot), command(Cmd::Union), command(Cmd::Group)};
        Spread(ref_menu, ring);
        list.PushBack(command(Cmd::Decompose));
        list.PushBack(command(Cmd::BakeCuts));
        list.PushBack(group(iUv));
        list.PushBack(SubItem("Output", [](Menu& ref_sub)
          { FillOutput(ref_sub); }));
        break;
      }
    }

    list.PushBack(Separator());
    list.PushBack(ActionItem(plBrushActions::GetDisplayName(Cmd::ToggleGridSnap), plBrushActions::GetShortcutText(Cmd::ToggleGridSnap), true, plBrushToolSettings::GetSnapToGrid(), [](plModelingPanel& ref_panel)
      { ref_panel.SetSnapToGrid(!plBrushToolSettings::GetSnapToGrid()); }));
    list.PushBack(ActionItem(plBrushActions::GetDisplayName(Cmd::ToggleSelectThrough), plBrushActions::GetShortcutText(Cmd::ToggleSelectThrough), true, panel.GetSelectThrough(), [](plModelingPanel& ref_panel)
      { ref_panel.SetSelectThrough(!ref_panel.GetSelectThrough()); }));
    list.PushBack(ActionItem(plBrushActions::GetDisplayName(Cmd::ToggleHiddenHandles), plBrushActions::GetShortcutText(Cmd::ToggleHiddenHandles), true, panel.GetShowHiddenHandles(), [](plModelingPanel& ref_panel)
      { ref_panel.SetShowHiddenHandles(!ref_panel.GetShowHiddenHandles()); }));
    list.PushBack(Separator());

    const plUInt32 uiIssues = panel.GetHealthIssues().GetCount();
    plStringBuilder sHealth = "Health";
    if (uiIssues > 0)
      sHealth.AppendFormat(" ({})", uiIssues);

    MenuItem& health = list.ExpandAndGetRef();
    health = SubItem(sHealth, [pPanel](Menu& ref_sub)
      { FillHealth(ref_sub, *pPanel); });
    health.m_bEnabled = uiIssues > 0;
    health.m_bWarning = uiIssues > 0;

    list.PushBack(ActionItem("Leave Brush Tool", plBrushActions::GetShortcutText(Cmd::ModeObject), true, false, [](plModelingPanel& ref_panel)
      { ref_panel.LeaveTool(); }));

    const char* szModes[] = {"Object", "Vertex", "Edge", "Face"};
    ref_menu.m_sTitle = szModes[plMath::Clamp(iMode, 0, 3)];
  }

  //////////////////////////////////////////////////////////////////////////
  // geometry

  plVec2 RingPoint(const plVec2& vCenter, float fRadius, float fAngle)
  {
    return plVec2(vCenter.x + plMath::Cos(plAngle::MakeFromRadian(fAngle)) * fRadius, vCenter.y + plMath::Sin(plAngle::MakeFromRadian(fAngle)) * fRadius);
  }

  float SlotAngle(plUInt32 uiSlot)
  {
    return -plMath::Pi<float>() * 0.5f + uiSlot * (2.0f * plMath::Pi<float>() / s_uiRingSlots);
  }

  /// The ring slot toward a point, 0 at the top growing clockwise, or -1 inside the centre.
  plInt32 SlotAt(const plVec2& vCenter, const plVec2& vPos)
  {
    const plVec2 vDelta = vPos - vCenter;
    if (vDelta.GetLength() < s_fInner)
      return -1;

    const float fStep = 2.0f * plMath::Pi<float>() / s_uiRingSlots;
    const float fAngle = plMath::ATan2(vDelta.y, vDelta.x).GetRadian() + plMath::Pi<float>() * 0.5f;
    const plInt32 iSlot = static_cast<plInt32>(plMath::Round(fAngle / fStep));
    return ((iSlot % static_cast<plInt32>(s_uiRingSlots)) + static_cast<plInt32>(s_uiRingSlots)) % static_cast<plInt32>(s_uiRingSlots);
  }

  float MeasureKey(plStringView sKey)
  {
    return sKey.IsEmpty() ? 0.0f : plMath::Ceil(plEditorUi::MeasureCodeText(sKey, s_uiKeySize)) + 8.0f;
  }

  /// A ring item's label plate: the check dot, the name, and its key or the sub-menu arrow.
  plRectFloat GetPlateRect(const plVec2& vCenter, plUInt32 uiSlot, const MenuItem& item)
  {
    const float fLabel = plMath::Ceil(plEditorUi::MeasureText(item.m_sLabel, s_uiLabelSize));
    const float fTail = item.IsSub() ? 12.0f : (item.m_sKey.IsEmpty() ? 0.0f : 6.0f + MeasureKey(item.m_sKey));
    const float fWidth = (item.m_bChecked ? 22.0f : 12.0f) + fLabel + fTail;
    const plVec2 vAt = vCenter + plVec2(plMath::Cos(plAngle::MakeFromRadian(SlotAngle(uiSlot))) * s_fLabelRadius, plMath::Sin(plAngle::MakeFromRadian(SlotAngle(uiSlot))) * s_fLabelRadius * s_fLabelSquash);
    return plRectFloat(plMath::Round(vAt.x - fWidth * 0.5f), plMath::Round(vAt.y - s_fPlateHeight * 0.5f), fWidth, s_fPlateHeight);
  }

  float GetListHeight(const Menu& menu)
  {
    float fHeight = 2.0f * s_fListPadding;
    for (const MenuItem& item : menu.m_List)
      fHeight += item.m_bSeparator ? s_fSeparatorHeight : s_fRowHeight;
    return fHeight;
  }

  void DrawSubArrow(plUiDrawListWriter& ref_writer, float x, float y, const plColorGammaUB& color)
  {
    const plVec2 arrow[] = {plVec2(x, y - 4.0f), plVec2(x + 5.0f, y), plVec2(x, y + 4.0f)};
    ref_writer.Triangles(plUiPoints(arrow), color);
  }

  //////////////////////////////////////////////////////////////////////////
  // the menu in a popup window of the engine shell

  /// The marking menu in a popup window of the engine shell, at the cursor over a view (see plModelingEngineUi). A
  /// sub-menu replaces it at the cursor; the window is shaped to the ring, its plates and its list, so the view shows
  /// between them.
  ///
  /// The pointer is followed wherever it is. Resting on a sub-menu item, or moving past its label, opens it. Releasing the
  /// menu key picks the item under the pointer; without one the menu stays open for clicks. A press picks the item under
  /// it, one in the centre goes back a level and one elsewhere closes the menu. Esc goes back a level, the menu key again
  /// closes it. The keys come through the popup key handler of the windows (and the view slots).
  class plShellMarkingMenu
  {
  public:
    static bool Show(plDocument* pDocument, plBrushSubMode::Enum currentMode);
    static void Close();
    static plShellMarkingMenu* GetOpen() { return s_pOpen; }

    ~plShellMarkingMenu()
    {
      m_Timers.StopAll();
      if (m_pHost != nullptr && m_UpdateSubscription != 0)
        m_pHost->m_BeforeUpdate.RemoveEventHandler(m_UpdateSubscription);
    }

  private:
    struct Level
    {
      Menu m_Menu;
      plVec2I32 m_vAnchor; ///< where on the screen the ring's centre was asked to be
    };

    const Menu& GetMenu() const { return m_Levels.PeekBack().m_Menu; }
    const MenuItem* GetHovered() const;

    void Layout(const plVec2I32& vAnchor);
    void Publish();
    void ApplyShape();
    plVec2 GetPointer() const;
    void FollowPointer();
    void EnterSub(const MenuItem& item);
    void Back();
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
    plModelingPanel* m_pPanel = nullptr;
    plHybridArray<Level, 4> m_Levels;
    plKeyChord m_MenuKey;
    bool m_bKeyHeld = false;

    // the layout of the current level, in logical units of the window
    plVec2 m_vSize = plVec2::MakeZero();
    plVec2 m_vCenter = plVec2::MakeZero();
    plRectFloat m_ListRect = plRectFloat(0, 0, 0, 0);

    plInt32 m_iRing = -1;
    plInt32 m_iList = -1;
    plEditorUiTimerGroup m_Timers; ///< the rest on a sub-menu item that opens it
    plUInt32 m_uiDwellTimer = 0;
  };

  plShellMarkingMenu* plShellMarkingMenu::s_pOpen = nullptr;
  bool plShellMarkingMenu::s_bListening = false;

  bool plShellMarkingMenu::Show(plDocument* pDocument, plBrushSubMode::Enum currentMode)
  {
    plModelingPanel* pPanel = plModelingPanelManager::GetPanel(pDocument);
    plEditorUiWindowHost* pOwner = plEditorUiWindowHost::FindHost(plEditorUiWindowHost::GetDialogOwner());
    if (pPanel == nullptr || pOwner == nullptr)
      return false;

    Close();
    plEditorUiPopupMenu::CloseAll();

    plEditorPlatformWindowDesc desc;
    desc.m_sTitle = "Marking Menu";
    desc.m_Kind = plEditorPlatformWindowKind::Popup;
    desc.m_pOwner = &pOwner->GetWindow();
    desc.m_Size = plSizeU32(400, 300);

    plShellMarkingMenu* pMenu = PL_DEFAULT_NEW(plShellMarkingMenu);
    pMenu->m_pHost = PL_DEFAULT_NEW(plEditorUiWindowHost, desc, "Modeling.MarkingMenu");
    if (!pMenu->m_pHost->IsReady())
    {
      PL_DEFAULT_DELETE(pMenu);
      return false;
    }

    pMenu->m_pOwner = pOwner;
    pMenu->m_pDocument = pDocument;
    pMenu->m_pPanel = pPanel;
    pMenu->m_bKeyHeld = true;
    plKeyChord::Parse(plBrushActions::GetShortcutText(plModelingCommand::MarkingMenu), pMenu->m_MenuKey).IgnoreResult();

    Level& root = pMenu->m_Levels.ExpandAndGetRef();
    FillRoot(root.m_Menu, *pPanel, currentMode);

    pMenu->m_pHost->SetUiScale(pOwner->GetUiScale());

    plUiPanel* pRoot = plEditorUi::Panel();
    pRoot->m_Color = plEditorUi::Background();
    plEditorUi::DrawList(pRoot, "MarkingMenu", "MarkingMenu.Drawing");
    pMenu->m_pHost->SetDocument(plEditorUi::Finish(pRoot));

    pMenu->Layout(plEditorPlatform::GetCursorScreenPosition());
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
    pMenu->m_Timers.StopAll();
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

  const MenuItem* plShellMarkingMenu::GetHovered() const
  {
    const Menu& menu = GetMenu();
    if (m_iRing >= 0)
      return &menu.m_Ring[m_iRing];
    if (m_iList >= 0)
      return &menu.m_List[m_iList];
    return nullptr;
  }

  void plShellMarkingMenu::Layout(const plVec2I32& vAnchor)
  {
    m_Levels.PeekBack().m_vAnchor = vAnchor;
    m_iRing = -1;
    m_iList = -1;
    m_Timers.StopAll();

    const Menu& menu = GetMenu();
    const float fScale = (m_pOwner->LogicalToPixels(plVec2(1, 0)) - m_pOwner->LogicalToPixels(plVec2::MakeZero())).x;
    const plRectI32 work = plEditorPlatform::GetWorkArea(vAnchor);

    // around a centre at the origin: the ring, its plates and the list, below the ring unless that leaves the screen
    const float fListHeight = menu.m_List.IsEmpty() ? 0.0f : GetListHeight(menu);
    const bool bListAbove = fListHeight > 0.0f && vAnchor.y + (s_fListGap + fListHeight + 4.0f) * fScale > work.Bottom();

    plRectFloat bounds(-s_fOuter - 2.0f, -s_fOuter - 2.0f, 2.0f * s_fOuter + 4.0f, 2.0f * s_fOuter + 4.0f);
    for (plUInt32 k = 0; k < s_uiRingSlots; ++k)
    {
      if (menu.m_Ring[k].IsUsed())
      {
        const plRectFloat plate = GetPlateRect(plVec2::MakeZero(), k, menu.m_Ring[k]);
        bounds.ExpandToInclude(plRectFloat(plate.x - 2.0f, plate.y, plate.width + 4.0f, plate.height + 4.0f));
      }
    }

    plRectFloat list(0, 0, 0, 0);
    if (fListHeight > 0.0f)
    {
      list = plRectFloat(-s_fListWidth * 0.5f, bListAbove ? -s_fListGap - fListHeight : s_fListGap, s_fListWidth, fListHeight);
      bounds.ExpandToInclude(list);
    }

    m_vCenter = plVec2(plMath::Ceil(-bounds.x) + 2.0f, plMath::Ceil(-bounds.y) + 2.0f);
    m_vSize = plVec2(plMath::Ceil(bounds.width) + 4.0f, plMath::Ceil(bounds.height) + 4.0f);
    m_ListRect = list;
    m_ListRect.x += m_vCenter.x;
    m_ListRect.y += m_vCenter.y;

    // the ring's centre on the anchor, moved onto the screen when that cuts it off
    const plInt32 iWidth = static_cast<plInt32>(plMath::Ceil(m_vSize.x * fScale));
    const plInt32 iHeight = static_cast<plInt32>(plMath::Ceil(m_vSize.y * fScale));
    plInt32 x = vAnchor.x - static_cast<plInt32>(m_vCenter.x * fScale);
    plInt32 y = vAnchor.y - static_cast<plInt32>(m_vCenter.y * fScale);
    if (work.width > 0 && work.height > 0)
    {
      x = plMath::Clamp(x, work.Left(), plMath::Max(work.Left(), work.Right() - iWidth));
      y = plMath::Clamp(y, work.Top(), plMath::Max(work.Top(), work.Bottom() - iHeight));
    }

    m_pHost->GetWindow().SetClientScreenRect(plRectI32(x, y, iWidth, iHeight));
    ApplyShape();
    Publish();
  }

  void plShellMarkingMenu::Publish()
  {
    using namespace plEditorUi;

    const Menu& menu = GetMenu();
    plUiDrawListWriter writer;

    // the wedges of the used slots
    const float fStep = 2.0f * plMath::Pi<float>() / s_uiRingSlots;
    for (plUInt32 k = 0; k < s_uiRingSlots; ++k)
    {
      const MenuItem& item = menu.m_Ring[k];
      if (!item.IsUsed())
        continue;

      const bool bHovered = static_cast<plInt32>(k) == m_iRing;
      const float a0 = SlotAngle(k) - 0.5f * fStep + s_fGap;
      const float a1 = a0 + fStep - 2.0f * s_fGap;

      plHybridArray<plVec2, 6 * s_uiArcSteps> fill;
      plHybridArray<plVec2, 2 * s_uiArcSteps + 3> outline;
      for (plUInt32 s = 0; s < s_uiArcSteps; ++s)
      {
        const float t0 = a0 + (a1 - a0) * s / s_uiArcSteps;
        const float t1 = a0 + (a1 - a0) * (s + 1) / s_uiArcSteps;
        const plVec2 i0 = RingPoint(m_vCenter, s_fInner, t0), i1 = RingPoint(m_vCenter, s_fInner, t1);
        const plVec2 o0 = RingPoint(m_vCenter, s_fOuter, t0), o1 = RingPoint(m_vCenter, s_fOuter, t1);
        fill.PushBack(i0);
        fill.PushBack(o0);
        fill.PushBack(o1);
        fill.PushBack(i0);
        fill.PushBack(o1);
        fill.PushBack(i1);
      }
      for (plUInt32 s = 0; s <= s_uiArcSteps; ++s)
        outline.PushBack(RingPoint(m_vCenter, s_fOuter, a0 + (a1 - a0) * s / s_uiArcSteps));
      for (plUInt32 s = 0; s <= s_uiArcSteps; ++s)
        outline.PushBack(RingPoint(m_vCenter, s_fInner, a1 - (a1 - a0) * s / s_uiArcSteps));
      outline.PushBack(outline[0]);

      writer.Triangles(plUiPoints(fill), bHovered && item.m_bEnabled ? Selection() : Plate());
      writer.Polyline(plUiPoints(outline), bHovered || item.m_bChecked ? Accent() : Border());
    }

    // the centre: the menu's title at the top level, the way back below it
    writer.Circle(m_vCenter, s_fInner - 4.0f, Background(), Border(), 1.0f);
    writer.Text(plRectFloat(m_vCenter.x - s_fInner, m_vCenter.y - 8.0f, 2.0f * s_fInner, 16.0f), m_Levels.GetCount() > 1 ? plStringView("Back") : plStringView(menu.m_sTitle), Muted(), s_uiKeySize, plUiTextHAlign::Center);

    // the label plates outside the wedges
    for (plUInt32 k = 0; k < s_uiRingSlots; ++k)
    {
      const MenuItem& item = menu.m_Ring[k];
      if (!item.IsUsed())
        continue;

      const bool bHovered = static_cast<plInt32>(k) == m_iRing;
      const plRectFloat plate = GetPlateRect(m_vCenter, k, item);
      const plColorGammaUB text = !item.m_bEnabled ? Dim() : item.m_bWarning ? Warning() : Foreground();

      writer.Rect(plRectFloat(plate.x - 2.0f, plate.y, plate.width + 4.0f, plate.height + 4.0f), plColorGammaUB(0, 0, 0, 90), 6.0f);
      writer.Rect(plate, bHovered || item.m_bChecked ? Accent() : Border(), 4.0f);
      writer.Rect(plRectFloat(plate.x + 1.0f, plate.y + 1.0f, plate.width - 2.0f, plate.height - 2.0f), bHovered && item.m_bEnabled ? Selection() : Plate(), 3.0f);

      float x = plate.x + 6.0f;
      if (item.m_bChecked)
      {
        writer.Circle(plVec2(x + 4.0f, plate.y + plate.height * 0.5f), 3.0f, Accent());
        x += 10.0f;
      }

      const float fLabel = plMath::Ceil(MeasureText(item.m_sLabel, s_uiLabelSize));
      writer.Text(plRectFloat(x, plate.y, fLabel + 1.0f, plate.height), item.m_sLabel, text, s_uiLabelSize);
      x += fLabel + 6.0f;

      if (item.IsSub())
      {
        DrawSubArrow(writer, x - 1.0f, plate.y + plate.height * 0.5f, Muted());
      }
      else if (!item.m_sKey.IsEmpty())
      {
        const plRectFloat key(x, plate.y + 4.0f, MeasureKey(item.m_sKey), plate.height - 8.0f);
        writer.RectOutline(key, Border(), 1.0f, 3.0f);
        writer.Text(key, item.m_sKey, Dim(), s_uiKeySize, plUiTextHAlign::Center, plUiTextVAlign::Center, true);
      }
    }

    // the list
    if (!menu.m_List.IsEmpty())
    {
      writer.Rect(plRectFloat(m_ListRect.x - 2.0f, m_ListRect.y, m_ListRect.width + 4.0f, m_ListRect.height + 4.0f), plColorGammaUB(0, 0, 0, 90), 7.0f);
      writer.Rect(m_ListRect, Border(), 5.0f);
      writer.Rect(plRectFloat(m_ListRect.x + 1.0f, m_ListRect.y + 1.0f, m_ListRect.width - 2.0f, m_ListRect.height - 2.0f), Plate(), 4.0f);

      float y = m_ListRect.y + s_fListPadding;
      for (plUInt32 i = 0; i < menu.m_List.GetCount(); ++i)
      {
        const MenuItem& item = menu.m_List[i];
        if (item.m_bSeparator)
        {
          writer.Rect(plRectFloat(m_ListRect.x + 8.0f, y + plMath::Floor(s_fSeparatorHeight * 0.5f), m_ListRect.width - 16.0f, 1.0f), Line());
          y += s_fSeparatorHeight;
          continue;
        }

        const plRectFloat row(m_ListRect.x + s_fListPadding, y, m_ListRect.width - 2.0f * s_fListPadding, s_fRowHeight);
        if (static_cast<plInt32>(i) == m_iList && item.m_bEnabled)
          writer.Rect(row, Selection(), 3.0f);

        if (item.m_bChecked)
          writer.Circle(plVec2(row.x + 10.0f, row.y + row.height * 0.5f), 3.0f, Accent());

        float fRight = row.Right() - 8.0f;
        if (item.IsSub())
        {
          DrawSubArrow(writer, fRight - 5.0f, row.y + row.height * 0.5f, Muted());
          fRight -= 11.0f;
        }
        else if (!item.m_sKey.IsEmpty())
        {
          const float fKey = MeasureKey(item.m_sKey);
          const plRectFloat key(fRight - fKey, row.y + 4.0f, fKey, row.height - 8.0f);
          writer.RectOutline(key, Border(), 1.0f, 3.0f);
          writer.Text(key, item.m_sKey, Dim(), s_uiKeySize, plUiTextHAlign::Center, plUiTextVAlign::Center, true);
          fRight -= fKey + 6.0f;
        }

        const plColorGammaUB text = !item.m_bEnabled ? Dim() : item.m_bWarning ? Warning() : Foreground();
        writer.PushClip(plRectFloat(row.x + 20.0f, row.y, plMath::Max(0.0f, fRight - row.x - 20.0f), row.height));
        writer.Text(plRectFloat(row.x + 20.0f, row.y, plMath::Max(0.0f, fRight - row.x - 20.0f), row.height), item.m_sLabel, text, s_uiLabelSize);
        writer.PopClip();

        y += s_fRowHeight;
      }
    }

    plUiPublishDrawList(m_pHost->GetSurface().GetBlackboard(), plMakeHashedString("MarkingMenu.Drawing"), writer);
    m_pHost->RequestRedraw();
  }

  void plShellMarkingMenu::ApplyShape()
  {
    // the window keeps the used wedges, the centre, the label plates and the list, in runs per pixel row; the view shows
    // elsewhere
    const Menu& menu = GetMenu();
    const float fPixels = (m_pHost->LogicalToPixels(plVec2(1, 0)) - m_pHost->LogicalToPixels(plVec2::MakeZero())).x;
    const plRectI32 client = m_pHost->GetWindow().GetClientScreenRect();

    plHybridArray<plRectFloat, 10> rects;
    for (plUInt32 k = 0; k < s_uiRingSlots; ++k)
    {
      if (menu.m_Ring[k].IsUsed())
      {
        const plRectFloat plate = GetPlateRect(m_vCenter, k, menu.m_Ring[k]);
        rects.PushBack(plRectFloat(plate.x - 2.0f, plate.y, plate.width + 4.0f, plate.height + 4.0f));
      }
    }
    if (!menu.m_List.IsEmpty())
      rects.PushBack(plRectFloat(m_ListRect.x - 2.0f, m_ListRect.y, m_ListRect.width + 4.0f, m_ListRect.height + 4.0f));

    auto inside = [&](const plVec2& vPos)
    {
      const float fDistance = (vPos - m_vCenter).GetLength();
      if (fDistance <= s_fInner - 2.5f)
        return true;

      if (fDistance >= s_fInner - 1.5f && fDistance <= s_fOuter + 1.5f)
      {
        const plInt32 iSlot = SlotAt(m_vCenter, vPos);
        if (iSlot >= 0 && menu.m_Ring[iSlot].IsUsed())
          return true;
      }

      for (const plRectFloat& rect : rects)
      {
        if (rect.Contains(vPos))
          return true;
      }

      return false;
    };

    plDynamicArray<plRectI32> shape;
    for (plInt32 y = 0; y < client.height; ++y)
    {
      plInt32 iRunStart = -1;
      for (plInt32 x = 0; x <= client.width; ++x)
      {
        const bool bInside = x < client.width && inside(plVec2((x + 0.5f) / fPixels, (y + 0.5f) / fPixels));
        if (bInside && iRunStart < 0)
        {
          iRunStart = x;
        }
        else if (!bInside && iRunStart >= 0)
        {
          shape.PushBack(plRectI32(iRunStart, y, x - iRunStart, 1));
          iRunStart = -1;
        }
      }
    }

    m_pHost->GetWindow().SetShape(shape);
  }

  plVec2 plShellMarkingMenu::GetPointer() const
  {
    const plRectI32 client = m_pHost->GetWindow().GetClientScreenRect();
    const plVec2I32 vCursor = plEditorPlatform::GetCursorScreenPosition();
    return m_pHost->PixelsToLogical(plVec2(static_cast<float>(vCursor.x - client.x), static_cast<float>(vCursor.y - client.y)));
  }

  void plShellMarkingMenu::FollowPointer()
  {
    const Menu& menu = GetMenu();
    const plVec2 vPointer = GetPointer();

    plInt32 iRing = -1;
    plInt32 iList = -1;
    if (!menu.m_List.IsEmpty() && m_ListRect.Contains(vPointer))
    {
      float y = m_ListRect.y + s_fListPadding;
      for (plUInt32 i = 0; i < menu.m_List.GetCount(); ++i)
      {
        const float fHeight = menu.m_List[i].m_bSeparator ? s_fSeparatorHeight : s_fRowHeight;
        if (vPointer.y >= y && vPointer.y < y + fHeight && !menu.m_List[i].m_bSeparator)
          iList = static_cast<plInt32>(i);
        y += fHeight;
      }
    }
    else
    {
      iRing = SlotAt(m_vCenter, vPointer);
      if (iRing >= 0 && !menu.m_Ring[iRing].IsUsed())
        iRing = -1;
    }

    if (iRing != m_iRing || iList != m_iList)
    {
      m_iRing = iRing;
      m_iList = iList;
      Publish();

      // resting on a sub-menu item opens it
      m_Timers.Stop(m_uiDwellTimer);
      const MenuItem* pItem = GetHovered();
      if (pItem != nullptr && pItem->IsSub() && pItem->m_bEnabled)
      {
        m_uiDwellTimer = m_Timers.Start(plTime::MakeFromMilliseconds(s_iDwellMilliseconds), [this, iRing, iList]()
          {
            if (s_pOpen == this && m_iRing == iRing && m_iList == iList)
              EnterSub(*GetHovered());
          });
      }
    }

    // moving past a ring item's label opens its sub-menu straight away (the flick)
    if (m_iRing >= 0 && (vPointer - m_vCenter).GetLength() > s_fFlickRadius)
    {
      const MenuItem& item = menu.m_Ring[m_iRing];
      if (item.IsSub() && item.m_bEnabled)
        EnterSub(item);
    }
  }

  void plShellMarkingMenu::EnterSub(const MenuItem& item)
  {
    // the item belongs to the level that is replaced: fill the new one from a copy
    const std::function<void(Menu&)> openSub = item.m_OpenSub;

    Level& level = m_Levels.ExpandAndGetRef();
    openSub(level.m_Menu);
    Layout(plEditorPlatform::GetCursorScreenPosition());
  }

  void plShellMarkingMenu::Back()
  {
    if (m_Levels.GetCount() <= 1)
    {
      Close();
      return;
    }

    m_Levels.PopBack();
    Layout(m_Levels.PeekBack().m_vAnchor);
  }

  void plShellMarkingMenu::Pick()
  {
    // following the pointer can open a sub-menu (a flick): then that is the pick
    const plUInt32 uiLevels = m_Levels.GetCount();
    FollowPointer();
    if (s_pOpen != this || m_Levels.GetCount() != uiLevels)
      return;

    const MenuItem* pItem = GetHovered();
    if (pItem == nullptr)
    {
      // the centre goes back a level, a press beside the menu closes it
      const plVec2 vPointer = GetPointer();
      if ((vPointer - m_vCenter).GetLength() < s_fInner && !m_ListRect.Contains(vPointer))
        Back();
      else if (!m_ListRect.Contains(vPointer))
        Close();
      return;
    }

    if (!pItem->m_bEnabled)
      return;

    if (pItem->IsSub())
    {
      EnterSub(*pItem);
      return;
    }

    // run once the menu is gone: the command may change the selection and the views
    plDocument* pDocument = m_pDocument;
    std::function<void(plModelingPanel&)> run = pItem->m_Run;
    Close();

    if (run)
    {
      plEditorUiRuntime::RunAfterFrame([pDocument, run]()
        {
          if (plModelingPanel* pPanel = plModelingPanelManager::GetPanel(pDocument))
            run(*pPanel);
        });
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

    if (event.m_Type == plEditorPlatformEvent::Type::KeyDown && event.m_Key == plEditorPlatformKey::Escape)
    {
      pMenu->Back();
    }
    else if (event.m_Type == plEditorPlatformEvent::Type::KeyDown && pMenu->IsMenuKey(event))
    {
      Close();
    }
    else if (event.m_Type == plEditorPlatformEvent::Type::KeyUp && pMenu->IsMenuKey(event) && pMenu->m_bKeyHeld)
    {
      // hold, move to an item, let go: that picks it. Let go without one (a tap) and the menu stays for clicks.
      pMenu->m_bKeyHeld = false;
      pMenu->FollowPointer();
      if (s_pOpen == pMenu && pMenu->GetHovered() != nullptr)
        pMenu->Pick();
    }

    return true;
  }

  void plShellMarkingMenu::OnPointerPressed(plEditorUiWindowHost& ref_host)
  {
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


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_ModelingMarkingMenu);

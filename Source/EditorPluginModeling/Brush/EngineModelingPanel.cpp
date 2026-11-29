#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorPluginModeling/Brush/BrushActions.h>
#include <EditorPluginModeling/Brush/BrushEditTool.h>
#include <EditorPluginModeling/Brush/BrushToolContext.h>
#include <EditorPluginModeling/Brush/EngineModelingPanel.h>
#include <EditorPluginModeling/Brush/ModelingPanel.h>
#include <EditorPluginModeling/Brush/ModelingPanelContent.h>
#include <EditorUi/Menu.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Widgets.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <GameUiPlugin/Elements/UiElements.h>

namespace
{
  using Section = plModelingPanelContent::Section;

  // chip rows
  constexpr float s_fPillPadding = 3.0f; ///< 1 px border and 2 px padding
  constexpr float s_fChipHeight = 24.0f;
  constexpr float s_fPillHeight = s_fChipHeight + 2 * s_fPillPadding;
  constexpr float s_fChipGap = 2.0f;
  constexpr float s_fSeparatorWidth = 9.0f;
  constexpr float s_fKeyHeight = 16.0f;
  constexpr float s_fRowGap = 4.0f;
  constexpr float s_fInfoHeight = 20.0f;
  constexpr plUInt32 s_uiChipFontSize = plEditorUi::FontSize - 1;
  constexpr plUInt32 s_uiKeyFontSize = plEditorUi::MinFontSize;
  constexpr plUInt32 s_uiInfoFontSize = plEditorUi::FontSize - 2;

  // plates
  constexpr float s_fPlateWidth = 284.0f;      ///< wide enough for the texture form
  constexpr float s_fPlateTitleHeight = 22.0f; ///< the open section's title
  constexpr float s_fSide = 10.0f;             ///< left and right padding inside a plate
  constexpr float s_fGridButtonWidth = 32.0f;  ///< an icon button of a grid
  constexpr float s_fGridButtonHeight = 28.0f;
  constexpr float s_fGridGap = 4.0f;
  constexpr float s_fHintLine = 16.0f;         ///< line height of hints and labels
  constexpr float s_fScrollbarSpace = 6.0f;    ///< kept free for the scroll bar on the right
  constexpr float s_fLabelWidth = 70.0f;       ///< the label column of the Texture section
  constexpr float s_fNumberWidth = 96.0f;      ///< a number field, narrower when two do not fit
  constexpr float s_fDisabledOpacity = 0.45f;
  constexpr float s_fMinPlateHeight = 80.0f;
  constexpr plUInt32 s_uiLabelSize = plEditorUi::FontSize - 1;
  constexpr plUInt32 s_uiHintSize = plEditorUi::FontSize - 2;
  constexpr plUInt32 s_uiTagSize = plEditorUi::MinFontSize;

  constexpr const char* s_szDisabled = "Mo.Disabled"; ///< always true; disabled buttons bind it

  /// The Texture section's number fields.
  struct TextureField
  {
    const char* m_szLetter;
    const char* m_szUnit;
    const char* m_szTooltip;
    double m_fMin;
    double m_fMax;
    plUInt8 m_uiDecimals;
  };

  constexpr TextureField s_TextureFields[] = {
    {"U", "m", "World size of one texture repeat along U.", 0.01, 1000.0, 3},
    {"V", "m", "World size of one texture repeat along V.", 0.01, 1000.0, 3},
    {"U", "", "Shift along U, in texture repeats.", -1000.0, 1000.0, 3},
    {"V", "", "Shift along V, in texture repeats.", -1000.0, 1000.0, 3},
    {"", "\xC2\xB0", "", -360.0, 360.0, 1},
  };

  double& FieldValue(plModelingTextureSettings& ref_settings, plUInt32 uiField)
  {
    switch (uiField)
    {
      case 0:
        return ref_settings.m_fTileU;
      case 1:
        return ref_settings.m_fTileV;
      case 2:
        return ref_settings.m_fOffsetU;
      case 3:
        return ref_settings.m_fOffsetV;
      default:
        return ref_settings.m_fRotation;
    }
  }

  plString FormatField(plUInt32 uiField, double fValue)
  {
    plStringBuilder sText;
    sText.SetFormat("{}", plArgF(fValue, s_TextureFields[uiField].m_uiDecimals));
    return sText;
  }

  plString Name(plStringView sKind, plUInt32 uiIndex)
  {
    plStringBuilder sName;
    sName.SetFormat("Mo.{}.{}", sKind, uiIndex);
    return sName;
  }

  plString FieldBinding(plUInt32 uiField)
  {
    plStringBuilder sName;
    sName.SetFormat("Mo.texfield.{}.text", uiField);
    return sName;
  }

  /// The index after a prefix ("Mo.cmd.12" with "Mo.cmd."); false when the identifier has another prefix.
  bool ParseIndex(plStringView sIdentifier, plStringView sPrefix, plUInt32& out_uiIndex)
  {
    if (!sIdentifier.StartsWith(sPrefix))
      return false;

    const plStringView sRest(sIdentifier.GetStartPointer() + sPrefix.GetElementCount(), sIdentifier.GetEndPointer());
    return plConversionUtils::StringToUInt(sRest, out_uiIndex).Succeeded();
  }

  void Place(plUiElement* pElement, float x, float y, float fWidth, float fHeight)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(x, y, fWidth, fHeight);
  }

  /// An opaque mix of two theme colours, as the style pass tints plates.
  plColorGammaUB Mix(const plColorGammaUB& a, const plColorGammaUB& b, float t)
  {
    auto channel = [t](plUInt8 x, plUInt8 y)
    { return static_cast<plUInt8>(plMath::Clamp(x + (y - x) * t + 0.5f, 0.0f, 255.0f)); };

    return plColorGammaUB(channel(a.r, b.r), channel(a.g, b.g), channel(a.b, b.b), 255);
  }

  /// Hovered rows: between Plate and Raised.
  plColorGammaUB Hover()
  {
    return Mix(plEditorUi::Plate(), plEditorUi::Raised(), 0.5f);
  }

  /// The edge of an active button: the accent faded into the plate.
  plColorGammaUB ActiveEdge()
  {
    return Mix(plEditorUi::Plate(), plEditorUi::Accent(), 0.45f);
  }

  /// Greedy word wrap at fWidth; line breaks in the text start new lines.
  void WrapLines(plStringView sText, plUInt32 uiFontSize, float fWidth, plDynamicArray<plString>& out_lines)
  {
    out_lines.Clear();

    plHybridArray<plStringView, 4> paragraphs;
    sText.Split(true, paragraphs, "\n");

    for (plStringView sParagraph : paragraphs)
    {
      plHybridArray<plStringView, 32> words;
      sParagraph.Split(false, words, " ");

      plStringBuilder sLine;
      for (plStringView sWord : words)
      {
        plStringBuilder sCandidate = sLine;
        if (!sCandidate.IsEmpty())
          sCandidate.Append(" ");
        sCandidate.Append(sWord);

        if (!sLine.IsEmpty() && plEditorUi::MeasureText(sCandidate, uiFontSize) > fWidth)
        {
          out_lines.PushBack(sLine);
          sLine = sWord;
        }
        else
        {
          sLine = sCandidate;
        }
      }

      out_lines.PushBack(sLine);
    }
  }

  plUiText* AddText(plUiElement* pParent, plStringView sText, float x, float y, float fWidth, float fHeight, plUInt32 uiFontSize, const plColorGammaUB& color)
  {
    plUiText* pText = plEditorUi::Text(pParent, sText);
    Place(pText, x, y, fWidth, fHeight);
    pText->m_uiFontSize = uiFontSize;
    pText->m_Color = color;
    return pText;
  }

  /// A borderless button with no plate of its own: rows and check boxes.
  plUiButton* AddGhostButton(plUiElement* pParent, plStringView sName, float x, float y, float fWidth, float fHeight)
  {
    plUiButton* pButton = plEditorUi::Button(pParent, {}, sName);
    pButton->ClearChildren();
    Place(pButton, x, y, fWidth, fHeight);
    pButton->m_Color = plColorGammaUB(0, 0, 0, 0);
    pButton->m_HoverColor = plColorGammaUB(0, 0, 0, 0);
    pButton->m_PressedColor = plColorGammaUB(0, 0, 0, 0);
    pButton->m_hStyle = plEditorUi::GetGhostStyle();
    return pButton;
  }

  /// A text button (plate, hairline border); the active one sits on the selection fill with an accent edge.
  plUiButton* AddTextButton(plUiElement* pParent, plStringView sLabel, plStringView sName, float x, float y, float fWidth, float fHeight, bool bActive, bool bCentred)
  {
    plUiButton* pButton = plEditorUi::TextButton(pParent, sLabel, sName);
    Place(pButton, x, y, fWidth, fHeight);

    if (bActive)
    {
      pButton->m_Color = plEditorUi::Selection();
      pButton->m_HoverColor = plEditorUi::Selection();
      pButton->m_BorderColor = ActiveEdge();
    }

    if (!bCentred)
    {
      plUiText* pText = static_cast<plUiText*>(pButton->m_Children[0]);
      pText->m_HAlign = plUiTextHAlign::Left;
      pText->m_vOffsets.x = 10.0f;
    }

    return pButton;
  }

  float TextButtonWidth(plStringView sLabel)
  {
    return plMath::Ceil(plEditorUi::MeasureText(sLabel, s_uiLabelSize)) + 20.0f;
  }

  float KeyWidth(plStringView sKey)
  {
    return plMath::Ceil(plEditorUi::MeasureCodeText(sKey, s_uiKeyFontSize)) + 10.0f;
  }

  /// A compact key cap inside a chip: a plate with a 2 px bottom edge and the key in the code face.
  void BuildKeyCap(plUiElement* pParent, plStringView sKey, float x, float y)
  {
    using namespace plEditorUi;

    const float fWidth = KeyWidth(sKey);

    plUiPanel* pEdge = Panel(pParent);
    Place(pEdge, x, y, fWidth, s_fKeyHeight);
    pEdge->m_Color = Border();
    pEdge->m_vCornerRadius = plVec4(3);

    plUiPanel* pFace = Panel(pEdge);
    Place(pFace, 1.0f, 1.0f, fWidth - 2.0f, s_fKeyHeight - 3.0f);
    pFace->m_Color = plEditorUi::Surface();
    pFace->m_vCornerRadius = plVec4(2);

    plUiText* pText = Text(pEdge, sKey);
    Place(pText, 0.0f, 0.0f, fWidth, s_fKeyHeight - 1.0f);
    pText->m_hFont = GetCodeFont();
    pText->m_uiFontSize = s_uiKeyFontSize;
    pText->m_Color = Dim();
    pText->m_HAlign = plUiTextHAlign::Center;
  }
} // namespace

/// One chip of a row: its label, the key shown as a key cap and the tooltip.
struct plEngineModelingView::Chip
{
  plString m_sName;
  plString m_sLabel;
  plString m_sKey;
  plString m_sTooltip;
  bool m_bActive = false;
  bool m_bSeparatorBefore = false;
  plColorGammaUB m_LabelColor = plColorGammaUB(0, 0, 0, 0); ///< alpha 0: the usual text colour

  float GetWidth() const
  {
    const float fLabel = plMath::Ceil(plEditorUi::MeasureText(m_sLabel, s_uiChipFontSize));
    return 8.0f + fLabel + (m_sKey.IsEmpty() ? 0.0f : 6.0f + KeyWidth(m_sKey)) + 8.0f;
  }

  /// A borderless button; the active one sits on the selection fill with a 2 px accent bottom edge.
  void Build(plUiElement* pParent, float x, plBlackboard& ref_board) const
  {
    using namespace plEditorUi;

    const float fWidth = GetWidth();

    plUiButton* pButton = Button(pParent, {}, m_sName);
    pButton->ClearChildren();
    Place(pButton, x, s_fPillPadding, fWidth, s_fChipHeight);
    pButton->m_Color = m_bActive ? Selection() : plColorGammaUB(0, 0, 0, 0);
    pButton->m_HoverColor = m_bActive ? Selection() : Raised();
    pButton->m_PressedColor = pButton->m_HoverColor;
    pButton->m_vCornerRadius = plVec4(4);
    pButton->m_hStyle = GetGhostStyle();

    if (m_bActive)
    {
      plUiPanel* pEdge = Panel(pButton);
      Place(pEdge, 2.0f, s_fChipHeight - 2.0f, fWidth - 4.0f, 2.0f);
      pEdge->m_Color = Accent();
    }

    const float fLabel = plMath::Ceil(MeasureText(m_sLabel, s_uiChipFontSize));
    plUiText* pText = Text(pButton, m_sLabel);
    Place(pText, 8.0f, 0.0f, fLabel + 2.0f, s_fChipHeight);
    pText->m_uiFontSize = s_uiChipFontSize;
    pText->m_Color = m_LabelColor.a != 0 ? m_LabelColor : (m_bActive ? Foreground() : Muted());

    if (!m_sKey.IsEmpty())
      BuildKeyCap(pButton, m_sKey, 8.0f + fLabel + 6.0f, (s_fChipHeight - s_fKeyHeight) * 0.5f);

    SetToolTip(ref_board, m_sName, m_sTooltip);
  }
};

plEngineModelingView::plEngineModelingView(plModelingPanel* pPanel, plBrushToolContext* pContext)
  : plEditorUiContent("Modeling.Overlay")
  , m_pPanel(pPanel)
  , m_pContext(pContext)
{
  m_pPanel->AddView(this);
}

plEngineModelingView::~plEngineModelingView()
{
  if (m_pPanel != nullptr)
    m_pPanel->RemoveView(this);
}

void plEngineModelingView::DetachPanel()
{
  m_pPanel = nullptr;
  m_bRebuild = true;
}

void plEngineModelingView::SetCompact(bool bCompact)
{
  if (m_bCompact == bCompact)
    return;

  m_bCompact = bCompact;
  m_bRebuild = true;
}

void plEngineModelingView::SetAvailableSize(const plVec2& vSize)
{
  m_vAvailable = plVec2(plMath::Max(vSize.x, 240.0f), plMath::Max(vSize.y, 120.0f));
}

plInt32 plEngineModelingView::GetMode() const
{
  return static_cast<plInt32>(m_pContext->GetSubMode());
}

plModelingPanelContent::Section plEngineModelingView::GetOpenSection() const
{
  return m_pPanel != nullptr ? m_pPanel->GetOpenSection(GetMode()) : Section::Count;
}

// Document.

void plEngineModelingView::OnUiUpdate()
{
  if (!IsReady())
    return;

  // the info line follows the tool's live measurements; the rows wrap anew when the view is resized
  const bool bSizeChanged = (m_vAvailable - m_vBuiltAvailable).GetLength() > 0.5f;
  if (m_bRebuild || bSizeChanged || m_pContext->GetInfoText() != m_sBuiltInfo)
    BuildDocument();

  CommitFocusedFieldOnFocusChange();

  // a texture field being edited takes the keys from the view; leaving it or Enter gives them back
  if (m_iFocusedField < 0)
    m_bReleasingKeys = false;

  const bool bWantsKeys = m_iFocusedField >= 0 && !m_bReleasingKeys;
  if (bWantsKeys != m_bHoldsKeys)
  {
    m_bHoldsKeys = bWantsKeys;
    if (m_OnHoldKeys.IsValid())
      m_OnHoldKeys(bWantsKeys);
  }
}

void plEngineModelingView::BuildDocument()
{
  using namespace plEditorUi;

  m_bRebuild = false;
  m_vBuiltAvailable = m_vAvailable;
  m_sBuiltInfo = m_pContext->GetInfoText();
  m_fContentWidth = s_fPlateWidth - s_fScrollbarSpace;

  // a rebuild keeps the keyboard focus where it was (a number field being edited)
  const plString sFocused = GetSurface()->GetCanvas().GetFocusedElementName();

  GetSurface()->GetBlackboard().SetEntryValue(s_szDisabled, true);

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = plColorGammaUB(0, 0, 0, 0);

  plHybridArray<plRectFloat, 8> cover;
  float fWidth = 0.0f;
  float y = 0.0f;

  if (m_pPanel != nullptr && m_pPanel->GetSceneDocument() != nullptr)
  {
    plHybridArray<Chip, 16> modeChips;
    GatherModeChips(modeChips);
    y = BuildChipRows(pRoot, modeChips, y, cover, fWidth);

    if (!m_bCompact && m_pPanel->GetSectionsShown())
    {
      plHybridArray<Chip, 16> sectionChips;
      GatherSectionChips(sectionChips);
      y = BuildChipRows(pRoot, sectionChips, y + s_fRowGap, cover, fWidth);
    }

    if (!m_sBuiltInfo.IsEmpty())
      y = BuildInfo(pRoot, y + s_fRowGap, cover, fWidth);

    if (!m_bCompact && m_pPanel->GetSectionsShown() && GetOpenSection() != Section::Count)
      y = BuildPlate(pRoot, y + s_fRowGap, cover, fWidth);
  }

  SetDocument(Finish(pRoot));

  if (!sFocused.IsEmpty())
    GetSurface()->GetCanvas().FocusElement(sFocused, GetSurface()->GetLogicalSize());

  if (m_OnLayout.IsValid())
    m_OnLayout(plVec2(fWidth, y), cover);
}

void plEngineModelingView::GatherModeChips(plDynamicArray<Chip>& out_chips) const
{
  const plModelingCommand::Enum modeCommands[] = {plModelingCommand::ModeObject, plModelingCommand::ModeVertex, plModelingCommand::ModeEdge, plModelingCommand::ModeFace};
  const char* szLabels[] = {"Object", "Vertex", "Edge", "Face"};
  const char* szHints[] = {"Draw and place brushes", "Edit vertices", "Edit edges", "Edit faces"};
  const plInt32 iMode = GetMode();

  // the chips show the keys as currently bound in the shortcut editor
  for (plUInt32 i = 0; i < 4; ++i)
  {
    Chip& chip = out_chips.ExpandAndGetRef();
    chip.m_sName = Name("mode", i);
    chip.m_sLabel = szLabels[i];
    chip.m_bActive = iMode == static_cast<plInt32>(i);

    const plString sKey = plBrushActions::GetShortcutText(modeCommands[i]);
    plStringBuilder sTooltip = szHints[i];
    if (!sKey.IsEmpty())
      sTooltip.AppendFormat(" ({})", sKey);
    chip.m_sTooltip = sTooltip;

    // Object's key (Esc) is on the Done chip
    if (i != 0)
      chip.m_sKey = sKey;
  }

  // Face mode only: what a click takes, the whole face as rendered or one polygon of the mesh
  if (iMode == plBrushSubMode::Face)
  {
    const plString sKey = plBrushActions::GetShortcutText(plModelingCommand::ToggleFaceGranularity);
    plStringBuilder sKeyHint;
    if (!sKey.IsEmpty())
      sKeyHint.SetFormat(" ({} switches)", sKey);

    Chip& csg = out_chips.ExpandAndGetRef();
    csg.m_sName = Name("faces", plBrushFaceGranularity::Surface);
    csg.m_sLabel = "CSG";
    csg.m_sTooltip = plStringBuilder("CSG faces: a click selects a whole face as rendered, all its cut pieces and cut faces included", sKeyHint);
    csg.m_bActive = m_pContext->GetFaceGranularity() == plBrushFaceGranularity::Surface;
    csg.m_bSeparatorBefore = true;

    Chip& mesh = out_chips.ExpandAndGetRef();
    mesh.m_sName = Name("faces", plBrushFaceGranularity::Polygon);
    mesh.m_sLabel = "Mesh";
    mesh.m_sTooltip = plStringBuilder("Mesh faces: a click selects one polygon of the brush's own mesh", sKeyHint);
    mesh.m_bActive = m_pContext->GetFaceGranularity() == plBrushFaceGranularity::Polygon;
  }

  // the step is the editor's translation snap, so it follows the toolbar's snap setting
  {
    plStringBuilder sTooltip;
    sTooltip.SetFormat("Snap to the grid in {} m steps: drawing, moves, extrude, pivot, clip", plArgF(plBrushToolSettings::GetGridStep(), 3));

    const plString sKey = plBrushActions::GetShortcutText(plModelingCommand::ToggleGridSnap);
    if (!sKey.IsEmpty())
      sTooltip.AppendFormat(" ({})", sKey);

    Chip& snap = out_chips.ExpandAndGetRef();
    snap.m_sName = "Mo.grid";
    snap.m_sLabel = "Snap";
    snap.m_sTooltip = sTooltip;
    snap.m_bActive = plBrushToolSettings::GetSnapToGrid();
    snap.m_bSeparatorBefore = true;
  }

  if (m_pPanel->IsPivotEditActive())
  {
    Chip& pivot = out_chips.ExpandAndGetRef();
    pivot.m_sName = Name("cmd", plModelingCommand::EditPivot);
    pivot.m_sLabel = "Pivot edit";
    pivot.m_sTooltip = "The pivot gizmo is up: click to end pivot editing (Esc)";
    pivot.m_bActive = true;
  }

  // a compact view gets the tools by becoming the active view (a press in it)
  if (!m_bCompact && !m_pPanel->GetSectionsShown())
  {
    Chip& sections = out_chips.ExpandAndGetRef();
    sections.m_sName = "Mo.sections";
    sections.m_sLabel = "Tools \xC2\xBB";
    sections.m_sTooltip = "Show the modeling tools for this mode";
    sections.m_bSeparatorBefore = true;
  }

  Chip& done = out_chips.ExpandAndGetRef();
  done.m_sName = "Mo.done";
  done.m_sLabel = "Done";
  done.m_sKey = plBrushActions::GetShortcutText(plModelingCommand::ModeObject);
  done.m_sTooltip = "Leave the Brush tool. Esc cancels a running operation first, then ends pivot editing, then goes back to Object mode, then leaves.";
  done.m_bSeparatorBefore = true;
}

void plEngineModelingView::GatherSectionChips(plDynamicArray<Chip>& out_chips) const
{
  const plInt32 iMode = GetMode();
  const Section open = GetOpenSection();

  for (Section section : plModelingPanelContent::GetModeSections(iMode))
  {
    Chip& chip = out_chips.ExpandAndGetRef();
    chip.m_sName = Name("sec", static_cast<plUInt32>(section));
    chip.m_sLabel = plModelingPanelContent::GetSectionTitle(section);
    chip.m_bActive = open == section;
    chip.m_sTooltip = chip.m_bActive ? plStringBuilder("Close the ", chip.m_sLabel, " tools") : plStringBuilder("Show the ", chip.m_sLabel, " tools");
  }

  // Health shows while there are issues, and while its plate is open
  const plUInt32 uiIssues = m_pPanel->GetHealthIssues().GetCount();
  if (uiIssues > 0 || open == Section::Health)
  {
    Chip& health = out_chips.ExpandAndGetRef();
    health.m_sName = Name("sec", static_cast<plUInt32>(Section::Health));
    health.m_bActive = open == Section::Health;
    health.m_bSeparatorBefore = true;
    health.m_sTooltip = "Problems in this scene's brushes, each with its fix";

    plStringBuilder sLabel = "Health";
    if (uiIssues > 0)
    {
      sLabel.AppendFormat(" ({})", uiIssues);
      health.m_LabelColor = plEditorUi::Warning();
    }
    health.m_sLabel = sLabel;
  }

  Chip& hide = out_chips.ExpandAndGetRef();
  hide.m_sName = "Mo.sections";
  hide.m_sLabel = "\xC2\xAB";
  hide.m_sTooltip = "Hide the tools, keep the mode row";
  hide.m_bSeparatorBefore = true;
}

float plEngineModelingView::BuildChipRows(plUiElement* pRoot, plArrayPtr<const Chip> chips, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth)
{
  using namespace plEditorUi;

  auto& board = GetSurface()->GetBlackboard();

  auto rowWidth = [&](plUInt32 uiFirst, plUInt32 uiEnd)
  {
    float fRowWidth = 2.0f * s_fPillPadding;
    for (plUInt32 i = uiFirst; i < uiEnd; ++i)
    {
      if (i > uiFirst)
        fRowWidth += chips[i].m_bSeparatorBefore ? s_fSeparatorWidth : s_fChipGap;
      fRowWidth += chips[i].GetWidth();
    }
    return fRowWidth;
  };

  // the view's width decides how many chips fit on a row; groups wrap whole where they can
  struct Row
  {
    plUInt32 m_uiFirst = 0;
    plUInt32 m_uiEnd = 0;
  };

  plHybridArray<Row, 4> rows;
  {
    Row row;
    for (plUInt32 i = 0; i < chips.GetCount(); ++i)
    {
      if (i > row.m_uiFirst && rowWidth(row.m_uiFirst, i + 1) > m_vAvailable.x)
      {
        // break before the group the chip belongs to, unless that group started the row
        plUInt32 uiBreak = i;
        while (uiBreak > row.m_uiFirst + 1 && !chips[uiBreak].m_bSeparatorBefore)
          --uiBreak;
        if (uiBreak == row.m_uiFirst + 1 && !chips[uiBreak].m_bSeparatorBefore)
          uiBreak = i;

        row.m_uiEnd = uiBreak;
        rows.PushBack(row);
        row.m_uiFirst = uiBreak;
      }
    }

    row.m_uiEnd = chips.GetCount();
    rows.PushBack(row);
  }

  for (plUInt32 r = 0; r < rows.GetCount(); ++r)
  {
    const Row& row = rows[r];
    const float fRowWidth = rowWidth(row.m_uiFirst, row.m_uiEnd);

    if (r > 0)
      y += s_fRowGap;

    // the pill: the chips in a row on a plate with a hairline border
    plUiPanel* pPill = Panel(pRoot);
    Place(pPill, 0.0f, y, fRowWidth, s_fPillHeight);
    pPill->m_Color = Background();
    pPill->m_fBorderWidth = 1.0f;
    pPill->m_BorderColor = Line();
    pPill->m_vCornerRadius = plVec4(6);
    inout_cover.PushBack(plRectFloat(0.0f, y, fRowWidth, s_fPillHeight));
    inout_fWidth = plMath::Max(inout_fWidth, fRowWidth);

    float x = s_fPillPadding;
    for (plUInt32 i = row.m_uiFirst; i < row.m_uiEnd; ++i)
    {
      if (i > row.m_uiFirst && chips[i].m_bSeparatorBefore)
      {
        plUiPanel* pSeparator = Panel(pPill);
        Place(pSeparator, x + 4.0f, s_fPillPadding + 5.0f, 1.0f, s_fChipHeight - 10.0f);
        pSeparator->m_Color = Line();
        x += s_fSeparatorWidth;
      }
      else if (i > row.m_uiFirst)
      {
        x += s_fChipGap;
      }

      chips[i].Build(pPill, x, board);
      x += chips[i].GetWidth();
    }

    y += s_fPillHeight;
  }

  return y;
}

float plEngineModelingView::BuildInfo(plUiElement* pRoot, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth)
{
  using namespace plEditorUi;

  // the info line: live measurements in the code face
  const float fInfoWidth = plMath::Min(plMath::Ceil(MeasureCodeText(m_sBuiltInfo, s_uiInfoFontSize)) + 16.0f, m_vAvailable.x);

  plUiPanel* pInfo = Panel(pRoot);
  Place(pInfo, 0.0f, y, fInfoWidth, s_fInfoHeight);
  pInfo->m_Color = Background();
  pInfo->m_vCornerRadius = plVec4(4);

  plUiText* pText = Text(pInfo, m_sBuiltInfo);
  Place(pText, 8.0f, 0.0f, fInfoWidth - 16.0f, s_fInfoHeight);
  pText->m_hFont = GetCodeFont();
  pText->m_uiFontSize = s_uiInfoFontSize;
  pText->m_Color = Foreground();

  inout_cover.PushBack(plRectFloat(0.0f, y, fInfoWidth, s_fInfoHeight));
  inout_fWidth = plMath::Max(inout_fWidth, fInfoWidth);
  return y + s_fInfoHeight;
}

float plEngineModelingView::BuildPlate(plUiElement* pRoot, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth)
{
  using namespace plEditorUi;

  const Section section = GetOpenSection();

  plUiPanel* pPlate = Panel(pRoot);
  pPlate->m_Color = Background();
  pPlate->m_fBorderWidth = 1.0f;
  pPlate->m_BorderColor = Line();
  pPlate->m_vCornerRadius = plVec4(6);

  // the section's title: the category tag and the uppercase name
  {
    plUiPanel* pTag = Panel(pPlate);
    Place(pTag, s_fSide, 7.0f, 3.0f, 10.0f);
    pTag->m_Color = ActiveEdge();
    pTag->m_vCornerRadius = plVec4(1);

    plStringBuilder sTitle = plModelingPanelContent::GetSectionTitle(section);
    sTitle.ToUpper();
    AddText(pPlate, sTitle, s_fSide + 9.0f, 0.0f, s_fPlateWidth - 2 * s_fSide, s_fPlateTitleHeight, s_uiTagSize, Muted());
  }

  // the content scrolls when the view is shorter than the plate
  plUiScrollView* pScroll = PL_DEFAULT_NEW(plUiScrollView);
  pPlate->m_Children.PushBack(pScroll);
  pScroll->m_sName = "Modeling.Plate";
  pScroll->m_Color = plColorGammaUB(0, 0, 0, 0);
  pScroll->m_fSpacing = 0.0f;
  pScroll->m_vPadding = plVec4(0);

  plUiPanel* pSection = Panel(pScroll);
  pSection->m_Color = plColorGammaUB(0, 0, 0, 0);

  const float fContent = BuildSection(pSection, section, 0.0f);

  // inside the scroll view the height is the section's preferred size
  pSection->m_vOffsets.w = fContent;

  const float fRoom = plMath::Max(m_vAvailable.y - y - s_fPlateTitleHeight, s_fMinPlateHeight);
  const float fScrollHeight = plMath::Min(fContent, fRoom);
  const float fPlateHeight = s_fPlateTitleHeight + fScrollHeight;

  Place(pPlate, 0.0f, y, s_fPlateWidth, fPlateHeight);
  Place(pScroll, 0.0f, s_fPlateTitleHeight, s_fPlateWidth, fScrollHeight);

  inout_cover.PushBack(plRectFloat(0.0f, y, s_fPlateWidth, fPlateHeight));
  inout_fWidth = plMath::Max(inout_fWidth, s_fPlateWidth);
  return y + fPlateHeight;
}

float plEngineModelingView::BuildSection(plUiElement* pSection, Section section, float y)
{
  switch (section)
  {
    case Section::Draw:
      y = BuildShapeGrid(pSection, y);
      y += BuildHint(pSection, plModelingPanelContent::GetDrawHint(), s_fSide, y, m_fContentWidth - 2 * s_fSide) + 8.0f;
      break;

    case Section::Select:
    case Section::Edit:
    case Section::Csg:
    case Section::Pivot:
    {
      const plUInt32 uiGroup = static_cast<plUInt32>(plModelingPanelContent::GetSectionGroup(section));
      y = BuildCommandGrid(pSection, uiGroup, y);

      if (section == Section::Select)
        y = BuildSelectToggles(pSection, y);

      // the Edit grid only lists the mode's operations, and their tooltips say how they work
      if (section != Section::Edit)
        y += BuildHint(pSection, plModelingPanelContent::GetCommandGroups()[uiGroup].m_szHint, s_fSide, y, m_fContentWidth - 2 * s_fSide);

      y += 8.0f;
      break;
    }

    case Section::Texture:
      y = m_pPanel->HasTextureSelection() ? BuildTexture(pSection, y) : BuildTextureEmpty(pSection, y);
      break;

    case Section::Output:
      y = BuildOutput(pSection, y);
      break;

    case Section::Health:
      y = BuildHealth(pSection, y);
      break;

    default:
      break;
  }

  return y;
}

plUiButton* plEngineModelingView::BuildGridButton(plUiElement* pParent, plStringView sName, plStringView sIcon, plStringView sTooltip, float x, float y, bool bEnabled, bool bChecked)
{
  using namespace plEditorUi;

  plUiButton* pButton = Button(pParent, {}, sName);
  pButton->ClearChildren();
  Place(pButton, x, y, s_fGridButtonWidth, s_fGridButtonHeight);
  pButton->m_Color = bChecked ? Selection() : Plate();
  pButton->m_HoverColor = bChecked ? Selection() : Raised();
  pButton->m_PressedColor = Selection();
  pButton->m_fBorderWidth = 1.0f;
  pButton->m_BorderColor = bChecked ? ActiveEdge() : Line();
  pButton->m_vCornerRadius = plVec4(4);

  plUiImage* pIcon = ButtonIcon(pButton, sIcon);
  pIcon->m_Color = bChecked ? Accent() : Muted();

  // a disabled button fades as a whole (to 45 % over the plate) and ignores the pointer
  if (!bEnabled)
  {
    pButton->m_sDisabledBinding = s_szDisabled;
    pButton->m_Color = Mix(Background(), pButton->m_Color, s_fDisabledOpacity);
    pButton->m_DisabledColor = pButton->m_Color;
    pButton->m_BorderColor = Mix(Background(), pButton->m_BorderColor, s_fDisabledOpacity);
    pIcon->m_Color = Mix(Background(), pIcon->m_Color, s_fDisabledOpacity);
  }
  else
  {
    pButton->m_DisabledColor = pButton->m_Color;
  }

  SetToolTip(GetSurface()->GetBlackboard(), sName, sTooltip);
  return pButton;
}

float plEngineModelingView::BuildShapeGrid(plUiElement* pSection, float y)
{
  const auto shapes = plModelingPanelContent::GetShapes();

  y += 2.0f;

  for (plUInt32 i = 0; i < shapes.GetCount(); ++i)
  {
    const float x = s_fSide + (i % plModelingPanelContent::IconColumns) * (s_fGridButtonWidth + s_fGridGap);
    const float fRow = y + (i / plModelingPanelContent::IconColumns) * (s_fGridButtonHeight + s_fGridGap);
    BuildGridButton(pSection, Name("shape", i), plModelingPanelContent::GetLineIconPath(shapes[i].m_szIcon), shapes[i].m_szLabel, x, fRow, true, m_pPanel->GetArmedShape() == shapes[i].m_iShape);
  }

  const plUInt32 uiRows = (shapes.GetCount() + plModelingPanelContent::IconColumns - 1) / plModelingPanelContent::IconColumns;
  return y + uiRows * s_fGridButtonHeight + (uiRows - 1) * s_fGridGap + 6.0f;
}

float plEngineModelingView::BuildCommandGrid(plUiElement* pSection, plUInt32 uiGroup, float y)
{
  const plModelingPanelContent::CommandGroup& group = plModelingPanelContent::GetCommandGroups()[uiGroup];
  const plInt32 iMode = GetMode();

  y += 2.0f;

  // only the commands that work in the current mode, so the plate stays small
  plUInt32 uiShown = 0;
  for (plUInt32 i = 0; i < group.m_Commands.GetCount(); ++i)
  {
    const plModelingCommand::Enum cmd = group.m_Commands[i];
    if (!plModelingPanelContent::AppliesToMode(cmd, iMode))
      continue;

    const float x = s_fSide + (uiShown % plModelingPanelContent::IconColumns) * (s_fGridButtonWidth + s_fGridGap);
    const float fRow = y + (uiShown / plModelingPanelContent::IconColumns) * (s_fGridButtonHeight + s_fGridGap);

    // Edit Pivot is a toggle: lit while the pivot gizmo is up
    const bool bChecked = cmd == plModelingCommand::EditPivot && m_pPanel->IsPivotEditActive();
    const char* szIcon = plModelingPanelContent::GetCommandIcon(cmd);

    BuildGridButton(pSection, Name("cmd", cmd), plModelingPanelContent::GetLineIconPath(szIcon), plModelingPanelContent::GetCommandTooltip(cmd), x, fRow, m_pPanel->IsCommandEnabled(cmd), bChecked);
    ++uiShown;
  }

  const plUInt32 uiRows = plMath::Max(1u, (uiShown + plModelingPanelContent::IconColumns - 1) / plModelingPanelContent::IconColumns);
  return y + uiRows * s_fGridButtonHeight + (uiRows - 1) * s_fGridGap + 6.0f;
}

float plEngineModelingView::BuildSelectToggles(plUiElement* pSection, float y)
{
  const float fWidth = m_fContentWidth - 2 * s_fSide;

  y += BuildCheckBox(pSection, "Mo.through", "Select through (box selection includes hidden sides)", m_pPanel->GetSelectThrough(), s_fSide, y, fWidth) + 4.0f;
  y += BuildCheckBox(pSection, "Mo.hidden", "Show hidden handles (boxes behind the brush stay visible)", m_pPanel->GetShowHiddenHandles(), s_fSide, y, fWidth) + 4.0f;

  return y + 2.0f;
}

float plEngineModelingView::BuildCheckBox(plUiElement* pParent, plStringView sName, plStringView sLabel, bool bChecked, float x, float y, float fWidth)
{
  using namespace plEditorUi;

  constexpr float fBox = 14.0f;
  constexpr float fTextX = fBox + 8.0f;

  plHybridArray<plString, 4> lines;
  WrapLines(sLabel, s_uiLabelSize, fWidth - fTextX, lines);
  const float fHeight = plMath::Max(18.0f, lines.GetCount() * s_fHintLine + 2.0f);

  plUiButton* pButton = AddGhostButton(pParent, sName, x, y, fWidth, fHeight);

  // the box: a field well, or the selection fill with an accent edge and tick while checked
  plUiPanel* pBox = Panel(pButton);
  Place(pBox, 0.0f, 2.0f, fBox, fBox);
  pBox->m_Color = bChecked ? Selection() : Field();
  pBox->m_fBorderWidth = 1.0f;
  pBox->m_BorderColor = bChecked ? Mix(Selection(), Accent(), 0.55f) : Border();
  pBox->m_vCornerRadius = plVec4(3);

  if (bChecked)
  {
    plUiImage* pTick = SvgImage(pBox, IconPath(Icon::Check));
    Fill(pTick, plVec4(1));
    pTick->m_Color = Accent();
  }

  for (plUInt32 i = 0; i < lines.GetCount(); ++i)
    AddText(pButton, lines[i], fTextX, 1.0f + i * s_fHintLine, fWidth - fTextX, s_fHintLine, s_uiLabelSize, Muted());

  return fHeight;
}

float plEngineModelingView::BuildHint(plUiElement* pParent, plStringView sText, float x, float y, float fWidth)
{
  plHybridArray<plString, 8> lines;
  WrapLines(sText, s_uiHintSize, fWidth, lines);

  for (plUInt32 i = 0; i < lines.GetCount(); ++i)
    AddText(pParent, lines[i], x, y + i * s_fHintLine, fWidth, s_fHintLine, s_uiHintSize, plEditorUi::Dim());

  return lines.GetCount() * s_fHintLine;
}

float plEngineModelingView::BuildTexture(plUiElement* pSection, float y)
{
  using namespace plEditorUi;

  auto& board = GetSurface()->GetBlackboard();
  const plModelingTextureSettings& settings = m_pPanel->GetTextureSettings();

  const float fFieldX = s_fSide + s_fLabelWidth + 6.0f;
  const float fFieldWidth = m_fContentWidth - fFieldX - s_fSide;
  const float fNumberWidth = plMath::Min(s_fNumberWidth, plMath::Floor((fFieldWidth - 4.0f) * 0.5f));
  constexpr float fRowGap = 6.0f;

  auto label = [&](plStringView sText)
  { AddText(pSection, sText, s_fSide, y, s_fLabelWidth, ControlHeight, s_uiLabelSize, Muted()); };

  auto numberField = [&](plUInt32 uiField, float x)
  {
    const TextureField& field = s_TextureFields[uiField];
    const plString sName = Name("texfield", uiField);

    // a field being edited keeps what the user typed
    if (m_iFocusedField != static_cast<plInt32>(uiField))
    {
      plModelingTextureSettings values = settings;
      board.SetEntryValue(FieldBinding(uiField), FormatField(uiField, FieldValue(values, uiField)));
    }

    NumberField(pSection, plRectFloat(x, y, fNumberWidth, ControlHeight), sName, FieldBinding(uiField), Name("texsubmit", uiField), field.m_szLetter, field.m_szUnit);
    SetToolTip(board, sName, field.m_szTooltip);
  };

  y += 4.0f;

  // Alignment: a field well with the choice right-aligned before a chevron
  {
    label("Alignment");

    plUiButton* pChoice = Button(pSection, {}, "Mo.tex.align");
    pChoice->ClearChildren();
    Place(pChoice, fFieldX, y, fFieldWidth, ControlHeight);
    pChoice->m_Color = Field();
    pChoice->m_HoverColor = Field();
    pChoice->m_PressedColor = Field();
    pChoice->m_fBorderWidth = 1.0f;
    pChoice->m_BorderColor = Line();
    pChoice->m_vCornerRadius = plVec4(4);

    plUiText* pValue = AddText(pChoice, settings.m_bWorldAligned ? "World (seamless)" : "Face", 8.0f, 0.0f, fFieldWidth - 8.0f - 27.0f, ControlHeight, s_uiLabelSize, Foreground());
    pValue->m_HAlign = plUiTextHAlign::Right;

    plUiImage* pChevron = SvgImage(pChoice, IconPath(Icon::Expand));
    Place(pChevron, fFieldWidth - 21.0f, (ControlHeight - 13.0f) * 0.5f, 13.0f, 13.0f);
    pChevron->m_Color = Dim();

    SetToolTip(board, "Mo.tex.align", "World: every face projects from the nearest axis, so neighbouring faces tile seamlessly. Face: the texture follows the face's own orientation.");
    y += ControlHeight + fRowGap;
  }

  label("Tile size");
  numberField(0, fFieldX);
  numberField(1, fFieldX + fNumberWidth + 4.0f);
  y += ControlHeight + fRowGap;

  label("Offset");
  numberField(2, fFieldX);
  numberField(3, fFieldX + fNumberWidth + 4.0f);
  y += ControlHeight + fRowGap;

  label("Rotation");
  numberField(4, fFieldX);
  y += ControlHeight + fRowGap;

  // Justify: borderless icon buttons
  {
    label("Justify");

    const auto modes = plModelingPanelContent::GetJustifyModes();
    for (plUInt32 i = 0; i < modes.GetCount(); ++i)
    {
      const plString sName = Name("justify", i);
      plUiButton* pButton = Button(pSection, {}, sName);
      pButton->ClearChildren();
      Place(pButton, fFieldX + i * (ControlHeight + 2.0f), y, ControlHeight, ControlHeight);
      pButton->m_Color = plColorGammaUB(0, 0, 0, 0);
      pButton->m_vCornerRadius = plVec4(4);

      plUiImage* pIcon = ButtonIcon(pButton, plModelingPanelContent::GetLineIconPath(modes[i].m_szIcon));
      pIcon->m_Color = Muted();
      SetToolTip(board, sName, modes[i].m_szTooltip);
    }

    y += ControlHeight + fRowGap;
  }

  // Copy: Pick and Apply, and Reset projection beside them while it fits
  {
    label("Copy");

    struct CopyButton
    {
      const char* m_szLabel;
      const char* m_szName;
      const char* m_szTooltip;
    };

    const CopyButton buttons[] = {
      {"Pick", "Mo.tex.pick", "Pick up the first selected face's material and texture settings, to apply them to other faces."},
      {"Apply", "Mo.tex.apply", "Give the selected faces the material and texture settings picked up with Pick."},
      {"Reset projection", "Mo.tex.reset", "Back to world alignment, 1 m tiles, no offset or rotation. The material stays."},
    };

    float x = fFieldX;
    for (const CopyButton& button : buttons)
    {
      const float fButton = TextButtonWidth(button.m_szLabel);
      if (x > fFieldX && x + fButton > fFieldX + fFieldWidth)
      {
        x = fFieldX;
        y += ControlHeight + fRowGap;
      }

      AddTextButton(pSection, button.m_szLabel, button.m_szName, x, y, fButton, ControlHeight, false, true);
      SetToolTip(board, button.m_szName, button.m_szTooltip);
      x += fButton + 4.0f;
    }

    y += ControlHeight + fRowGap;
  }

  y += BuildCheckBox(pSection, "Mo.tex.hard", "Hard edges (never smoothed)", settings.m_bHardEdges, fFieldX, y + 3.0f, fFieldWidth) + 3.0f;
  y += 8.0f;

  y += BuildHint(pSection, m_pPanel->GetTextureInfo(), s_fSide, y, m_fContentWidth - 2 * s_fSide);
  return y + 8.0f;
}

float plEngineModelingView::BuildTextureEmpty(plUiElement* pSection, float y)
{
  using namespace plEditorUi;

  // empty state: an icon and one line, centred
  y += 8.0f;

  plUiImage* pIcon = SvgImage(pSection, plModelingPanelContent::GetLineIconPath("ModeFace"));
  Place(pIcon, plMath::Round((m_fContentWidth - 22.0f) * 0.5f), y, 22.0f, 22.0f);
  pIcon->m_Color = Dim();
  y += 22.0f + 8.0f;

  plHybridArray<plString, 4> lines;
  WrapLines(m_pPanel->GetTextureInfo(), FontSize, m_fContentWidth - 40.0f, lines);

  for (const plString& sLine : lines)
  {
    plUiText* pText = AddText(pSection, sLine, 20.0f, y, m_fContentWidth - 40.0f, 18.0f, FontSize, Muted());
    pText->m_HAlign = plUiTextHAlign::Center;
    y += 18.0f;
  }

  return y + 12.0f;
}

float plEngineModelingView::BuildOutput(plUiElement* pSection, float y)
{
  using namespace plEditorUi;

  const auto outputs = plModelingPanelContent::GetOutputs();
  const float fGap = 4.0f;
  const float fWidth = m_fContentWidth - 2 * s_fSide;

  y += 2.0f;

  // one button per row: the labels are too long for two columns at the plate's width
  for (plUInt32 i = 0; i < outputs.GetCount(); ++i)
  {
    const plString sName = Name("out", i);
    AddTextButton(pSection, outputs[i].m_szLabel, sName, s_fSide, y + i * (ControlHeight + fGap), fWidth, ControlHeight, false, false);
    SetToolTip(GetSurface()->GetBlackboard(), sName, outputs[i].m_szTooltip);
  }

  y += outputs.GetCount() * ControlHeight + (outputs.GetCount() - 1) * fGap + 8.0f;

  y += BuildHint(pSection, plModelingPanelContent::GetOutputHint(), s_fSide, y, m_fContentWidth - 2 * s_fSide);
  return y + 8.0f;
}

float plEngineModelingView::BuildHealth(plUiElement* pSection, float y)
{
  using namespace plEditorUi;

  auto& board = GetSurface()->GetBlackboard();
  const plDynamicArray<plModelingHealthIssue>& issues = m_pPanel->GetHealthIssues();

  if (issues.IsEmpty())
  {
    y += 2.0f;
    y += BuildHint(pSection, "No problems found in this scene's brushes.", s_fSide, y, m_fContentWidth - 2 * s_fSide);
    return y + 8.0f;
  }

  constexpr float fRowX = 4.0f;
  const float fRowWidth = m_fContentWidth - 2 * fRowX;

  for (plUInt32 i = 0; i < issues.GetCount(); ++i)
  {
    const plModelingHealthIssue& issue = issues[i];

    const float fFix = issue.m_sFix.IsEmpty() ? 0.0f : TextButtonWidth(issue.m_sFix);
    const float fTextX = fRowX + 6.0f + 14.0f + 8.0f;
    const float fTextWidth = fRowX + fRowWidth - 6.0f - (fFix > 0.0f ? fFix + 8.0f : 0.0f) - fTextX;

    plHybridArray<plString, 4> lines;
    WrapLines(issue.m_sText, s_uiLabelSize, fTextWidth, lines);
    const float fHeight = plMath::Max(24.0f, lines.GetCount() * s_fHintLine + 8.0f);

    // a log row in the warning colour; a click selects the brush
    const plString sRow = Name("issue", i);
    plUiButton* pRow = AddGhostButton(pSection, sRow, fRowX, y, fRowWidth, fHeight);
    pRow->m_HoverColor = Hover();
    pRow->m_vCornerRadius = plVec4(3);
    SetToolTip(board, sRow, "Select this brush");

    plUiImage* pIcon = SvgImage(pRow, IconPath(Icon::Warning));
    Place(pIcon, 6.0f, 5.0f, 14.0f, 14.0f);
    pIcon->m_Color = Warning();

    for (plUInt32 l = 0; l < lines.GetCount(); ++l)
      AddText(pRow, lines[l], fTextX - fRowX, 4.0f + l * s_fHintLine, fTextWidth, s_fHintLine, s_uiLabelSize, Warning());

    if (fFix > 0.0f)
      AddTextButton(pSection, issue.m_sFix, Name("fix", i), fRowX + fRowWidth - 6.0f - fFix, y + (fHeight - 20.0f) * 0.5f, fFix, 20.0f, false, true);

    y += fHeight + 2.0f;
  }

  return y + 6.0f;
}

// Input.

void plEngineModelingView::OnUiEvent(const plMsgUiEvent& event)
{
  if (m_pPanel == nullptr)
    return;

  const plStringView sId = event.m_sIdentifier.GetView();
  plUInt32 uiIndex = 0;

  if (ParseIndex(sId, "Mo.mode.", uiIndex) && uiIndex < 4)
  {
    m_pPanel->PickMode(static_cast<plInt32>(uiIndex));
    m_bRebuild = true;
    return;
  }

  if (ParseIndex(sId, "Mo.sec.", uiIndex) && uiIndex < static_cast<plUInt32>(Section::Count))
  {
    m_pPanel->ToggleSection(GetMode(), static_cast<Section>(uiIndex));
    return;
  }

  if (sId == "Mo.sections")
  {
    m_pPanel->SetSectionsShown(!m_pPanel->GetSectionsShown());
    return;
  }

  if (sId == "Mo.done")
  {
    m_pPanel->LeaveTool();
    return;
  }

  if (ParseIndex(sId, "Mo.shape.", uiIndex) && uiIndex < plModelingPanelContent::GetShapes().GetCount())
  {
    m_pPanel->PickShape(plModelingPanelContent::GetShapes()[uiIndex].m_iShape);
    return;
  }

  if (ParseIndex(sId, "Mo.cmd.", uiIndex) && uiIndex < plModelingCommand::Count)
  {
    const plModelingCommand::Enum cmd = static_cast<plModelingCommand::Enum>(uiIndex);
    if (m_pPanel->IsCommandEnabled(cmd))
      m_pPanel->RunCommand(cmd);
    return;
  }

  if (ParseIndex(sId, "Mo.faces.", uiIndex) && uiIndex < 2)
  {
    m_pPanel->SetFaceGranularity(static_cast<plInt32>(uiIndex));
    return;
  }

  if (sId == "Mo.grid")
  {
    m_pPanel->SetSnapToGrid(!plBrushToolSettings::GetSnapToGrid());
    return;
  }

  if (sId == "Mo.through")
  {
    m_pPanel->SetSelectThrough(!m_pPanel->GetSelectThrough());
    return;
  }

  if (sId == "Mo.hidden")
  {
    m_pPanel->SetShowHiddenHandles(!m_pPanel->GetShowHiddenHandles());
    return;
  }

  if (sId == "Mo.tex.align")
  {
    OpenAlignmentMenu();
    return;
  }

  if (ParseIndex(sId, "Mo.texsubmit.", uiIndex) && uiIndex < PL_ARRAY_SIZE(s_TextureFields))
  {
    CommitTextureField(uiIndex);

    // Enter ends the edit: the keys go back to the view, which also takes the focus from the field
    m_bReleasingKeys = true;
    if (m_bHoldsKeys)
    {
      m_bHoldsKeys = false;
      if (m_OnHoldKeys.IsValid())
        m_OnHoldKeys(false);
    }
    return;
  }

  if (ParseIndex(sId, "Mo.justify.", uiIndex) && uiIndex < plModelingPanelContent::GetJustifyModes().GetCount())
  {
    m_pPanel->Justify(plModelingPanelContent::GetJustifyModes()[uiIndex].m_cMode);
    return;
  }

  if (sId == "Mo.tex.pick")
  {
    m_pPanel->SampleFace();
    return;
  }

  if (sId == "Mo.tex.apply")
  {
    m_pPanel->ApplySample();
    return;
  }

  if (sId == "Mo.tex.reset")
  {
    m_pPanel->ResetTexture();
    return;
  }

  if (sId == "Mo.tex.hard")
  {
    ToggleHardEdges();
    return;
  }

  if (ParseIndex(sId, "Mo.out.", uiIndex))
  {
    m_pPanel->RunOutput(uiIndex);
    return;
  }

  if (ParseIndex(sId, "Mo.issue.", uiIndex))
  {
    m_pPanel->SelectHealthIssue(uiIndex);
    return;
  }

  if (ParseIndex(sId, "Mo.fix.", uiIndex))
  {
    m_pPanel->FixHealthIssue(uiIndex);
    return;
  }
}

void plEngineModelingView::OpenAlignmentMenu()
{
  plEditorUiMenu menu;
  const bool bWorld = m_pPanel->GetTextureSettings().m_bWorldAligned;

  plEditorUiMenuItem& world = menu.AddAction("World (seamless)", 0);
  world.m_bCheckable = true;
  world.m_bChecked = bWorld;

  plEditorUiMenuItem& face = menu.AddAction("Face", 1);
  face.m_bCheckable = true;
  face.m_bChecked = !bWorld;

  // under the field
  plDynamicArray<plUiFocusable> focusables;
  GetSurface()->GetCanvas().CollectFocusables(GetSurface()->GetLogicalSize(), focusables);

  plVec2 vPosition = plVec2::MakeZero();
  for (const plUiFocusable& focusable : focusables)
  {
    if (focusable.m_pElement->m_sName == "Mo.tex.align")
      vPosition = plVec2(focusable.m_Rect.x, focusable.m_Rect.y + focusable.m_Rect.height);
  }

  plEditorUiMenuView::Show(*GetSurface(), vPosition, menu, [this](plUInt32 uiChoice)
    {
      if (m_pPanel == nullptr)
        return;

      plModelingTextureSettings settings = m_pPanel->GetTextureSettings();
      const bool bPickedWorld = uiChoice == 0;
      if (!m_pPanel->HasTextureSelection() || settings.m_bWorldAligned == bPickedWorld)
        return;

      settings.m_bWorldAligned = bPickedWorld;
      m_pPanel->ApplyTextureSettings(settings);
    });
}

void plEngineModelingView::ToggleHardEdges()
{
  if (!m_pPanel->HasTextureSelection())
    return;

  plModelingTextureSettings settings = m_pPanel->GetTextureSettings();
  settings.m_bHardEdges = !settings.m_bHardEdges;
  m_pPanel->ApplyTextureSettings(settings);
}

void plEngineModelingView::CommitTextureField(plUInt32 uiField)
{
  if (m_pPanel == nullptr || !m_pPanel->HasTextureSelection())
    return;

  auto& board = GetSurface()->GetBlackboard();
  const plString sBinding = FieldBinding(uiField);
  const plString sText = board.GetEntryValue(plTempHashedString(sBinding), plString()).ConvertTo<plString>();

  plModelingTextureSettings settings = m_pPanel->GetTextureSettings();
  double& fValue = FieldValue(settings, uiField);

  // unchanged text commits nothing, as an untouched spin box
  if (sText == FormatField(uiField, fValue))
    return;

  double fParsed = 0.0;
  if (plConversionUtils::StringToFloat(sText, fParsed).Failed())
  {
    board.SetEntryValue(sBinding, FormatField(uiField, fValue));
    return;
  }

  fValue = plMath::Clamp(fParsed, s_TextureFields[uiField].m_fMin, s_TextureFields[uiField].m_fMax);
  m_pPanel->ApplyTextureSettings(settings);

  // the field shows the value as stored
  plModelingTextureSettings stored = m_pPanel->GetTextureSettings();
  board.SetEntryValue(sBinding, FormatField(uiField, FieldValue(stored, uiField)));
}

void plEngineModelingView::CommitFocusedFieldOnFocusChange()
{
  plInt32 iFocused = -1;
  const plStringView sFocused = GetSurface()->GetCanvas().GetFocusedElementName();

  for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_TextureFields) && !sFocused.IsEmpty(); ++i)
  {
    if (sFocused == Name("texfield", i))
      iFocused = static_cast<plInt32>(i);
  }

  if (iFocused == m_iFocusedField)
    return;

  // a field commits when focus leaves it, as when Enter is pressed
  const plInt32 iLeft = m_iFocusedField;
  m_iFocusedField = iFocused;

  if (iLeft >= 0)
    CommitTextureField(static_cast<plUInt32>(iLeft));
}


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_EngineModelingPanel);

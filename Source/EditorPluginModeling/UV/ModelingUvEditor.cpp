#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorFramework/EngineShell/DocumentFrame.h>
#include <EditorFramework/EngineShell/EngineShell.h>
#include <EditorPluginModeling/Brush/BrushCommands.h>
#include <EditorPluginModeling/Brush/BrushEditTool.h>
#include <EditorPluginModeling/Brush/BrushToolContext.h>
#include <EditorPluginModeling/UV/ModelingUvEditor.h>
#include <EditorUi/Surface.h>
#include <EditorUi/Theme.h>
#include <EditorUi/Widgets.h>
#include <Foundation/Utilities/ConversionUtils.h>
#include <GameUiPlugin/Components/UiCanvasComponent.h>
#include <GameUiPlugin/Components/UiMessages.h>
#include <GameUiPlugin/Elements/UiElements.h>
#include <ToolsFoundation/CommandHistory/CommandHistory.h>
#include <ToolsFoundation/Object/DocumentObjectManager.h>
#include <ToolsFoundation/Selection/SelectionManager.h>

namespace
{
  constexpr const char* s_szPanelId = "ModelingUvEditor";

  constexpr float s_fRow = 30.0f;
  constexpr float s_fButtonHeight = 24.0f;
  constexpr float s_fTransformRow = 32.0f;
  constexpr float s_fPickPixels = 8.0f;
  constexpr float s_fWheelFactor = 1.2f;

  const plHashedString s_sCanvasEntry = plMakeHashedString("Uv.Canvas");
  const plHashedString s_sMoveU = plMakeHashedString("Uv.MoveUText");
  const plHashedString s_sMoveV = plMakeHashedString("Uv.MoveVText");
  const plHashedString s_sRotate = plMakeHashedString("Uv.RotateText");
  const plHashedString s_sScaleU = plMakeHashedString("Uv.ScaleUText");
  const plHashedString s_sScaleV = plMakeHashedString("Uv.ScaleVText");

  const plUInt32 s_Resolutions[] = {256, 512, 1024, 2048, 4096};

  struct ToolButton
  {
    const char* m_szName;
    const char* m_szLabel;
    const char* m_szTooltip;
  };

  const ToolButton s_GizmoButtons[] = {
    {"Uv.Gizmo.Select", "Select", "Select only, no gizmo (Q)"},
    {"Uv.Gizmo.Move", "Move", "Move gizmo (W); drag the centre or an axis"},
    {"Uv.Gizmo.Rotate", "Rotate", "Rotate gizmo (E); drag the ring"},
    {"Uv.Gizmo.Scale", "Scale", "Scale gizmo (R); drag the centre or an axis handle"},
  };

  const ToolButton s_ModeButtons[] = {
    {"Uv.Mode.Vertex", "Vertex", "Select UV vertices (1)"},
    {"Uv.Mode.Edge", "Edge", "Select UV edges (2)"},
    {"Uv.Mode.Face", "Face", "Select faces (3)"},
    {"Uv.Mode.Island", "Island", "Select whole islands (4)"},
  };

  const ToolButton s_ToolButtons[] = {
    {"Uv.Unwrap", "Unwrap", "Unwrap the selected faces (all without a selection) along their seams"},
    {"Uv.Pack", "Pack", "Pack the islands into the 0..1 tile with a margin of 4 texels"},
    {"Uv.Straighten", "Straighten", "Turn each selected island so its longest edge runs along U or V"},
    {"Uv.Fit", "Fit", "Scale the selection into the 0..1 tile, keeping its proportions"},
    {"Uv.Stitch", "Stitch", "Join each selected island to its neighbour across a seam"},
    {"Uv.Density", "Density", "Give the selected islands the same texel density"},
    {"Uv.RotateLeft", "Rot -90", "Turn the selection 90 degrees counter-clockwise"},
    {"Uv.RotateRight", "Rot +90", "Turn the selection 90 degrees clockwise"},
    {"Uv.FlipU", "Flip U", "Mirror the selection along U"},
    {"Uv.FlipV", "Flip V", "Mirror the selection along V"},
    {"Uv.Frame", "Frame", "Frame the selection, or everything without one (F)"},
  };

  plColorGammaUB WithAlpha(plColorGammaUB color, plUInt8 uiAlpha)
  {
    color.a = uiAlpha;
    return color;
  }

  void Place(plUiElement* pElement, const plRectFloat& rect)
  {
    pElement->m_vAnchorMin = pElement->m_vAnchorMax = plVec2::MakeZero();
    pElement->m_vOffsets = plVec4(rect.x, rect.y, rect.width, rect.height);
  }

  bool Inside(const plRectFloat& rect, const plVec2& p)
  {
    return p.x >= rect.x && p.y >= rect.y && p.x < rect.x + rect.width && p.y < rect.y + rect.height;
  }

  plString OnEntry(plStringView sName)
  {
    plStringBuilder s(sName, ".on");
    return s;
  }

  plBrushToolContext* GetBrushContext(plGameObjectDocument* pDocument)
  {
    if (pDocument == nullptr)
      return nullptr;

    plBrushEditTool* pTool = plDynamicCast<plBrushEditTool*>(pDocument->GetActiveEditTool());
    return pTool ? &pTool->GetToolContext() : nullptr;
  }

  float ReadNumber(const plBlackboard& board, const plHashedString& sEntry, float fDefault)
  {
    const plString text = board.GetEntryValue(sEntry, plString()).ConvertTo<plString>();
    double fValue = 0.0;
    if (text.IsEmpty() || plConversionUtils::StringToFloat(text, fValue).Failed() || !plMath::IsFinite(fValue))
      return fDefault;
    return static_cast<float>(fValue);
  }
} // namespace

// ---- panel ----------------------------------------------------------------

void plModelingUvEditor::Toggle(plGameObjectDocument* pDocument)
{
  plEditorUiEngineShell* pShell = plEditorUiEngineShell::GetSingleton();
  plEditorUiDocumentFrame* pFrame = pShell != nullptr ? pShell->FindFrame(pDocument) : nullptr;
  if (pFrame == nullptr)
  {
    plLog::Warning("The UV editor opens in the scene window of the engine shell.");
    return;
  }

  plEditorUiDockManager& panels = pFrame->GetPanels();
  if (panels.GetPanelSurface(s_szPanelId) != nullptr)
  {
    if (panels.IsPanelOpen(s_szPanelId))
    {
      pFrame->RemoveContent(s_szPanelId);
    }
    else
    {
      panels.OpenPanel(s_szPanelId);
      panels.SetCurrentPanel(s_szPanelId);
    }
    return;
  }

  if (pFrame->AddContent({s_szPanelId, "UV Editor"}, PL_DEFAULT_NEW(plModelingUvEditorView, pDocument)) == nullptr)
    return;

  // beside the views: UV space is square, so it gets the side rather than a band below
  panels.DockPanel(s_szPanelId, "View", plEditorUiDockSide::Right, 0.4f);
  panels.SetCurrentPanel(s_szPanelId);
}

bool plModelingUvEditor::IsOpen(const plGameObjectDocument* pDocument)
{
  plEditorUiEngineShell* pShell = plEditorUiEngineShell::GetSingleton();
  plEditorUiDocumentFrame* pFrame = pShell != nullptr ? pShell->FindFrame(pDocument) : nullptr;
  return pFrame != nullptr && pFrame->GetPanels().GetPanelSurface(s_szPanelId) != nullptr && pFrame->GetPanels().IsPanelOpen(s_szPanelId);
}

plModelingUvEditorView::plModelingUvEditorView(plGameObjectDocument* pDocument)
  : plEditorUiContent("ModelingUvEditor")
{
  if (IsReady())
  {
    m_PointerSubscription = GetSurface()->m_PointerEvents.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::OnPointer, this));
    m_KeySubscription = GetSurface()->m_KeyEvents.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::OnKey, this));

    auto& board = GetSurface()->GetBlackboard();
    board.SetEntryValue(s_sMoveU, plString("0"));
    board.SetEntryValue(s_sMoveV, plString("0"));
    board.SetEntryValue(s_sRotate, plString("0"));
    board.SetEntryValue(s_sScaleU, plString("1"));
    board.SetEntryValue(s_sScaleV, plString("1"));
  }

  m_ThemeSubscription = plEditorUi::GetThemeShownEvents().AddEventHandler([this](const plEditorUi::Palette&)
    {
      m_bRebuild = true;
      RequestRedraw();
    });

  plDocumentManager::s_Events.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::DocumentManagerEventHandler, this));
  plBrushToolContext::s_SelectionEvents.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::BrushSelectionEventHandler, this));

  AttachDocument(pDocument);
}

plModelingUvEditorView::~plModelingUvEditorView()
{
  EndPreview(false);

  AttachDocument(nullptr);

  plBrushToolContext::s_SelectionEvents.RemoveEventHandler(plMakeDelegate(&plModelingUvEditorView::BrushSelectionEventHandler, this));
  plDocumentManager::s_Events.RemoveEventHandler(plMakeDelegate(&plModelingUvEditorView::DocumentManagerEventHandler, this));
  plEditorUi::GetThemeShownEvents().RemoveEventHandler(m_ThemeSubscription);

  if (IsReady())
  {
    GetSurface()->m_PointerEvents.RemoveEventHandler(m_PointerSubscription);
    GetSurface()->m_KeyEvents.RemoveEventHandler(m_KeySubscription);
  }
}

// ---- document ----------------------------------------------------------------

void plModelingUvEditorView::AttachDocument(plGameObjectDocument* pDocument)
{
  if (m_pDocument == pDocument)
    return;

  if (m_pDocument != nullptr)
  {
    m_pDocument->GetObjectManager()->m_PropertyEvents.RemoveEventHandler(plMakeDelegate(&plModelingUvEditorView::PropertyEventHandler, this));
    m_pDocument->GetSelectionManager()->m_Events.RemoveEventHandler(plMakeDelegate(&plModelingUvEditorView::SelectionEventHandler, this));
  }

  m_pDocument = pDocument;

  if (m_pDocument != nullptr)
  {
    m_pDocument->GetObjectManager()->m_PropertyEvents.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::PropertyEventHandler, this));
    m_pDocument->GetSelectionManager()->m_Events.AddEventHandler(plMakeDelegate(&plModelingUvEditorView::SelectionEventHandler, this));
  }

  m_TargetGuid = plUuid();
  m_bReload = true;
}

void plModelingUvEditorView::DocumentManagerEventHandler(const plDocumentManager::Event& e)
{
  // a closing scene swaps its object manager before the window (and this panel) goes: let go while it is in place
  if (e.m_Type == plDocumentManager::Event::Type::DocumentClosing && e.m_pDocument == m_pDocument)
  {
    m_bPreview = false;
    AttachDocument(nullptr);
  }
}

void plModelingUvEditorView::PropertyEventHandler(const plDocumentObjectPropertyEvent& e)
{
  // our own writes, and anything during a drag, which owns the state
  if (m_bWriting || m_bPreview || e.m_pObject == nullptr || !m_TargetGuid.IsValid())
    return;

  const plDocumentObject* pTarget = GetTargetObject();
  if (pTarget == nullptr)
    return;

  // the owner matters as well: with world-space tiling its transform moves the UVs
  if (e.m_pObject == pTarget || e.m_pObject == pTarget->GetParent())
  {
    m_bReload = true;
    RequestRedraw();
  }
}

void plModelingUvEditorView::BrushSelectionEventHandler(const plBrushSelectionEvent& e)
{
  if (e.m_pDocument != m_pDocument || m_bSyncingSelection || m_bWriting || m_bPreview)
    return;

  // the event also comes when the target changes; the update finds that
  RequestRedraw();

  if (m_Model.GetSelectMode() == plUvSelectMode::Vertex || m_Model.GetSelectMode() == plUvSelectMode::Edge)
    return;

  PullSelectionFromBrushTool();
}

void plModelingUvEditorView::SelectionEventHandler(const plSelectionManagerEvent& e)
{
  PL_IGNORE_UNUSED(e);

  // the update picks the new target
  RequestRedraw();
}

const plDocumentObject* plModelingUvEditorView::FindTarget() const
{
  if (m_pDocument == nullptr)
    return nullptr;

  plDynamicArray<const plDocumentObject*> brushes;
  plBrushCommands::GatherSelectedBrushes(m_pDocument, brushes);

  // the Brush tool's brush while it is selected, or while nothing is and the tool edits its parts; else the selection
  if (plBrushToolContext* pContext = GetBrushContext(m_pDocument))
  {
    const plDocumentObject* pToolBrush = pContext->GetTargetBrush();
    if (pToolBrush != nullptr && (brushes.Contains(pToolBrush) || (brushes.IsEmpty() && pContext->GetSubMode() != plBrushSubMode::Object)))
      return pToolBrush;
  }

  return brushes.IsEmpty() ? nullptr : brushes[0];
}

const plDocumentObject* plModelingUvEditorView::GetTargetObject() const
{
  if (m_pDocument == nullptr || !m_TargetGuid.IsValid())
    return nullptr;

  return m_pDocument->GetObjectManager()->GetObject(m_TargetGuid);
}

void plModelingUvEditorView::Reload()
{
  m_bReload = false;
  m_bDrawDirty = true;
  m_bTextsDirty = true;

  const plDocumentObject* pTarget = GetTargetObject();
  if (pTarget == nullptr || plBrushUVCommands::Load(pTarget, m_State).Failed())
  {
    const bool bHadTarget = m_bHasTarget;
    m_bHasTarget = false;
    m_State = plBrushUVState();
    m_Model.SetMesh(m_State.m_Mesh, m_State.m_Layout, m_State.m_Seams);
    if (pTarget != nullptr && bHadTarget)
      SetStatus("The brush's mesh could not be read.");
    return;
  }

  const bool bNewTarget = !m_bHasTarget;
  m_bHasTarget = true;

  m_sTargetName = "Brush";
  if (const plDocumentObject* pOwner = pTarget->GetParent())
  {
    const plString sName = pOwner->GetTypeAccessor().GetValue("Name").ConvertTo<plString>();
    if (!sName.IsEmpty())
      m_sTargetName = sName;
  }

  m_Model.SetMesh(m_State.m_Mesh, m_State.m_Layout, m_State.m_Seams);

  if (bNewTarget)
    PullSelectionFromBrushTool();
}

void plModelingUvEditorView::PushSelectionToBrushTool()
{
  plBrushToolContext* pContext = GetBrushContext(m_pDocument);
  if (pContext == nullptr || pContext->GetTargetBrush() != GetTargetObject() || pContext->GetSubMode() != plBrushSubMode::Face)
    return;

  if (m_Model.GetSelectMode() == plUvSelectMode::Vertex || m_Model.GetSelectMode() == plUvSelectMode::Edge)
    return;

  plHashSet<plUInt32> ids;
  m_Model.GetSelectedFaceIds(ids);

  m_bSyncingSelection = true;
  pContext->SetSelection(plHashSet<plUInt32>(), plHashSet<plUInt64>(), ids);
  m_bSyncingSelection = false;
}

void plModelingUvEditorView::PullSelectionFromBrushTool()
{
  plBrushToolContext* pContext = GetBrushContext(m_pDocument);
  if (pContext == nullptr || pContext->GetTargetBrush() == nullptr || pContext->GetTargetBrush() != GetTargetObject() ||
      pContext->GetSubMode() != plBrushSubMode::Face)
    return;

  m_Model.SelectFaceIds(pContext->GetSelectedFaces());
  m_bDrawDirty = true;
  m_bTextsDirty = true;
}

// ---- edits ----------------------------------------------------------------

void plModelingUvEditorView::BeginPreview(plStringView sName)
{
  if (m_bPreview || m_pDocument == nullptr || GetTargetObject() == nullptr)
    return;

  m_pDocument->GetCommandHistory()->BeginTemporaryCommands(sName, true);
  m_bPreview = true;
  m_bPreviewDirty = false;
}

void plModelingUvEditorView::WritePreview()
{
  if (!m_bPreview || !m_bPreviewDirty)
    return;

  const plDocumentObject* pTarget = GetTargetObject();
  if (pTarget == nullptr)
    return;

  m_bPreviewDirty = false;

  plBrushUVState state = m_State;
  state.m_Layout = m_Model.GetLayout();

  plDynamicArray<plUInt32> faces;
  m_Model.GetAffectedFaces(faces);

  auto* pHistory = m_pDocument->GetCommandHistory();

  m_bWriting = true;
  pHistory->StartTransaction("Edit UVs");
  const plStatus result = plBrushUVCommands::Store(m_pDocument, pTarget, state, faces, "Edit UVs");
  if (result.Succeeded())
    pHistory->FinishTransaction();
  else
    pHistory->CancelTransaction();
  m_bWriting = false;

  if (!result.m_sMessage.IsEmpty())
    SetStatus(result.m_sMessage);
}

void plModelingUvEditorView::EndPreview(bool bCommit)
{
  if (!m_bPreview)
    return;

  if (bCommit)
    WritePreview();

  m_bPreview = false;

  if (m_pDocument == nullptr)
    return;

  m_bWriting = true;
  if (bCommit)
    m_pDocument->GetCommandHistory()->FinishTemporaryCommands();
  else
    m_pDocument->GetCommandHistory()->CancelTemporaryCommands();
  m_bWriting = false;

  m_bReload = true;
  RequestRedraw();
}

plStatus plModelingUvEditorView::StoreLayout(const plMeshUVLayout& layout, plStringView sName)
{
  const plDocumentObject* pTarget = GetTargetObject();
  if (pTarget == nullptr)
    return plStatus("No brush.");

  plBrushUVState state = m_State;
  state.m_Layout = layout;

  plDynamicArray<plUInt32> faces;
  m_Model.GetAffectedFaces(faces);
  if (faces.IsEmpty())
    state.GatherFaces(plHashSet<plUInt32>(), faces);

  m_bWriting = true;
  const plStatus result = plBrushUVCommands::Store(m_pDocument, pTarget, state, faces, sName);
  m_bWriting = false;

  m_bReload = true;
  RequestRedraw();
  return result;
}

void plModelingUvEditorView::RunIslandTool(plStringView sId)
{
  const plDocumentObject* pTarget = GetTargetObject();
  if (pTarget == nullptr)
    return;

  plHashSet<plUInt32> ids;
  m_Model.GetSelectedFaceIds(ids);

  // the faces the tool works on: the selection, or everything
  plDynamicArray<plUInt32> faces;
  m_Model.GetAffectedFaces(faces);
  if (faces.IsEmpty())
    m_State.GatherFaces(plHashSet<plUInt32>(), faces);

  plStatus result(PL_SUCCESS);
  plMeshUVLayout layout = m_Model.GetLayout();

  if (sId == "Uv.Unwrap")
  {
    result = plBrushUVCommands::Unwrap(m_pDocument, pTarget, ids);
  }
  else if (sId == "Uv.Pack")
  {
    plMeshUVPackOptions options;
    options.m_uiResolution = m_uiResolution;
    result = plBrushUVCommands::Pack(m_pDocument, pTarget, ids, options);
  }
  else if (sId == "Uv.Straighten")
  {
    plMeshUV::Straighten(m_State.m_Mesh, faces, layout);
    result = StoreLayout(layout, "Straighten UV Islands");
  }
  else if (sId == "Uv.Fit")
  {
    plMeshUV::FitToUnit(faces, layout);
    result = StoreLayout(layout, "Fit UVs");
  }
  else if (sId == "Uv.Stitch")
  {
    plMeshUV::Stitch(m_State.m_Mesh, faces, layout);
    result = StoreLayout(layout, "Stitch UV Islands");
  }
  else if (sId == "Uv.Density")
  {
    plMeshUV::NormalizeDensity(m_State.m_Mesh, faces, layout);
    result = StoreLayout(layout, "Even Out Texel Density");
  }
  else if (sId == "Uv.RotateLeft" || sId == "Uv.RotateRight" || sId == "Uv.FlipU" || sId == "Uv.FlipV")
  {
    if (!m_Model.HasSelection())
      m_Model.SelectAll();

    if (sId == "Uv.RotateLeft")
      m_Model.Rotate90(false);
    else if (sId == "Uv.RotateRight")
      m_Model.Rotate90(true);
    else
      m_Model.Flip(sId == "Uv.FlipU");

    result = StoreLayout(m_Model.GetLayout(), sId.StartsWith("Uv.Flip") ? "Flip UVs" : "Rotate UVs");
  }

  m_bReload = true;
  SetStatus(result.Failed() ? result.m_sMessage.GetView() : (result.m_sMessage.IsEmpty() ? plStringView("Done.") : result.m_sMessage.GetView()));
}

void plModelingUvEditorView::ApplyFields()
{
  if (!IsReady() || !m_Model.HasSelection())
  {
    SetStatus("Select something to transform.");
    return;
  }

  auto& board = GetSurface()->GetBlackboard();
  const plVec2 vMove(ReadNumber(board, s_sMoveU, 0.0f), ReadNumber(board, s_sMoveV, 0.0f));
  const float fDegrees = ReadNumber(board, s_sRotate, 0.0f);
  plVec2 vScale(ReadNumber(board, s_sScaleU, 1.0f), ReadNumber(board, s_sScaleV, 1.0f));

  if (vScale.x == 0.0f || vScale.y == 0.0f)
  {
    SetStatus("A scale of zero would collapse the UVs.");
    return;
  }

  // counter-clockwise on screen is clockwise in UV coordinates, whose V runs down the screen
  m_Model.ApplyTransform(vMove, plAngle::MakeFromDegree(-fDegrees), vScale);
  const plStatus result = StoreLayout(m_Model.GetLayout(), "Transform UVs");
  SetStatus(result.Failed() ? result.m_sMessage.GetView() : plStringView("Transformed."));

  board.SetEntryValue(s_sMoveU, plString("0"));
  board.SetEntryValue(s_sMoveV, plString("0"));
  board.SetEntryValue(s_sRotate, plString("0"));
  board.SetEntryValue(s_sScaleU, plString("1"));
  board.SetEntryValue(s_sScaleV, plString("1"));
}

void plModelingUvEditorView::SetStatus(plStringView sText)
{
  m_sStatus = sText;
  m_bTextsDirty = true;
  RequestRedraw();
}

// ---- view ----------------------------------------------------------------

plRectFloat plModelingUvEditorView::GetCanvasRect() const
{
  const plVec2 vSize = IsReady() ? GetSurface()->GetLogicalSize() : plVec2::MakeZero();
  const float fBottom = s_fTransformRow + plEditorUi::StatusRowHeight + 1.0f;
  return plRectFloat(0.0f, m_fStripHeight, vSize.x, plMath::Max(1.0f, vSize.y - m_fStripHeight - fBottom));
}

void plModelingUvEditorView::FrameSelection()
{
  plVec2 vMin(0.0f), vMax(1.0f);

  if (!m_Model.GetSelectionBounds(vMin, vMax))
  {
    plDynamicArray<plUInt32> faces;
    for (plUInt32 f = 0; f < m_Model.GetLayout().m_FaceUVs.GetCount(); ++f)
    {
      if (m_Model.GetIslands().m_IslandOfFace[f] != plInvalidIndex)
        faces.PushBack(f);
    }

    if (faces.IsEmpty())
    {
      vMin = plVec2(0.0f);
      vMax = plVec2(1.0f);
    }
    else
    {
      plMeshUV::GetBounds(faces, m_Model.GetLayout(), vMin, vMax);

      // the tile stays in view with the layout
      vMin = vMin.CompMin(plVec2(0.0f));
      vMax = vMax.CompMax(plVec2(1.0f));
    }
  }

  const plRectFloat canvas = GetCanvasRect();
  m_View.Frame(vMin, vMax, plVec2(canvas.x, canvas.y), plVec2(canvas.width, canvas.height));
  m_bDrawDirty = true;
  RequestRedraw();
}

void plModelingUvEditorView::OnUiUpdate()
{
  if (!IsReady())
    return;

  const plVec2 vSize = GetSurface()->GetLogicalSize();
  if (vSize != m_vBuiltSize)
    m_bRebuild = true;

  // the target follows the selection
  const plDocumentObject* pTarget = FindTarget();
  const plUuid targetGuid = pTarget != nullptr ? pTarget->GetGuid() : plUuid();
  if (targetGuid != m_TargetGuid)
  {
    if (m_Gesture == Gesture::Gizmo || m_Gesture == Gesture::Modal)
      FinishDrag(false);

    m_Gesture = Gesture::None;
    m_TargetGuid = targetGuid;
    m_bHasTarget = false;
    m_bReload = true;
    m_bFramed = false;
  }

  if (m_bReload && !m_bPreview)
    Reload();

  if (m_bRebuild)
    BuildDocument();

  const plRectFloat canvas = GetCanvasRect();
  if (!m_bFramed && canvas.width > 32.0f && canvas.height > 32.0f)
  {
    m_bFramed = true;
    FrameSelection();
  }

  if (m_bTextsDirty)
    PublishTexts();

  if (m_bDrawDirty)
    Draw();
}

void plModelingUvEditorView::BuildDocument()
{
  using namespace plEditorUi;

  m_bRebuild = false;
  m_vBuiltSize = GetSurface()->GetLogicalSize();
  const float fWidth = m_vBuiltSize.x;
  const float fHeight = m_vBuiltSize.y;

  auto& board = GetSurface()->GetBlackboard();

  plUiPanel* pRoot = Panel();
  pRoot->m_Color = Surface();

  // ---- tool strip: groups wrap whole to the panel's width
  auto* pStrip = Panel(pRoot);
  pStrip->m_Color = Surface();

  float x = 6.0f;
  float y = 3.0f;

  auto button = [&](plStringView sName, plStringView sLabel, plStringView sTooltip, bool bToggle) -> plUiButton*
  {
    const float fButtonWidth = MeasureText(sLabel) + 18.0f;
    if (x + fButtonWidth > fWidth - 6.0f && x > 6.0f)
    {
      x = 6.0f;
      y += s_fRow;
    }

    if (bToggle)
    {
      auto* pPlate = Panel(pStrip);
      Place(pPlate, plRectFloat(x, y, fButtonWidth, s_fButtonHeight));
      pPlate->m_Color = Selection();
      pPlate->m_vCornerRadius = plVec4(4);
      pPlate->m_sVisibleBinding = OnEntry(sName);
    }

    auto* pButton = TextButton(pStrip, sLabel, sName);
    Place(pButton, plRectFloat(x, y, fButtonWidth, s_fButtonHeight));
    pButton->m_Color = WithAlpha(Surface(), 0);
    pButton->m_hStyle = GetGhostStyle();
    pButton->m_fBorderWidth = 0;
    SetToolTip(board, sName, sTooltip);

    x += fButtonWidth + 2.0f;
    return pButton;
  };

  // a button whose label is a text binding (it shows the current setting); sWidest sizes it
  auto settingButton = [&](plStringView sName, plStringView sWidest, plStringView sBinding, plStringView sTooltip)
  {
    plUiButton* pButton = button(sName, sWidest, sTooltip, false);
    if (!pButton->m_Children.IsEmpty())
    {
      if (auto* pText = plDynamicCast<plUiText*>(pButton->m_Children[0]))
      {
        pText->m_sText.Clear();
        pText->m_sTextBinding = sBinding;
      }
    }
    x += 10.0f;
  };

  auto group = [&](plArrayPtr<const ToolButton> buttons, bool bToggle)
  {
    // a group that does not fit starts a new row
    float fGroupWidth = 0.0f;
    for (const ToolButton& b : buttons)
      fGroupWidth += MeasureText(b.m_szLabel) + 20.0f;

    if (x + fGroupWidth > fWidth - 6.0f && x > 6.0f)
    {
      x = 6.0f;
      y += s_fRow;
    }

    for (const ToolButton& b : buttons)
      button(b.m_szName, b.m_szLabel, b.m_szTooltip, bToggle);

    x += 10.0f;
  };

  group(s_GizmoButtons, true);
  group(s_ModeButtons, true);

  settingButton("Uv.Pivot", "Pivot: Each Island", "Uv.PivotText",
    "Where rotation and scale pivot: the selection's centre, each island's own centre, or a point placed with Alt+drag");
  settingButton("Uv.Resolution", "4096 px", "Uv.ResolutionText", "The texture size Ctrl snaps moves to, and packing measures its margin in");

  x = 6.0f;
  y += s_fRow;
  group(s_ToolButtons, false);

  m_fStripHeight = y + s_fRow;
  Place(pStrip, plRectFloat(0, 0, fWidth, m_fStripHeight));

  auto* pLine = Panel(pRoot);
  Place(pLine, plRectFloat(0, m_fStripHeight - 1.0f, fWidth, 1.0f));
  pLine->m_Color = Line();

  // ---- canvas
  const plRectFloat canvas = GetCanvasRect();
  auto* pDrawing = DrawList(pRoot, "Uv.CanvasDrawing", s_sCanvasEntry.GetView());
  Place(pDrawing, canvas);

  // ---- transform row
  const float fRowY = canvas.y + canvas.height + 4.0f;
  float fx = 6.0f;

  auto label = [&](plStringView sText)
  {
    auto* pText = Text(pRoot, sText);
    const float w = MeasureText(sText) + 6.0f;
    Place(pText, plRectFloat(fx, fRowY, w, 24));
    pText->m_Color = Muted();
    fx += w;
  };

  auto field = [&](plStringView sName, const plHashedString& sBinding, plStringView sLetter, plStringView sUnit, float w, plStringView sTooltip)
  {
    NumberField(pRoot, plRectFloat(fx, fRowY, w, 24), sName, sBinding.GetView(), "Uv.Apply", sLetter, sUnit);
    SetToolTip(board, sName, sTooltip);
    fx += w + 4.0f;
  };

  label("Move");
  field("Uv.MoveU", s_sMoveU, "U", {}, 64, "Move along U, in UV units (Enter applies)");
  field("Uv.MoveV", s_sMoveV, "V", {}, 64, "Move along V, in UV units (Enter applies)");
  fx += 6.0f;
  label("Rotate");
  field("Uv.Rotate", s_sRotate, {}, "deg", 64, "Turn counter-clockwise, in degrees (Enter applies)");
  fx += 6.0f;
  label("Scale");
  field("Uv.ScaleU", s_sScaleU, "U", {}, 56, "Scale along U (Enter applies)");
  field("Uv.ScaleV", s_sScaleV, "V", {}, 56, "Scale along V (Enter applies)");

  auto* pApply = TextButton(pRoot, "Apply", "Uv.Apply");
  Place(pApply, plRectFloat(fx, fRowY, 56, 24));
  SetToolTip(board, "Uv.Apply", "Apply the move, turn and scale to the selection around the pivot");
  fx += 62.0f;

  if (fx + 120.0f < fWidth)
  {
    auto* pReadout = Text(pRoot, {}, "Uv.ReadoutText");
    Place(pReadout, plRectFloat(fx, fRowY, fWidth - fx - 6.0f, 24));
    pReadout->m_hFont = GetCodeFont();
    pReadout->m_uiFontSize = FontSize - 2;
    pReadout->m_Color = Foreground();
  }

  StatusRow(pRoot, "Uv.StatusLeft", "Uv.StatusRight");

  PL_IGNORE_UNUSED(fHeight);
  SetDocument(Finish(pRoot));

  m_bDrawDirty = true;
  m_bTextsDirty = true;
}

void plModelingUvEditorView::PublishTexts()
{
  m_bTextsDirty = false;

  auto& board = GetSurface()->GetBlackboard();

  for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_GizmoButtons); ++i)
    board.SetEntryValue(OnEntry(s_GizmoButtons[i].m_szName).GetView(), static_cast<plUInt32>(m_GizmoMode) == i);

  for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_ModeButtons); ++i)
    board.SetEntryValue(OnEntry(s_ModeButtons[i].m_szName).GetView(), static_cast<plUInt32>(m_Model.GetSelectMode()) == i);

  const char* szPivot = "Pivot: Selection";
  if (m_Model.GetPivotMode() == plUvPivotMode::EachIsland)
    szPivot = "Pivot: Each Island";
  else if (m_Model.GetPivotMode() == plUvPivotMode::Custom)
    szPivot = "Pivot: Custom";
  board.SetEntryValue("Uv.PivotText", plString(szPivot));

  plStringBuilder s;
  s.SetFormat("{} px", m_uiResolution);
  board.SetEntryValue("Uv.ResolutionText", plString(s));

  // the readout of the drag, counter-clockwise on screen for turns
  s.Clear();
  if (m_Gesture == Gesture::Gizmo || m_Gesture == Gesture::Modal)
  {
    if (m_Readout.m_vMove != plVec2::MakeZero())
    {
      s.SetFormat("Move {}, {}  ({}, {} px)", plArgF(m_Readout.m_vMove.x, 4), plArgF(m_Readout.m_vMove.y, 4), plArgF(m_Readout.m_vMove.x * m_uiResolution, 1),
        plArgF(m_Readout.m_vMove.y * m_uiResolution, 1));
    }
    else if (m_Readout.m_fAngle != 0.0f)
    {
      s.SetFormat("Rotate {} deg", plArgF(-m_Readout.m_fAngle, 1));
    }
    else if (m_Readout.m_vScale != plVec2(1, 1))
    {
      s.SetFormat("Scale {} x {}", plArgF(m_Readout.m_vScale.x, 3), plArgF(m_Readout.m_vScale.y, 3));
    }
  }
  board.SetEntryValue("Uv.ReadoutText", plString(s));

  // counts on the left, the last result on the right
  s.Clear();
  if (!m_bHasTarget)
  {
    s = "No brush: select one, or edit one with the Brush tool";
  }
  else
  {
    plHashSet<plUInt32> ids;
    m_Model.GetSelectedFaceIds(ids);

    plUInt32 uiFaces = 0;
    for (plUInt32 f = 0; f < m_Model.GetIslands().m_IslandOfFace.GetCount(); ++f)
    {
      if (m_Model.GetIslands().m_IslandOfFace[f] != plInvalidIndex)
        ++uiFaces;
    }

    s.SetFormat("{}  |  {} faces, {} islands, {} seams  |  {} selected", m_sTargetName, uiFaces, m_Model.GetIslands().m_Faces.GetCount(), m_Model.GetSeams().GetCount(),
      ids.GetCount());
  }
  board.SetEntryValue("Uv.StatusLeft", plString(s));
  board.SetEntryValue("Uv.StatusRight", m_sStatus);
}

void plModelingUvEditorView::Draw()
{
  using namespace plEditorUi;

  m_bDrawDirty = false;
  m_Writer.Clear();

  const plRectFloat canvas = GetCanvasRect();
  const plRectFloat local(0, 0, canvas.width, canvas.height);

  m_Writer.Rect(local, Background());
  m_Writer.PushClip(local);

  DrawGrid(canvas);

  if (m_bHasTarget)
  {
    DrawFaces();
    DrawGizmo();
  }
  else
  {
    m_Writer.Text(plRectFloat(0, local.height * 0.5f - 12.0f, local.width, 24.0f), "Select a brush, or edit one with the Brush tool, to see its UVs", Muted(), FontSize,
      plUiTextHAlign::Center);
  }

  if (m_Gesture == Gesture::Marquee)
  {
    const plVec2 a = m_vPressSurface - plVec2(canvas.x, canvas.y);
    const plVec2 b = m_vPointer - plVec2(canvas.x, canvas.y);
    const plRectFloat marquee(plMath::Min(a.x, b.x), plMath::Min(a.y, b.y), plMath::Abs(a.x - b.x), plMath::Abs(a.y - b.y));
    m_Writer.Rect(marquee, WithAlpha(Accent(), 20));
    m_Writer.RectOutline(marquee, Accent(), 1.0f);
  }

  m_Writer.PopClip();

  plUiPublishDrawList(GetSurface()->GetBlackboard(), s_sCanvasEntry, m_Writer);
  RequestRedraw();
}

void plModelingUvEditorView::DrawGrid(const plRectFloat& canvas)
{
  using namespace plEditorUi;

  const plVec2 vOffset(canvas.x, canvas.y);
  const plVec2 vMinUV = m_View.ToUV(vOffset);
  const plVec2 vMaxUV = m_View.ToUV(vOffset + plVec2(canvas.width, canvas.height));

  // the 0..1 tile
  const plVec2 t0 = ToSurface(plVec2(0, 0)) - vOffset;
  const plVec2 t1 = ToSurface(plVec2(1, 1)) - vOffset;
  m_Writer.Rect(plRectFloat(t0.x, t0.y, t1.x - t0.x, t1.y - t0.y), Field());

  // lines at least 24 pixels apart, every eighth of the tile at most
  float fStep = 0.125f;
  while (fStep * m_View.m_fZoom < 24.0f)
    fStep *= 2.0f;
  while (fStep * m_View.m_fZoom > 96.0f && fStep > 1.0f / 64.0f)
    fStep *= 0.5f;

  const float fFirstU = plMath::Floor(vMinUV.x / fStep) * fStep;
  for (float u = fFirstU; u <= vMaxUV.x; u += fStep)
  {
    const float sx = ToSurface(plVec2(u, 0)).x - vOffset.x;
    const bool bMajor = plMath::Abs(u - plMath::Round(u)) < 1e-4f;
    m_Writer.Rect(plRectFloat(plMath::Round(sx), 0, 1, canvas.height), WithAlpha(Line(), bMajor ? 200 : 70));
  }

  const float fFirstV = plMath::Floor(vMinUV.y / fStep) * fStep;
  for (float v = fFirstV; v <= vMaxUV.y; v += fStep)
  {
    const float sy = ToSurface(plVec2(0, v)).y - vOffset.y;
    const bool bMajor = plMath::Abs(v - plMath::Round(v)) < 1e-4f;
    m_Writer.Rect(plRectFloat(0, plMath::Round(sy), canvas.width, 1), WithAlpha(Line(), bMajor ? 200 : 70));
  }

  m_Writer.RectOutline(plRectFloat(t0.x, t0.y, t1.x - t0.x, t1.y - t0.y), WithAlpha(Accent(), 160), 1.0f);
  m_Writer.Text(plRectFloat(t0.x + 4, t0.y - 18, 60, 16), "0, 0", Dim(), MinFontSize, plUiTextHAlign::Left, plUiTextVAlign::Center, true);
  m_Writer.Text(plRectFloat(t1.x - 64, t1.y + 2, 60, 16), "1, 1", Dim(), MinFontSize, plUiTextHAlign::Right, plUiTextVAlign::Center, true);
}

void plModelingUvEditorView::DrawFaces()
{
  using namespace plEditorUi;

  const plRectFloat canvas = GetCanvasRect();
  const plVec2 vOffset(canvas.x, canvas.y);
  const plMeshUVLayout& layout = m_Model.GetLayout();
  const plEditableMesh& mesh = m_Model.GetMesh();
  const bool bFaceSelect = m_Model.GetSelectMode() == plUvSelectMode::Face || m_Model.GetSelectMode() == plUvSelectMode::Island;
  const bool bShowVertices = m_Model.GetSelectMode() == plUvSelectMode::Vertex || m_Model.GetSelectMode() == plUvSelectMode::Edge;

  plHybridArray<plVec2, 64> fan;
  plHybridArray<plVec2, 16> outline;

  // fills first, then edges over all of them
  for (plUInt32 f = 0; f < layout.m_FaceUVs.GetCount(); ++f)
  {
    if (m_Model.GetIslands().m_IslandOfFace[f] == plInvalidIndex)
      continue;

    const auto& uvs = layout.m_FaceUVs[f];
    if (uvs.GetCount() < 3)
      continue;

    bool bAll = true;
    for (plUInt32 c = 0; c < uvs.GetCount(); ++c)
      bAll = bAll && m_Model.IsCornerSelected(f, c);

    plColorGammaUB fill = WithAlpha(Accent(), 30);
    if (bAll && bFaceSelect)
      fill = WithAlpha(Selection(), 150);
    else if ((mesh.m_Faces[f].m_uiFlags & plBrushFaceFlags::UVStale) != 0)
      fill = WithAlpha(Warning(), 60);

    fan.Clear();
    const plVec2 p0 = ToSurface(uvs[0]) - vOffset;
    for (plUInt32 c = 1; c + 1 < uvs.GetCount(); ++c)
    {
      fan.PushBack(p0);
      fan.PushBack(ToSurface(uvs[c]) - vOffset);
      fan.PushBack(ToSurface(uvs[c + 1]) - vOffset);
    }
    m_Writer.Triangles(plUiPoints(fan), fill);
  }

  const plHashSet<plUInt64>& seamEdges = m_Model.GetSeamEdges();
  for (plUInt32 f = 0; f < layout.m_FaceUVs.GetCount(); ++f)
  {
    if (m_Model.GetIslands().m_IslandOfFace[f] == plInvalidIndex)
      continue;

    const auto& uvs = layout.m_FaceUVs[f];
    const plUInt32 uiCount = uvs.GetCount();

    outline.Clear();
    for (plUInt32 c = 0; c < uiCount; ++c)
      outline.PushBack(ToSurface(uvs[c]) - vOffset);
    if (uiCount > 0)
      outline.PushBack(outline[0]);
    m_Writer.Polyline(plUiPoints(outline), WithAlpha(Foreground(), 150), 1.0f);

    for (plUInt32 c = 0; c < uiCount; ++c)
    {
      const plUInt32 n = (c + 1) % uiCount;
      const bool bSeam = seamEdges.Contains(plUvEditModel::MakeCornerRef(f, c));
      const bool bSelected = !bFaceSelect && m_Model.IsCornerSelected(f, c) && m_Model.IsCornerSelected(f, n);

      if (bSelected)
        m_Writer.Line(outline[c], outline[n], Accent(), 2.5f);
      else if (bSeam)
        m_Writer.Line(outline[c], outline[n], Danger(), 2.0f);
    }
  }

  if (bShowVertices)
  {
    for (plUInt32 f = 0; f < layout.m_FaceUVs.GetCount(); ++f)
    {
      if (m_Model.GetIslands().m_IslandOfFace[f] == plInvalidIndex)
        continue;

      for (plUInt32 c = 0; c < layout.m_FaceUVs[f].GetCount(); ++c)
      {
        const plVec2 p = ToSurface(layout.m_FaceUVs[f][c]) - vOffset;
        if (m_Model.IsCornerSelected(f, c))
          m_Writer.Rect(plRectFloat(p.x - 3.0f, p.y - 3.0f, 6.0f, 6.0f), Accent());
        else
          m_Writer.Rect(plRectFloat(p.x - 2.0f, p.y - 2.0f, 4.0f, 4.0f), Muted());
      }
    }
  }
}

void plModelingUvEditorView::DrawGizmo()
{
  using namespace plEditorUi;

  const plRectFloat canvas = GetCanvasRect();
  const plVec2 vOffset(canvas.x, canvas.y);

  if (m_Model.GetPivotMode() == plUvPivotMode::Custom)
  {
    const plVec2 p = ToSurface(m_Model.GetGizmoPivot()) - vOffset;
    m_Writer.Diamond(p, 6.0f, WithAlpha(Warning(), 200), Background(), 1.0f);
  }

  if (m_GizmoMode == plUvGizmoMode::Select || !m_Model.HasSelection())
    return;

  const plVec2 p = ToSurface(m_Model.GetGizmoPivot()) - vOffset;
  const plUvGizmoHandle::Enum active = m_Model.IsDragging() ? plUvGizmoHandle::None : m_HoverHandle;

  const float fAxis = plUvEditModel::s_fAxisLength;
  const float fCenter = plUvEditModel::s_fCenterHalf;
  const plColorGammaUB colorU = Axis(0);
  const plColorGammaUB colorV = Axis(1);
  const plColorGammaUB hover = Accent();

  auto axisColor = [&](plUvGizmoHandle::Enum handle, plColorGammaUB color)
  { return active == handle ? hover : color; };

  switch (m_GizmoMode)
  {
    case plUvGizmoMode::Move:
    {
      const plColorGammaUB u = axisColor(plUvGizmoHandle::MoveU, colorU);
      const plColorGammaUB v = axisColor(plUvGizmoHandle::MoveV, colorV);
      m_Writer.Line(p, p + plVec2(fAxis - 8.0f, 0), u, 2.0f);
      m_Writer.Line(p, p + plVec2(0, fAxis - 8.0f), v, 2.0f);

      const plVec2 arrowU[] = {p + plVec2(fAxis, 0), p + plVec2(fAxis - 10.0f, -5.0f), p + plVec2(fAxis - 10.0f, 5.0f)};
      const plVec2 arrowV[] = {p + plVec2(0, fAxis), p + plVec2(5.0f, fAxis - 10.0f), p + plVec2(-5.0f, fAxis - 10.0f)};
      m_Writer.Triangles(plUiPoints(arrowU), u);
      m_Writer.Triangles(plUiPoints(arrowV), v);

      m_Writer.Text(plRectFloat(p.x + fAxis + 2.0f, p.y - 8.0f, 14, 16), "U", u, MinFontSize);
      m_Writer.Text(plRectFloat(p.x - 4.0f, p.y + fAxis + 2.0f, 14, 16), "V", v, MinFontSize);

      const plColorGammaUB center = axisColor(plUvGizmoHandle::MoveFree, Foreground());
      m_Writer.Rect(plRectFloat(p.x - fCenter, p.y - fCenter, 2.0f * fCenter, 2.0f * fCenter), WithAlpha(center, 60));
      m_Writer.RectOutline(plRectFloat(p.x - fCenter, p.y - fCenter, 2.0f * fCenter, 2.0f * fCenter), center, 1.5f);
      break;
    }

    case plUvGizmoMode::Rotate:
    {
      const plColorGammaUB ring = axisColor(plUvGizmoHandle::Rotate, Foreground());
      m_Writer.Circle(p, plUvEditModel::s_fRingRadius, plColorGammaUB(0, 0, 0, 0), ring, active == plUvGizmoHandle::Rotate ? 3.0f : 2.0f);
      m_Writer.Circle(p, 2.5f, ring);

      if (m_Model.IsDragging() && m_Readout.m_fAngle != 0.0f)
      {
        const plVec2 vCurrent = m_vPointer - vOffset - p;
        if (!vCurrent.IsZero(1e-3f))
          m_Writer.Line(p, p + vCurrent.GetNormalized() * plUvEditModel::s_fRingRadius, Accent(), 1.5f);
      }
      break;
    }

    case plUvGizmoMode::Scale:
    {
      const plColorGammaUB u = axisColor(plUvGizmoHandle::ScaleU, colorU);
      const plColorGammaUB v = axisColor(plUvGizmoHandle::ScaleV, colorV);
      const float h = plUvEditModel::s_fHandleHalf;
      m_Writer.Line(p, p + plVec2(fAxis, 0), u, 2.0f);
      m_Writer.Line(p, p + plVec2(0, fAxis), v, 2.0f);
      m_Writer.Rect(plRectFloat(p.x + fAxis - h, p.y - h, 2.0f * h, 2.0f * h), u);
      m_Writer.Rect(plRectFloat(p.x - h, p.y + fAxis - h, 2.0f * h, 2.0f * h), v);

      const plColorGammaUB center = axisColor(plUvGizmoHandle::ScaleUniform, Foreground());
      m_Writer.Rect(plRectFloat(p.x - fCenter, p.y - fCenter, 2.0f * fCenter, 2.0f * fCenter), WithAlpha(center, 90));
      m_Writer.RectOutline(plRectFloat(p.x - fCenter, p.y - fCenter, 2.0f * fCenter, 2.0f * fCenter), center, 1.5f);
      break;
    }

    default:
      break;
  }
}

// ---- input ----------------------------------------------------------------

void plModelingUvEditorView::OnUiEvent(const plMsgUiEvent& event)
{
  const plStringView sId = event.m_sIdentifier.GetView();

  for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_GizmoButtons); ++i)
  {
    if (sId == s_GizmoButtons[i].m_szName)
    {
      m_GizmoMode = static_cast<plUvGizmoMode::Enum>(i);
      m_bTextsDirty = m_bDrawDirty = true;
      RequestRedraw();
      return;
    }
  }

  for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_ModeButtons); ++i)
  {
    if (sId == s_ModeButtons[i].m_szName)
    {
      m_Model.SetSelectMode(static_cast<plUvSelectMode::Enum>(i));
      PushSelectionToBrushTool();
      m_bTextsDirty = m_bDrawDirty = true;
      RequestRedraw();
      return;
    }
  }

  if (sId == "Uv.Pivot")
  {
    m_Model.SetPivotMode(static_cast<plUvPivotMode::Enum>((static_cast<plUInt32>(m_Model.GetPivotMode()) + 1) % 3));
    m_bTextsDirty = m_bDrawDirty = true;
    RequestRedraw();
  }
  else if (sId == "Uv.Resolution")
  {
    plUInt32 uiNext = 0;
    for (plUInt32 i = 0; i < PL_ARRAY_SIZE(s_Resolutions); ++i)
    {
      if (s_Resolutions[i] == m_uiResolution)
        uiNext = (i + 1) % PL_ARRAY_SIZE(s_Resolutions);
    }
    m_uiResolution = s_Resolutions[uiNext];
    m_bTextsDirty = true;
    RequestRedraw();
  }
  else if (sId == "Uv.Frame")
  {
    FrameSelection();
  }
  else if (sId == "Uv.Apply")
  {
    ApplyFields();
  }
  else if (sId.StartsWith("Uv."))
  {
    for (const ToolButton& b : s_ToolButtons)
    {
      if (sId == b.m_szName)
      {
        RunIslandTool(sId);
        return;
      }
    }
  }
}

void plModelingUvEditorView::OnFocusLost()
{
  if (m_Gesture == Gesture::Modal || m_Gesture == Gesture::Gizmo)
    FinishDrag(false);
}

void plModelingUvEditorView::OnPointerCancelled()
{
  if (m_Gesture == Gesture::Gizmo || m_Gesture == Gesture::Modal)
    FinishDrag(false);

  m_Gesture = Gesture::None;
  m_bDrawDirty = true;
}

void plModelingUvEditorView::OnPointer(const plEditorUiPointerEvent& e)
{
  using Type = plEditorUiPointerEvent::Type;
  using Button = plEditorUiPointerEvent::Button;

  const plRectFloat canvas = GetCanvasRect();
  const bool bInCanvas = Inside(canvas, e.m_vPosition) && (e.m_sElement.IsEmpty() || e.m_sElement == "Uv.CanvasDrawing");
  const plVec2 vPrevious = m_vPointer;
  if (e.m_Type != Type::Wheel)
    m_vPointer = e.m_vPosition;

  switch (e.m_Type)
  {
    case Type::Wheel:
      if (bInCanvas && e.m_fWheel != 0.0f)
      {
        m_View.ZoomAt(e.m_vPosition, plMath::Pow(s_fWheelFactor, e.m_fWheel));
        m_bDrawDirty = true;
        RequestRedraw();
      }
      return;

    case Type::Move:
      if (m_Gesture == Gesture::Modal)
      {
        UpdateDrag(e.m_vPosition, e.m_uiModifiers);
      }
      else if (m_Gesture == Gesture::Pan)
      {
        m_View.m_vOrigin += e.m_vPosition - vPrevious;
        m_bDrawDirty = true;
        RequestRedraw();
      }
      else if (m_Gesture == Gesture::None && m_bHasTarget)
      {
        const plUvGizmoHandle::Enum hover = bInCanvas ? m_Model.HitGizmo(m_View, m_GizmoMode, e.m_vPosition) : plUvGizmoHandle::None;
        if (hover != m_HoverHandle)
        {
          m_HoverHandle = hover;
          m_bDrawDirty = true;
          RequestRedraw();
        }
      }
      return;

    case Type::Press:
      if (m_Gesture == Gesture::Modal)
      {
        FinishDrag(e.m_Button == Button::Left);
        return;
      }

      if (m_Gesture == Gesture::Gizmo && e.m_Button == Button::Right)
      {
        FinishDrag(false);
        return;
      }

      if (!bInCanvas)
        return;

      if (e.m_Button == Button::Middle || e.m_Button == Button::Right)
      {
        m_Gesture = Gesture::Pan;
        return;
      }

      if (e.m_Button == Button::Left && m_bHasTarget)
        OnCanvasPress(e);
      return;

    case Type::DragStart:
    case Type::DragMove:
      if (m_Gesture == Gesture::Pan)
      {
        m_View.m_vOrigin += e.m_vPosition - vPrevious;
        m_bDrawDirty = true;
        RequestRedraw();
      }
      else
      {
        OnCanvasDrag(e);
      }
      return;

    case Type::Release:
    case Type::Drop:
      if (m_Gesture == Gesture::Pan)
      {
        m_Gesture = Gesture::None;
        return;
      }

      if (m_Gesture != Gesture::Modal)
        OnCanvasRelease(e, e.m_Type == Type::Drop);
      return;

    case Type::DragCancel:
      if (m_Gesture == Gesture::Gizmo)
        FinishDrag(false);
      else if (m_Gesture != Gesture::Modal)
        m_Gesture = Gesture::None;
      m_bDrawDirty = true;
      RequestRedraw();
      return;

    default:
      return;
  }
}

void plModelingUvEditorView::OnCanvasPress(const plEditorUiPointerEvent& e)
{
  const plVec2 vUV = m_View.ToUV(e.m_vPosition);
  m_vPressSurface = e.m_vPosition;
  m_uiPressModifiers = e.m_uiModifiers;

  // Alt places the custom pivot
  if (e.HasModifier(plEditorUiPointerEvent::Alt))
  {
    m_Model.SetCustomPivot(vUV);
    m_Gesture = Gesture::Pivot;
    m_bDrawDirty = m_bTextsDirty = true;
    RequestRedraw();
    return;
  }

  const plUvGizmoHandle::Enum handle = m_Model.HitGizmo(m_View, m_GizmoMode, e.m_vPosition);
  if (handle != plUvGizmoHandle::None)
  {
    m_Model.BeginDrag(handle, vUV);
    BeginPreview(m_GizmoMode == plUvGizmoMode::Rotate ? "Rotate UVs" : (m_GizmoMode == plUvGizmoMode::Scale ? "Scale UVs" : "Move UVs"));
    m_Gesture = Gesture::Gizmo;
    m_Readout = plUvDragReadout();
    return;
  }

  m_Gesture = Gesture::Press;
}

void plModelingUvEditorView::OnCanvasDrag(const plEditorUiPointerEvent& e)
{
  switch (m_Gesture)
  {
    case Gesture::Pivot:
      m_Model.SetCustomPivot(m_View.ToUV(e.m_vPosition));
      m_bDrawDirty = true;
      RequestRedraw();
      return;

    case Gesture::Gizmo:
      UpdateDrag(e.m_vPosition, e.m_uiModifiers);
      return;

    case Gesture::Press:
    {
      // a drag that starts on something moves it (selecting it first); on empty space it draws a marquee
      plDynamicArray<plUInt64> corners;
      const bool bPlain = (m_uiPressModifiers & (plEditorUiPointerEvent::Shift | plEditorUiPointerEvent::Control)) == 0;
      if (bPlain)
        m_Model.Pick(m_View.ToUV(m_vPressSurface), s_fPickPixels / m_View.m_fZoom, corners);

      if (!corners.IsEmpty())
      {
        bool bSelected = true;
        for (plUInt64 uiRef : corners)
          bSelected = bSelected && m_Model.GetSelection().Contains(uiRef);

        if (!bSelected)
        {
          m_Model.Select(corners, plUvSelectOp::Replace);
          PushSelectionToBrushTool();
        }

        m_Model.BeginDrag(plUvGizmoHandle::MoveFree, m_View.ToUV(m_vPressSurface));
        BeginPreview("Move UVs");
        m_Gesture = Gesture::Gizmo;
        m_Readout = plUvDragReadout();
        UpdateDrag(e.m_vPosition, e.m_uiModifiers);
        return;
      }

      m_Gesture = Gesture::Marquee;
      m_bDrawDirty = true;
      RequestRedraw();
      return;
    }

    case Gesture::Marquee:
      m_bDrawDirty = true;
      RequestRedraw();
      return;

    default:
      return;
  }
}

void plModelingUvEditorView::OnCanvasRelease(const plEditorUiPointerEvent& e, bool bDragged)
{
  PL_IGNORE_UNUSED(bDragged);

  const bool bShift = (m_uiPressModifiers & plEditorUiPointerEvent::Shift) != 0;
  const bool bCtrl = (m_uiPressModifiers & plEditorUiPointerEvent::Control) != 0;

  switch (m_Gesture)
  {
    case Gesture::Gizmo:
      FinishDrag(true);
      return;

    case Gesture::Press:
    {
      plDynamicArray<plUInt64> corners;
      m_Model.Pick(m_View.ToUV(e.m_vPosition), s_fPickPixels / m_View.m_fZoom, corners);

      if (corners.IsEmpty())
      {
        if (!bShift && !bCtrl)
          m_Model.ClearSelection();
      }
      else
      {
        m_Model.Select(corners, bCtrl ? plUvSelectOp::Remove : (bShift ? plUvSelectOp::Toggle : plUvSelectOp::Replace));
      }
      break;
    }

    case Gesture::Marquee:
      m_Model.SelectInRect(m_View.ToUV(m_vPressSurface), m_View.ToUV(e.m_vPosition), bCtrl ? plUvSelectOp::Remove : (bShift ? plUvSelectOp::Add : plUvSelectOp::Replace));
      break;

    default:
      break;
  }

  m_Gesture = Gesture::None;
  PushSelectionToBrushTool();
  m_bDrawDirty = m_bTextsDirty = true;
  RequestRedraw();
}

void plModelingUvEditorView::OnKey(const plEditorUiKeyEvent& e)
{
  using Key = plEditorUiKeyEvent::Key;

  if (!m_bHasTarget || e.m_bHandled)
    return;

  // typing in a transform field
  if (!GetSurface()->GetCanvas().GetFocusedElementName().IsEmpty())
    return;

  if (e.m_Key == Key::Escape)
  {
    if (m_Gesture == Gesture::Gizmo || m_Gesture == Gesture::Modal)
      FinishDrag(false);
    else if (m_Gesture == Gesture::Marquee)
      m_Gesture = Gesture::None;
    else
      return;

    e.m_bHandled = true;
    m_bDrawDirty = true;
    RequestRedraw();
    return;
  }

  if (e.m_Key == Key::Enter && m_Gesture == Gesture::Modal)
  {
    FinishDrag(true);
    e.m_bHandled = true;
    return;
  }

  // Ctrl combinations stay the editor's (undo, save)
  if (e.m_Key != Key::Character || (e.m_uiModifiers & plEditorUiPointerEvent::Control) != 0 || m_Gesture != Gesture::None)
    return;

  const bool bAlt = (e.m_uiModifiers & plEditorUiPointerEvent::Alt) != 0;
  const plUInt32 c = (e.m_uiCharacter >= 'A' && e.m_uiCharacter <= 'Z') ? e.m_uiCharacter + ('a' - 'A') : e.m_uiCharacter;

  bool bHandled = true;
  switch (c)
  {
    case 'q':
      m_GizmoMode = plUvGizmoMode::Select;
      break;
    case 'w':
      m_GizmoMode = plUvGizmoMode::Move;
      break;
    case 'e':
      m_GizmoMode = plUvGizmoMode::Rotate;
      break;
    case 'r':
      m_GizmoMode = plUvGizmoMode::Scale;
      break;
    case '1':
    case '2':
    case '3':
    case '4':
      m_Model.SetSelectMode(static_cast<plUvSelectMode::Enum>(c - '1'));
      PushSelectionToBrushTool();
      break;
    case 'f':
      FrameSelection();
      break;
    case 'a':
      if (bAlt)
        m_Model.ClearSelection();
      else
        m_Model.SelectAll();
      PushSelectionToBrushTool();
      break;
    case 'g':
      BeginModal(plUvGizmoHandle::MoveFree);
      break;
    case 's':
      BeginModal(plUvGizmoHandle::ScaleUniform);
      break;
    default:
      bHandled = false;
      break;
  }

  if (bHandled)
  {
    e.m_bHandled = true;
    m_bDrawDirty = m_bTextsDirty = true;
    RequestRedraw();
  }
}

void plModelingUvEditorView::BeginModal(plUvGizmoHandle::Enum handle)
{
  if (!m_Model.HasSelection())
  {
    SetStatus("Select something first.");
    return;
  }

  m_Model.BeginDrag(handle, m_View.ToUV(m_vPointer));
  BeginPreview(handle == plUvGizmoHandle::ScaleUniform ? "Scale UVs" : "Move UVs");
  m_Gesture = Gesture::Modal;
  m_Readout = plUvDragReadout();
  SetStatus("Click or Enter keeps it, a right click or Escape takes it back.");
}

void plModelingUvEditorView::UpdateDrag(const plVec2& vSurface, plUInt8 uiModifiers)
{
  plUvDragModifiers modifiers;
  modifiers.m_bSnap = (uiModifiers & plEditorUiPointerEvent::Control) != 0;
  modifiers.m_bFine = (uiModifiers & plEditorUiPointerEvent::Shift) != 0;

  m_Readout = m_Model.UpdateDrag(m_View.ToUV(vSurface), modifiers, m_uiResolution, plAngle::MakeFromDegree(15.0f));
  m_bPreviewDirty = true;
  WritePreview();

  m_bDrawDirty = m_bTextsDirty = true;
  RequestRedraw();
}

void plModelingUvEditorView::FinishDrag(bool bCommit)
{
  if (bCommit)
  {
    const bool bChanged = m_Model.EndDrag();
    EndPreview(bChanged);
  }
  else
  {
    m_Model.CancelDrag();
    EndPreview(false);
  }

  if (m_Gesture == Gesture::Modal)
    SetStatus({});

  m_Gesture = Gesture::None;
  m_Readout = plUvDragReadout();
  m_bDrawDirty = m_bTextsDirty = true;
  RequestRedraw();
}

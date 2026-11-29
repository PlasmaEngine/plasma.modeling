#pragma once

#include <EditorPluginModeling/Brush/ModelingPanelContent.h>
#include <EditorPluginModeling/EditorPluginModelingDLL.h>
#include <EditorUi/Content.h>
#include <Foundation/Types/Delegate.h>

class plModelingPanel;
class plBrushToolContext;
class plUiElement;
class plUiButton;
struct plMsgUiEvent;

/// \brief The modeling overlay in a view's top-left corner, drawn by the engine UI.
///
/// Row one holds the Object, Vertex, Edge and Face chips with their keys, CSG / Mesh in Face mode, Snap, Pivot edit
/// while it is on, and Done. Row two holds the chips of the sections the mode offers, Health when there are issues and a
/// chip that hides the row. Under them are the info line with live measurements and the plate of the open section: an
/// icon grid (Draw, Select, Edit, CSG, Pivot), the texture settings of the selected faces, the output buttons or the
/// health issues. Rows wrap whole groups to the view's width; a plate taller than the view scrolls.
///
/// It shows the state its plModelingPanel holds and calls the panel for everything it does, so buttons enable by mode
/// and selection exactly as the panel decides. The overlay takes no keys, except while a texture field is edited: then
/// it asks for them (m_OnHoldKeys) and gives them back on Enter or when the field loses focus. A number field commits
/// on Enter or when focus leaves it, one undo step per committed edit.
class PL_EDITORPLUGINMODELING_DLL plEngineModelingView : public plEditorUiContent
{
public:
  plEngineModelingView(plModelingPanel* pPanel, plBrushToolContext* pContext);
  ~plEngineModelingView() override;

  /// The panel's state changed: the overlay is rebuilt on its next update.
  void Invalidate() { m_bRebuild = true; }

  /// The scene's panel is gone; the overlay shows nothing until its tool goes too.
  void DetachPanel();

  /// Only the mode row (a view of a quad layout that is not the active one).
  void SetCompact(bool bCompact);

  /// The room the overlay has in the view, in logical units.
  void SetAvailableSize(const plVec2& vSize);

  /// Called after each rebuild with the overlay's size and the rects it covers (its plates).
  plDelegate<void(const plVec2& vSize, plArrayPtr<const plRectFloat> coverRects)> m_OnLayout;

  /// Called when the overlay wants the keys (a texture field is edited) or gives them back.
  plDelegate<void(bool bHold)> m_OnHoldKeys;

protected:
  void OnUiUpdate() override;
  void OnUiEvent(const plMsgUiEvent& event) override;

private:
  struct Chip;

  void BuildDocument();

  // rows
  void GatherModeChips(plDynamicArray<Chip>& out_chips) const;
  void GatherSectionChips(plDynamicArray<Chip>& out_chips) const;
  float BuildChipRows(plUiElement* pRoot, plArrayPtr<const Chip> chips, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth);
  float BuildInfo(plUiElement* pRoot, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth);
  float BuildPlate(plUiElement* pRoot, float y, plDynamicArray<plRectFloat>& inout_cover, float& inout_fWidth);

  // plate content
  float BuildSection(plUiElement* pSection, plModelingPanelContent::Section section, float y);
  float BuildShapeGrid(plUiElement* pSection, float y);
  float BuildCommandGrid(plUiElement* pSection, plUInt32 uiGroup, float y);
  float BuildSelectToggles(plUiElement* pSection, float y);
  float BuildTexture(plUiElement* pSection, float y);
  float BuildTextureEmpty(plUiElement* pSection, float y);
  float BuildOutput(plUiElement* pSection, float y);
  float BuildHealth(plUiElement* pSection, float y);

  /// Wrapped dim lines; returns their height.
  float BuildHint(plUiElement* pParent, plStringView sText, float x, float y, float fWidth);

  /// A check box and its label as one button; returns its height.
  float BuildCheckBox(plUiElement* pParent, plStringView sName, plStringView sLabel, bool bChecked, float x, float y, float fWidth);

  /// A 32 x 28 icon button of a grid, dimmed and inert while disabled, the accent icon on a plate while checked.
  plUiButton* BuildGridButton(plUiElement* pParent, plStringView sName, plStringView sIcon, plStringView sTooltip, float x, float y, bool bEnabled, bool bChecked);

  plInt32 GetMode() const;
  plModelingPanelContent::Section GetOpenSection() const;

  void OpenAlignmentMenu();
  void CommitTextureField(plUInt32 uiField);
  void CommitFocusedFieldOnFocusChange();
  void ToggleHardEdges();

  plModelingPanel* m_pPanel = nullptr;
  plBrushToolContext* m_pContext = nullptr;
  plVec2 m_vAvailable = plVec2(4096.0f);
  plVec2 m_vBuiltAvailable = plVec2(-1.0f);
  plString m_sBuiltInfo;
  bool m_bCompact = false;
  bool m_bHoldsKeys = false;
  bool m_bReleasingKeys = false; ///< Enter gave the keys back; the field keeps its focus until the view takes it
  plInt32 m_iFocusedField = -1;  ///< the texture field being edited; it commits when focus leaves it
  float m_fContentWidth = 0.0f;  ///< the plate's inner width
  bool m_bRebuild = true;
};

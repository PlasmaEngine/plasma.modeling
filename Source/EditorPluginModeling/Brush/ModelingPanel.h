#pragma once

#include <EditorFramework/Preferences/Preferences.h>
#include <EditorPluginModeling/Brush/BrushActions.h>
#include <EditorPluginModeling/Brush/BrushDocumentFixup.h>
#include <EditorPluginModeling/Brush/ModelingPanelContent.h>
#include <EditorPluginModeling/EditorPluginModelingDLL.h>
#include <EditorUi/Runtime.h>
#include <Foundation/Types/UniquePtr.h>
#include <ModelingPlugin/Modeling/BrushFaceAttributes.h>
#include <ToolsFoundation/Document/DocumentManager.h>

#include <functional>

class plDocument;
class plDocumentObject;
class plEngineModelingView;
class plEngineModelingHealthChip;
class plBrushToolContext;

struct plGameObjectEvent;
struct plBrushModeEvent;
struct plBrushSelectionEvent;
struct plDocumentObjectStructureEvent;
struct plDocumentObjectPropertyEvent;
struct plSelectionManagerEvent;

/// \brief The texture settings of the selected faces, as the Texture section shows and edits them.
struct plModelingTextureSettings
{
  bool m_bWorldAligned = true;
  double m_fTileU = 1.0;
  double m_fTileV = 1.0;
  double m_fOffsetU = 0.0;
  double m_fOffsetV = 0.0;
  double m_fRotation = 0.0; ///< degrees
  bool m_bHardEdges = false;
};

/// \brief A problem the Health section lists for one of the scene's brushes, with its fix when there is one.
struct plModelingHealthIssue
{
  plString m_sText;
  plUuid m_BrushObject; ///< the brush's game object, which a click on the issue selects
  plUuid m_Brush;       ///< the brush component the fix works on
  plString m_sFix;      ///< the fix button's label; empty when there is no fix
  std::function<plStatus(const plDocumentObject*)> m_Fix;
};

/// \brief What the modeling overlay remembers between sessions: the section open in each sub-mode and whether the
/// section row shows.
class PL_EDITORPLUGINMODELING_DLL plModelingOverlayPreferences : public plPreferences
{
  PL_ADD_DYNAMIC_REFLECTION(plModelingOverlayPreferences, plPreferences);

public:
  plModelingOverlayPreferences();

  /// The section open in a sub-mode (plModelingPanelContent::Section), or -1 while its plate is closed.
  plInt32 GetOpenSection(plInt32 iMode) const;
  void SetOpenSection(plInt32 iMode, plInt32 iSection);

  bool GetSectionsShown() const { return m_bSectionsShown; }
  void SetSectionsShown(bool bShown);

private:
  plInt32 m_iObjectSection = 0;
  plInt32 m_iVertexSection = 2;
  plInt32 m_iEdgeSection = 2;
  plInt32 m_iFaceSection = 2;
  bool m_bSectionsShown = true;
};

/// \brief The modeling state of one scene: modes, enabled commands, texture settings and health issues, and what the
/// overlay's buttons do. Every button runs the same modeling command as its key.
///
/// The overlays of the scene's views (plEngineModelingView) show this state; one panel serves all of them. While the
/// Brush tool is off, the views show a health chip instead when the scene's brushes have problems.
class PL_EDITORPLUGINMODELING_DLL plModelingPanel
{
  PL_DISALLOW_COPY_AND_ASSIGN(plModelingPanel);

public:
  plModelingPanel(plDocument* pDocument);
  ~plModelingPanel();

  /// \brief Unhooks from the document. Called when the document starts closing.
  void DetachFromDocument();

  /// \brief An overlay that shows the panel's state; it is rebuilt when the state changes.
  void AddView(plEngineModelingView* pView);
  void RemoveView(plEngineModelingView* pView);

  // What the sections show

  /// The scene, or nullptr once the panel is detached.
  plDocument* GetSceneDocument() const { return m_pDocument; }
  plBrushToolContext* GetBrushContext() const;

  /// The sub-mode the mode chips mark (plBrushSubMode), -1 while the Brush tool is inactive.
  plInt32 GetCheckedMode() const { return m_iCheckedMode; }

  /// The shape the Draw palette has armed (plBrushShape), -1 for none.
  plInt32 GetArmedShape() const { return m_iArmedShape; }

  bool IsCommandEnabled(plModelingCommand::Enum cmd) const { return m_CommandEnabled[cmd]; }
  bool IsPivotEditActive() const { return m_bPivotEditActive; }
  bool GetSelectThrough() const { return m_bSelectThrough; }
  bool GetShowHiddenHandles() const { return m_bShowHiddenHandles; }
  plInt32 GetFaceGranularity() const { return m_iFaceGranularity; }

  /// Face mode with faces selected: the Texture section shows and edits their settings.
  bool HasTextureSelection() const { return m_bTextureAvailable; }
  const plModelingTextureSettings& GetTextureSettings() const { return m_TextureSettings; }

  /// The line under the texture settings, or the text shown instead of them.
  const plString& GetTextureInfo() const { return m_sTextureInfo; }

  const plDynamicArray<plModelingHealthIssue>& GetHealthIssues() const { return m_HealthIssues; }

  /// The section whose plate is open in a sub-mode, or Section::Count while it is closed.
  plModelingPanelContent::Section GetOpenSection(plInt32 iMode) const;

  /// Whether the section row shows, or only the mode row.
  bool GetSectionsShown() const;

  // What the sections do

  void PickMode(plInt32 iMode);
  void PickShape(plInt32 iShape);
  void RunCommand(plModelingCommand::Enum cmd);
  void SetFaceGranularity(plInt32 iGranularity);
  void SetSelectThrough(bool bEnable);
  void SetShowHiddenHandles(bool bEnable);
  void SetSnapToGrid(bool bEnable);

  /// \brief Opens a section's plate in a sub-mode, or closes it when it is open (a click on its chip).
  void ToggleSection(plInt32 iMode, plModelingPanelContent::Section section);
  void SetSectionsShown(bool bShown);

  /// \brief Turns the Brush tool on with the Health plate open (the health chip's click).
  void OpenHealth();

  /// \brief Leaves the Brush tool (the Done chip).
  void LeaveTool();

  /// \brief Gives the selected faces these settings, as one "Edit Face Texturing" undo step.
  void ApplyTextureSettings(const plModelingTextureSettings& settings);
  void Justify(char cMode);
  void SampleFace();
  void ApplySample();
  void ResetTexture();

  /// \brief Runs an Output button (plModelingPanelContent::GetOutputs) and shows its result in the status bar for 8 s.
  void RunOutput(plUInt32 uiIndex);

  /// \brief Selects the game object of the brush an issue is about.
  void SelectHealthIssue(plUInt32 uiIndex);
  void FixHealthIssue(plUInt32 uiIndex);

private:
  void OnRefreshHealth();

  // state
  void GameObjectEventHandler(const plGameObjectEvent& e);
  void BrushModeEventHandler(const plBrushModeEvent& e);
  void BrushSelectionEventHandler(const plBrushSelectionEvent& e);
  void SnapToGridEventHandler(bool bSnap);
  void StructureEventHandler(const plDocumentObjectStructureEvent& e);
  void PropertyEventHandler(const plDocumentObjectPropertyEvent& e);
  void SelectionEventHandler(const plSelectionManagerEvent& e);
  void UncheckAllButtons();
  void SetCheckedMode(int iMode); ///< -1 = none (tool inactive)
  void SyncToggles(const plBrushToolContext* pContext);
  void UpdateEnabledState();
  void UpdateTextureFields();
  void ScheduleHealthRefresh();
  void CollectHealthIssues();

  /// The views show a health chip while the Brush tool is off and there are issues.
  void UpdateHealthChips();

  /// The overlays redraw from the panel's state.
  void InvalidateView();

  // texture helpers
  bool GetFaceSelection(const plDocumentObject*& out_pBrush, plHashSet<plUInt32>& out_faceIds) const;

  plDocument* m_pDocument = nullptr;
  plUniquePtr<plBrushDocumentFixup> m_pFixup;
  plHybridArray<plEngineModelingView*, 4> m_Views; ///< the overlays that show the panel, one per view

  plInt32 m_iCheckedMode = -1;
  plInt32 m_iArmedShape = -1;
  bool m_CommandEnabled[plModelingCommand::Count] = {};
  bool m_bPivotEditActive = false;
  bool m_bSelectThrough = false;
  bool m_bShowHiddenHandles = false;
  plInt32 m_iFaceGranularity = 0; ///< plBrushFaceGranularity::Surface, the tool's default

  bool m_bTextureAvailable = false;
  plModelingTextureSettings m_TextureSettings;
  plString m_sTextureInfo;

  bool m_bHasSample = false;
  plBrushFaceAttributes m_Sample;
  plString m_sSampleMaterial;

  plDynamicArray<plModelingHealthIssue> m_HealthIssues;
  plHybridArray<plUniquePtr<plEngineModelingHealthChip>, 4> m_HealthChips;
  plEditorUiTimerGroup m_Timers; ///< the health refresh, 400 ms after the last change, and the health chip poll
  plUInt32 m_uiHealthTimer = 0;
};

/// \brief Gives every scene a modeling panel while it is open; the overlays of its views find it with GetPanel.
class PL_EDITORPLUGINMODELING_DLL plModelingPanelManager
{
public:
  static void Startup();
  static void Shutdown();

  /// The panel of a scene, or nullptr for other documents.
  static plModelingPanel* GetPanel(const plDocument* pDocument);

private:
  static void DocumentManagerEventHandler(const plDocumentManager::Event& e);
  static void AddPanel(plDocument* pDocument);
};

#pragma once

#include <EditorEngineProcessFramework/SceneExport/SceneExportModifier.h>
#include <EnginePluginModeling/EnginePluginModelingDLL.h>

/// \brief Preflights persistent scene geometry before replacing eligible live brushes with evaluated
/// meshes. Compatible static siblings may share one initialized brush. Invalid results keep their live
/// inputs. Streamed batches use the engine's repeatable modifier list. Play-in-editor keeps live brushes.
class PL_ENGINEPLUGINMODELING_DLL plSceneExportModifier_BakeBrushes : public plSceneExportModifier
{
  PL_ADD_DYNAMIC_REFLECTION(plSceneExportModifier_BakeBrushes, plSceneExportModifier);

public:
  virtual void ModifyWorld(plWorld& ref_world, plStringView sDocumentType, const plUuid& documentGuid, bool bForExport) override;
};

#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <Core/Graphics/Geometry.h>
#include <EditorFramework/Assets/AssetCurator.h>
#include <EditorFramework/Document/GameObjectDocument.h>
#include <EditorPluginModeling/Brush/BrushCommands.h>
#include <EditorPluginModeling/Brush/BrushExport.h>
#include <EditorPluginModeling/Brush/BrushExportTransaction.h>
#include <EditorPluginModeling/Brush/BrushPicking.h>
#include <Foundation/IO/FileSystem/DeferredFileWriter.h>
#include <Foundation/IO/OSFile.h>
#include <Foundation/Types/ScopeExit.h>
#include <ModelImporter2/Importer/Importer.h>
#include <ModelImporter2/ModelImporter.h>
#include <ModelingPlugin/Modeling/BrushObjWriter.h>
#include <ModelingPlugin/Modeling/MeshOps.h>
#include <ModelingPlugin/Modeling/MeshUV.h>
#include <RendererCore/Declarations.h>
#include <RendererCore/Meshes/MeshResourceDescriptor.h>
#include <ToolsFoundation/Command/TreeCommands.h>
#include <ToolsFoundation/CommandHistory/CommandHistory.h>
#include <ToolsFoundation/Object/ObjectCommandAccessor.h>
#include <ToolsFoundation/Project/ToolsProject.h>

namespace
{
  // Data/Base/Materials/Common/Pattern.plMaterialAsset — what an empty brush material slot renders with
  const char* s_szDefaultBrushMaterial = "{ 1c47ee4c-0379-4280-85f5-b8cda61941d2 }";

  plString MaterialGuidOf(const plDocumentObject* pBrush, plUInt32 uiSlot)
  {
    const auto& acc = pBrush->GetTypeAccessor();

    if (static_cast<plInt32>(uiSlot) < acc.GetCount("Materials"))
    {
      const plString sGuid = acc.GetValue("Materials", uiSlot).ConvertTo<plString>();
      if (!sGuid.IsEmpty())
        return sGuid;
    }

    return s_szDefaultBrushMaterial;
  }

  plString MaterialNameOf(plStringView sGuid)
  {
    plUuid guid;
    if (plConversionUtils::TryConvertStringToUuid(sGuid, guid))
    {
      if (auto pAsset = plAssetCurator::GetSingleton()->GetSubAsset(guid))
      {
        plStringBuilder sName = pAsset->GetName();
        sName.ReplaceAll(" ", "_");
        return sName;
      }
    }

    return "Material";
  }

  plString SanitizeFileName(plStringView sName)
  {
    plStringBuilder s = sName;
    for (const char* szBad : {" ", "/", "\\", ":", "*", "?", "\"", "<", ">", "|"})
      s.ReplaceAll(szBad, "_");
    return s.IsEmpty() ? plString("Brush") : plString(s);
  }

  /// The brush as rendered, turned into triangles: smoothing and projected UVs exactly as the engine does.
  struct RenderedBrush
  {
    plGeometry m_Geometry;
    plDynamicArray<plBrushSubMeshRange> m_Ranges;
    const plDocumentObject* m_pBrush = nullptr;
  };

  plResult BuildRendered(const plDocumentObject* pBrush, RenderedBrush& out_rendered)
  {
    plEditableMesh mesh;
    plDynamicArray<plUInt32> refused;
    if (!plBrushObjWriter::CanExport(plBrushPicking::GetComponentGlobalTransform(pBrush)) ||
        plBrushPicking::BuildEvaluatedMeshFromObject(pBrush, mesh, &refused).Failed() || !refused.IsEmpty() || !mesh.IsStructurallyValid())
      return PL_FAILURE;

    const auto& acc = pBrush->GetTypeAccessor();
    const plAngle smoothing = acc.GetValue("SmoothingAngle").ConvertTo<plAngle>();
    const bool bTextureLock = acc.GetValue("TextureLock").ConvertTo<bool>();
    const plTransform global = plBrushPicking::GetComponentGlobalTransform(pBrush);

    out_rendered.m_pBrush = pBrush;
    mesh.BuildRenderGeometry(out_rendered.m_Geometry, out_rendered.m_Ranges, smoothing, bTextureLock ? nullptr : &global);
    return PL_SUCCESS;
  }

  /// Writes OBJ + MTL. Each brush's vertices go through its transform (identity keeps its own space).
  plStatus WriteObj(plStringView sObjPath, plArrayPtr<RenderedBrush> brushes, bool bWorldSpace, plDynamicArray<plString>* out_pMaterialOrder)
  {
    plStringBuilder sMtlPath = sObjPath;
    sMtlPath.ChangeFileExtension("mtl");

    if (sMtlPath.IsEqual_NoCase(sObjPath))
      return plStatus("The OBJ and MTL paths must differ.");

    plStringBuilder sMtlFileName = sMtlPath.GetFileNameAndExtension();

    // every distinct material, in first-use order; face groups follow this order
    plDynamicArray<plString> materials;
    plDynamicArray<plString> materialNames;

    plDynamicArray<plString> names;
    plDynamicArray<plDynamicArray<plUInt32>> rangeMaterials;
    names.SetCount(brushes.GetCount());
    rangeMaterials.SetCount(brushes.GetCount());

    plDynamicArray<plBrushObjMesh> meshes;

    for (plUInt32 b = 0; b < brushes.GetCount(); ++b)
    {
      const RenderedBrush& rendered = brushes[b];

      plStringBuilder sName = rendered.m_pBrush->GetParent()->GetTypeAccessor().GetValue("Name").ConvertTo<plString>();
      names[b] = SanitizeFileName(sName.IsEmpty() ? plStringView("Brush") : sName.GetView());

      for (const plBrushSubMeshRange& range : rendered.m_Ranges)
      {
        const plString sMaterial = MaterialGuidOf(rendered.m_pBrush, range.m_uiMaterialSlot);

        plUInt32 uiMaterial = materials.IndexOf(sMaterial);
        if (uiMaterial == plInvalidIndex)
        {
          uiMaterial = materials.GetCount();
          materials.PushBack(sMaterial);
          materialNames.PushBack(MaterialNameOf(sMaterial));
        }

        rangeMaterials[b].PushBack(uiMaterial);
      }

      plBrushObjMesh& mesh = meshes.ExpandAndGetRef();
      mesh.m_sName = names[b];
      mesh.m_pGeometry = &rendered.m_Geometry;
      mesh.m_Ranges = rendered.m_Ranges;
      mesh.m_Transform = bWorldSpace ? plBrushPicking::GetComponentGlobalTransform(rendered.m_pBrush) : plTransform::MakeIdentity();
      mesh.m_RangeMaterials = rangeMaterials[b];
    }

    plStringBuilder obj;
    plBrushObjWriter::Write(meshes, materialNames, sMtlFileName, obj);

    if (obj.IsEmpty())
      return plStatus("Could not generate brush geometry.");

    plStringBuilder mtl;
    mtl.Append("# Written by the Plasma modeling package. Each material names its Plasma material asset.\n");

    for (plUInt32 i = 0; i < materials.GetCount(); ++i)
    {
      mtl.AppendFormat("newmtl m{}_{}\n", i, materialNames[i]);
      mtl.AppendFormat("# plasma-material {}\n", materials[i]);
      mtl.Append("Kd 0.8 0.8 0.8\nKs 0 0 0\nd 1\nillum 1\n\n");
    }

    for (const auto& file : {std::make_pair(plStringView(sObjPath), &obj), std::make_pair(sMtlPath.GetView(), &mtl)})
    {
      plDeferredFileWriter writer;
      writer.SetOutput(file.first);
      if (writer.WriteBytes(file.second->GetData(), file.second->GetElementCount()).Failed())
      {
        writer.Discard();
        return plStatus(plFmt("Could not buffer '{}'.", file.first));
      }

      if (writer.CloseAtomically().Failed())
        return plStatus(plFmt("Could not write '{}'.", file.first));
    }

    if (out_pMaterialOrder)
      *out_pMaterialOrder = materials;

    return plStatus(PL_SUCCESS);
  }

  plString GetSceneName(const plDocument* pDocument)
  {
    plStringBuilder s = plStringView(pDocument->GetDocumentPath()).GetFileName();
    return s;
  }

  plStatus SetProperty(plCommandHistory* pHistory, const plUuid& object, plStringView sProperty, const plVariant& value)
  {
    plSetObjectPropertyCommand cmd;
    cmd.m_Object = object;
    cmd.m_sProperty = sProperty;
    cmd.m_NewValue = value;
    return pHistory->AddCommand(cmd);
  }

  plUuid AddComponent(plCommandHistory* pHistory, const plUuid& owner, plStringView sType)
  {
    const plUuid guid = plUuid::MakeUuid();

    plAddObjectCommand cmd;
    cmd.m_NewObjectGuid = guid;
    cmd.m_pType = plRTTI::FindTypeByName(sType);
    cmd.m_sParentProperty = "Components";
    cmd.m_Parent = owner;
    cmd.m_Index = -1;

    if (cmd.m_pType == nullptr || pHistory->AddCommand(cmd).Failed())
      return plUuid();

    return guid;
  }

  plStatus RemoveComponent(plCommandHistory* pHistory, const plUuid& component)
  {
    plRemoveObjectCommand cmd;
    cmd.m_Object = component;
    return pHistory->AddCommand(cmd);
  }

  /// A success that carries a message for the status bar.
  plStatus Done(const plFormatString& message)
  {
    plStringBuilder sText;
    return plStatus(PL_SUCCESS, message.GetText(sText));
  }

  plDocument* FindOpenDocument(plStringView sPath)
  {
    for (plDocumentManager* pManager : plDocumentManager::GetAllDocumentManagers())
    {
      if (plDocument* pDoc = pManager->GetDocumentByPath(sPath))
        return pDoc;
    }

    return nullptr;
  }
} // namespace

plStatus plBrushExport::ExportObj(plDocument* pDocument, plArrayPtr<const plDocumentObject* const> brushes, plStringView sPath, plString* out_pWrittenFile)
{
  if (brushes.IsEmpty())
    return plStatus("Export: select the brushes to export.");

  plDynamicArray<RenderedBrush> rendered;
  for (const plDocumentObject* pBrush : brushes)
  {
    if (pBrush->GetTypeAccessor().GetValue("Subtractive").ConvertTo<bool>())
      continue;
    if (BuildRendered(pBrush, rendered.ExpandAndGetRef()).Failed())
      return plStatus("Export failed. Check brush data, cutter validity and nonzero scale.");
    if (rendered.PeekBack().m_Ranges.IsEmpty())
      rendered.PopBack();
  }
  if (rendered.IsEmpty())
    return plStatus("Select at least one additive brush with visible geometry.");

  plStringBuilder sFile = sPath;
  if (sFile.IsEmpty())
  {
    sFile = pDocument->GetDocumentPath();
    sFile.ChangeFileNameAndExtension("");
    sFile.AppendPath(GetSceneName(pDocument));
    sFile.Append("_Brushes.obj");
  }

  plStatus status = WriteObj(sFile, rendered, true, nullptr);

  if (status.Succeeded())
  {
    if (out_pWrittenFile)
      *out_pWrittenFile = sFile;

    plLog::Success("Exported {} brush(es) to '{}'.", rendered.GetCount(), sFile);
    return Done(plFmt("Exported {} brush(es) to {}. Skipped {} cutters or empty brushes.", rendered.GetCount(), sFile, brushes.GetCount() - rendered.GetCount()));
  }

  return status;
}

plStatus plBrushExport::BakeToMeshAsset(plDocument* pDocument, plArrayPtr<const plDocumentObject* const> brushes, bool bReplace)
{
  if (brushes.IsEmpty())
    return plStatus("Bake: select the brushes to bake.");

  struct Baked
  {
    plUuid m_BrushGuid;
    plUuid m_OwnerGuid;
    plUuid m_AssetGuid;
  };

  plDynamicArray<Baked> baked;

  // Opening and transforming assets can dispatch editor callbacks. Resolve the selection again by ID.
  plDynamicArray<plUuid> selected;
  for (const plDocumentObject* pBrush : brushes)
    selected.PushBack(pBrush->GetGuid());

  plStringBuilder sDir = plToolsProject::GetSingleton()->GetProjectDirectory();
  sDir.AppendPath("Blockout");

  if (plOSFile::CreateDirectoryStructure(sDir).Failed())
    return plStatus(plFmt("Bake: could not create '{}'.", sDir));

  for (const plUuid& brushGuid : selected)
  {
    const plDocumentObject* pBrush = pDocument->GetObjectManager()->GetObject(brushGuid);
    if (pBrush == nullptr || pBrush->GetParent() == nullptr || !plBrushPicking::IsBrushComponent(pBrush))
      return plStatus("Bake stopped because the selection changed.");
    if (pBrush->GetTypeAccessor().GetValue("Subtractive").ConvertTo<bool>())
      continue;

    const plUuid ownerGuid = pBrush->GetParent()->GetGuid();
    RenderedBrush rendered;
    if (BuildRendered(pBrush, rendered).Failed())
      return plStatus("Bake failed. Check brush data, cutter validity and nonzero scale.");

    if (rendered.m_Ranges.IsEmpty())
      continue;

    // a unique file per brush
    const plString sObjectName = pBrush->GetParent()->GetTypeAccessor().GetValue("Name").ConvertTo<plString>();
    plStringBuilder sBase = GetSceneName(pDocument);
    sBase.Append("_", SanitizeFileName(sObjectName));

    plStringBuilder sObjPath, sAssetPath;
    for (plUInt32 uiSuffix = 0;; ++uiSuffix)
    {
      sObjPath = sDir;
      sObjPath.AppendPath(sBase);
      if (uiSuffix > 0)
        sObjPath.AppendFormat("_{}", uiSuffix);

      sAssetPath = sObjPath;
      sObjPath.Append(".obj");
      sAssetPath.Append(".plMeshAsset");

      plStringBuilder sMtlPath = sObjPath;
      sMtlPath.ChangeFileExtension("mtl");
      if (!plOSFile::ExistsFile(sObjPath) && !plOSFile::ExistsFile(sMtlPath) && !plOSFile::ExistsFile(sAssetPath))
        break;
    }

    plStringBuilder sRelativeObj = sObjPath;
    if (!plEditorApp::GetSingleton()->MakePathDataDirectoryRelative(sRelativeObj))
      return plStatus(plFmt("Bake failed. '{}' is outside the project data directories.", sObjPath));

    plDynamicArray<plString> materialOrder;
    PL_SUCCEED_OR_RETURN(WriteObj(sObjPath, plArrayPtr<RenderedBrush>(&rendered, 1), false, &materialOrder));

    plAssetCurator* pCurator = plAssetCurator::GetSingleton();
    pCurator->NotifyOfFileChange(sObjPath);
    plStringBuilder sMaterialPath = sObjPath;
    sMaterialPath.ChangeFileExtension("mtl");
    pCurator->NotifyOfFileChange(sMaterialPath);

    plUuid assetGuid;
    {
      plDocument* pAssetDoc = plEditorApp::GetSingleton()->CreateDocument(sAssetPath, plDocumentFlags::None);
      if (pAssetDoc == nullptr)
        return plStatus(plFmt("Could not create '{}'.", sAssetPath));
      PL_SCOPE_EXIT(pAssetDoc->GetDocumentManager()->CloseDocument(pAssetDoc));

      const auto& children = pAssetDoc->GetObjectManager()->GetRootObject()->GetChildren();
      const plRTTI* pSlotType = plRTTI::FindTypeByName("plMaterialResourceSlot");
      if (children.IsEmpty() || pSlotType == nullptr)
        return plStatus("The mesh asset is missing properties or its material slot type.");
      const plDocumentObject* pPropObj = children[0];

      plObjectCommandAccessor ca(pAssetDoc->GetCommandHistory());
      plBrushExportTransaction init(ca, "Init Values");
      PL_SUCCEED_OR_RETURN(ca.SetValueByName(pPropObj, "MeshFile", plString(sRelativeObj)));
      PL_SUCCEED_OR_RETURN(ca.SetValueByName(pPropObj, "ImportMaterials", false));

      for (plUInt32 i = 0; i < materialOrder.GetCount(); ++i)
      {
        plUuid slotGuid = plUuid::MakeUuid();
        PL_SUCCEED_OR_RETURN(ca.AddObjectByName(pPropObj, "Materials", i, pSlotType, slotGuid));

        const plDocumentObject* pSlot = ca.GetObject(slotGuid);
        if (pSlot == nullptr)
          return plStatus("The mesh asset material slot could not be resolved.");
        plStringBuilder sLabel;
        sLabel.SetFormat("m{}_{}", i, MaterialNameOf(materialOrder[i]));
        PL_SUCCEED_OR_RETURN(ca.SetValueByName(pSlot, "Label", plString(sLabel)));
        PL_SUCCEED_OR_RETURN(ca.SetValueByName(pSlot, "Resource", materialOrder[i]));
      }

      init.Commit();
      assetGuid = pAssetDoc->GetGuid();
      PL_SUCCEED_OR_RETURN(pAssetDoc->SaveDocument(true));
    }

    pCurator->NotifyOfFileChange(sAssetPath);
    const auto result = pCurator->TransformAsset(assetGuid, plTransformFlags::TriggeredManually | plTransformFlags::ForceTransform);
    if (!result.Succeeded())
      return plStatus(plFmt("Could not transform '{}'. {} Source brushes are unchanged.", sAssetPath, result.m_sMessage));

    Baked& b = baked.ExpandAndGetRef();
    b.m_BrushGuid = brushGuid;
    b.m_OwnerGuid = ownerGuid;
    b.m_AssetGuid = assetGuid;

    plLog::Success("Baked '{}' to '{}'.", sObjectName, sAssetPath);
  }

  if (baked.IsEmpty())
    return plStatus("Select at least one additive brush with visible geometry.");

  if (bReplace)
  {
    plCommandHistory* pHistory = pDocument->GetCommandHistory();
    plBrushExportTransaction replace(*pHistory, "Replace Brushes With Meshes");

    for (const Baked& b : baked)
    {
      const plDocumentObject* pBrush = pDocument->GetObjectManager()->GetObject(b.m_BrushGuid);
      if (pBrush == nullptr || pBrush->GetParent() == nullptr || pBrush->GetParent()->GetGuid() != b.m_OwnerGuid ||
          !plBrushPicking::IsBrushComponent(pBrush) || pBrush->GetTypeAccessor().GetValue("Subtractive").ConvertTo<bool>())
        return plStatus("The brush changed while baking. Replacement cancelled.");

      const plUuid meshComp = AddComponent(pHistory, b.m_OwnerGuid, "plMeshComponent");
      if (!meshComp.IsValid())
        return plStatus("Could not add a mesh component. Replacement cancelled.");

      plStringBuilder sGuid;
      plConversionUtils::ToString(b.m_AssetGuid, sGuid);
      PL_SUCCEED_OR_RETURN(SetProperty(pHistory, meshComp, "Mesh", plString(sGuid)));
      for (const char* szProperty : {"Active", "Color", "CustomData"})
        PL_SUCCEED_OR_RETURN(SetProperty(pHistory, meshComp, szProperty, pBrush->GetTypeAccessor().GetValue(szProperty)));

      PL_SUCCEED_OR_RETURN(RemoveComponent(pHistory, b.m_BrushGuid));
    }

    replace.Commit();
  }

  return Done(plFmt("Baked {} brush(es) under Blockout/. Skipped {} cutters or empty brushes.{}", baked.GetCount(), selected.GetCount() - baked.GetCount(),
    bReplace ? " Check collision, navigation and occlusion on the new meshes." : ""));
}

plStatus plBrushExport::ConvertGreyBoxes(plDocument* pDocument)
{
  // every Grey Boxing component in the scene
  plDynamicArray<const plDocumentObject*> greyBoxes;
  {
    plDynamicArray<const plDocumentObject*> stack;
    stack.PushBack(pDocument->GetObjectManager()->GetRootObject());

    while (!stack.IsEmpty())
    {
      const plDocumentObject* pCurrent = stack.PeekBack();
      stack.PopBack();

      for (const plDocumentObject* pChild : pCurrent->GetChildren())
      {
        if (pChild->GetTypeAccessor().GetType()->GetTypeName() == "plGreyBoxComponent")
          greyBoxes.PushBack(pChild);

        stack.PushBack(pChild);
      }
    }
  }

  if (greyBoxes.IsEmpty())
    return plStatus(PL_SUCCESS, "No Grey Boxing objects in this scene.");

  plCommandHistory* pHistory = pDocument->GetCommandHistory();
  plBrushExportTransaction convert(*pHistory, "Convert Grey Boxing To Brushes");

  plUInt32 uiSlopedSkipped = 0;

  for (const plDocumentObject* pGrey : greyBoxes)
  {
    const auto& acc = pGrey->GetTypeAccessor();
    if (acc.GetValue("SlopedTop").ConvertTo<bool>() || acc.GetValue("SlopedBottom").ConvertTo<bool>())
    {
      ++uiSlopedSkipped;
      continue;
    }

    const plUuid brush = AddComponent(pHistory, pGrey->GetParent()->GetGuid(), "plBrushComponent");

    if (!brush.IsValid())
      return plStatus("Could not add a brush. Conversion cancelled.");

    // the shape enums share their order
    PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, "Shape", acc.GetValue("Shape").ConvertTo<plInt64>()));

    for (const char* szProp : {"Active", "SizeNegX", "SizePosX", "SizeNegY", "SizePosY", "SizeNegZ", "SizePosZ", "Detail", "Curvature", "Thickness", "Color", "CustomData",
           "GenerateCollision", "IncludeInNavmesh", "UseAsOccluder"})
    {
      PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, szProp, acc.GetValue(szProp)));
    }

    const plString sMaterial = acc.GetValue("Material").ConvertTo<plString>();
    if (!sMaterial.IsEmpty())
    {
      plInsertObjectPropertyCommand cmd;
      cmd.m_Object = brush;
      cmd.m_sProperty = "Materials";
      cmd.m_Index = 0;
      cmd.m_NewValue = sMaterial;
      PL_SUCCEED_OR_RETURN(pHistory->AddCommand(cmd));
    }

    PL_SUCCEED_OR_RETURN(RemoveComponent(pHistory, pGrey->GetGuid()));
  }

  if (uiSlopedSkipped < greyBoxes.GetCount())
    convert.Commit();

  return Done(plFmt("Converted {} Grey Boxing objects. Left {} sloped objects unchanged.", greyBoxes.GetCount() - uiSlopedSkipped, uiSlopedSkipped));
}

plStatus plBrushExport::ConvertMeshesToBrushes(plDocument* pDocument, plArrayPtr<const plDocumentObject* const> objects)
{
  struct Conversion
  {
    plUuid m_ComponentGuid;
    plUuid m_OwnerGuid;
    plString m_sMeshGuid;
    plDataBuffer m_Blob;
    plDynamicArray<plString> m_Materials;
    plBrushFaceAttributeMap m_FaceData;
  };

  plDynamicArray<Conversion> conversions;

  for (const plDocumentObject* pObject : objects)
  {
    const plDocumentObject* pMeshComp = nullptr;

    for (const plDocumentObject* pChild : pObject->GetChildren())
    {
      if (pChild->GetTypeAccessor().GetType()->GetTypeName() == "plMeshComponent")
      {
        pMeshComp = pChild;
        break;
      }
    }

    if (pMeshComp == nullptr)
      continue;

    const plString sMeshGuid = pMeshComp->GetTypeAccessor().GetValue("Mesh").ConvertTo<plString>();

    plUuid meshGuid;
    if (!plConversionUtils::TryConvertStringToUuid(sMeshGuid, meshGuid))
      continue;

    plStringBuilder sAssetPath;
    {
      auto pAsset = plAssetCurator::GetSingleton()->GetSubAsset(meshGuid);
      if (!pAsset)
        continue;
      sAssetPath = pAsset->m_pAssetInfo->m_Path.GetAbsolutePath();
    }

    // the mesh asset's source file and import settings
    plDocument* pAssetDoc = FindOpenDocument(sAssetPath);
    const bool bWasOpen = pAssetDoc != nullptr;

    if (!bWasOpen)
      pAssetDoc = plEditorApp::GetSingleton()->OpenDocument(sAssetPath, plDocumentFlags::None);

    if (pAssetDoc == nullptr)
      continue;

    PL_SCOPE_EXIT(if (!bWasOpen) pAssetDoc->GetDocumentManager()->CloseDocument(pAssetDoc));
    const auto& children = pAssetDoc->GetObjectManager()->GetRootObject()->GetChildren();
    if (children.IsEmpty())
      continue;
    const plDocumentObject* pProps = children[0];
    const auto& props = pProps->GetTypeAccessor();

    plStringBuilder sMeshFile = props.GetValue("MeshFile").ConvertTo<plString>();
    const auto importTransform = static_cast<plMeshImportTransform::Enum>(props.GetValue("ImportTransform").ConvertTo<plInt32>());
    const auto rightDir = plMeshImportTransform::GetRightDir(importTransform, static_cast<plBasisAxis::Enum>(props.GetValue("RightDir").ConvertTo<plInt32>()));
    const auto upDir = plMeshImportTransform::GetUpDir(importTransform, static_cast<plBasisAxis::Enum>(props.GetValue("UpDir").ConvertTo<plInt32>()));
    const bool bFlip = plMeshImportTransform::GetFlipForward(importTransform, props.GetValue("FlipForwardDir").ConvertTo<bool>());
    const float fScale = plMath::Clamp(props.GetValue("UniformScaling").ConvertTo<float>(), 0.0001f, 10000.0f);

    Conversion& conv = conversions.ExpandAndGetRef();
    conv.m_ComponentGuid = pMeshComp->GetGuid();
    conv.m_OwnerGuid = pObject->GetGuid();
    conv.m_sMeshGuid = sMeshGuid;

    if (props.GetCount("Materials") > static_cast<plInt32>(plBrushImportLimits::MaxMaterials) ||
        pMeshComp->GetTypeAccessor().GetCount("Materials") > static_cast<plInt32>(plBrushImportLimits::MaxMaterials))
      return plStatus("A mesh exceeds the brush limit of 256 material slots. Conversion cancelled.");

    // asset slots, overridden per slot by the component
    for (plInt32 i = 0; i < props.GetCount("Materials"); ++i)
    {
      const plUuid slotGuid = props.GetValue("Materials", i).ConvertTo<plUuid>();
      const plDocumentObject* pSlot = pAssetDoc->GetObjectManager()->GetObject(slotGuid);
      if (pSlot == nullptr)
        return plStatus("A mesh material slot could not be resolved. Conversion cancelled.");
      conv.m_Materials.PushBack(pSlot->GetTypeAccessor().GetValue("Resource").ConvertTo<plString>());
    }

    const auto& compAcc = pMeshComp->GetTypeAccessor();
    for (plInt32 i = 0; i < compAcc.GetCount("Materials"); ++i)
    {
      const plString sOverride = compAcc.GetValue("Materials", i).ConvertTo<plString>();
      if (!sOverride.IsEmpty())
      {
        conv.m_Materials.EnsureCount(i + 1);
        conv.m_Materials[i] = sOverride;
      }
    }

    if (!plEditorApp::GetSingleton()->MakeDataDirectoryRelativePathAbsolute(sMeshFile))
    {
      conversions.PopBack();
      continue;
    }

    plUniquePtr<plModelImporter2::Importer> pImporter = plModelImporter2::RequestImporterForFileType(sMeshFile);
    if (pImporter == nullptr)
    {
      conversions.PopBack();
      continue;
    }

    plMeshResourceDescriptor desc;
    plModelImporter2::ImportOptions opt;
    opt.m_sSourceFile = sMeshFile;
    opt.m_RootTransform = plBasisAxis::CalculateTransformationMatrix(plBasisAxis::GetOrthogonalAxis(rightDir, upDir, !bFlip), rightDir, upDir, fScale);
    opt.m_pMeshOutput = &desc;

    if (pImporter->Import(opt).Failed())
    {
      conversions.PopBack();
      continue;
    }

    // triangles become faces with their imported UVs kept per corner
    const auto& buffer = desc.MeshBufferDesc();
    const bool bHasUV = !buffer.GetTexCoord0Data().IsEmpty();
    const plArrayPtr<const plUInt8> indices = buffer.GetIndexBufferData();
    const bool b32 = buffer.Uses32BitIndices();

    // A triangle import must fit the editable mesh reader and every referenced material must fit a byte.
    if (buffer.GetTopology() != plGALPrimitiveTopology::Triangles || buffer.GetVertexCount() > plBrushImportLimits::MaxElements ||
        buffer.GetPositionData().GetCount() != buffer.GetVertexCount())
      return plStatus("A mesh has unsupported topology or vertex data. Conversion cancelled.");

    plUInt32 uiFaces = 0;
    for (const auto& sub : desc.GetSubMeshes())
    {
      if (!plBrushImportLimits::Fits(sub.m_uiMaterialIndex, sub.m_uiFirstPrimitive, sub.m_uiPrimitiveCount, buffer.GetPrimitiveCount(), uiFaces))
        return plStatus("A submesh exceeds the brush material or geometry limits. Conversion cancelled.");
      uiFaces += sub.m_uiPrimitiveCount;
    }

    auto index = [&](plUInt32 i) -> plUInt32
    {
      if (indices.IsEmpty())
        return i;
      return b32 ? reinterpret_cast<const plUInt32*>(indices.GetPtr())[i] : reinterpret_cast<const plUInt16*>(indices.GetPtr())[i];
    };

    plEditableMesh mesh;
    mesh.BeginShell(false);

    for (plUInt32 v = 0; v < buffer.GetVertexCount(); ++v)
      mesh.AddVertex(buffer.GetPosition(v));

    for (const auto& sub : desc.GetSubMeshes())
    {
      for (plUInt32 t = sub.m_uiFirstPrimitive; t < sub.m_uiFirstPrimitive + sub.m_uiPrimitiveCount; ++t)
      {
        const plUInt32 corners[3] = {index(t * 3 + 0), index(t * 3 + 1), index(t * 3 + 2)};
        for (plUInt32 uiCorner : corners)
        {
          if (uiCorner >= buffer.GetVertexCount())
            return plStatus("A triangle references a missing vertex. Conversion cancelled.");
        }
        const plUInt32 uiFace = mesh.AddFace(plArrayPtr<const plUInt32>(corners), mesh.m_uiNextFaceId, static_cast<plUInt8>(sub.m_uiMaterialIndex));

        if (bHasUV)
        {
          plBrushFace& face = mesh.m_Faces[uiFace];
          face.m_uiFlags |= plBrushFaceFlags::ExplicitUV;
          face.m_CornerUVs.SetCount(3);
          for (plUInt32 k = 0; k < 3; ++k)
            face.m_CornerUVs[k] = buffer.GetTexCoord0(corners[k]);
        }
      }
    }

    // split UV seams share positions again, so the brush edits as one surface
    plMeshOps::WeldByDistance(mesh, 0.0001f);

    if (mesh.m_Faces.IsEmpty() || !mesh.IsStructurallyValid())
      return plStatus("A mesh has no usable brush geometry. Conversion cancelled.");
    mesh.ToDataBuffer(conv.m_Blob);

    // the imported layout's cuts become seams, so a later unwrap keeps the same islands
    if (bHasUV)
    {
      plMeshUVLayout layout;
      plMeshUV::ComputeLayout(mesh, nullptr, layout);

      plHashSet<plUInt64> seams;
      plMeshUV::SeamsFromLayout(mesh, layout, seams);
      plBrushSeams::Replace(conv.m_FaceData, seams);
    }

    if (mesh.FromDataBuffer(conv.m_Blob).Failed())
      return plStatus("The converted brush failed to reload. Conversion cancelled.");
  }

  if (conversions.IsEmpty())
    return plStatus("Mesh to brush: select objects with mesh components whose source file can be read.");

  plCommandHistory* pHistory = pDocument->GetCommandHistory();
  plBrushExportTransaction convert(*pHistory, "Convert Meshes To Brushes");

  for (const Conversion& conv : conversions)
  {
    const plDocumentObject* pSource = pDocument->GetObjectManager()->GetObject(conv.m_ComponentGuid);
    if (pSource == nullptr || pSource->GetParent() == nullptr || pSource->GetParent()->GetGuid() != conv.m_OwnerGuid ||
        pSource->GetTypeAccessor().GetValue("Mesh").ConvertTo<plString>() != conv.m_sMeshGuid)
      return plStatus("A source mesh changed. Conversion cancelled.");

    const plUuid brush = AddComponent(pHistory, conv.m_OwnerGuid, "plBrushComponent");
    if (!brush.IsValid())
      return plStatus("Could not add a brush. Conversion cancelled.");

    for (const char* szProperty : {"Active", "Color", "CustomData"})
      PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, szProperty, pSource->GetTypeAccessor().GetValue(szProperty)));

    for (plUInt32 i = 0; i < conv.m_Materials.GetCount(); ++i)
    {
      plInsertObjectPropertyCommand cmd;
      cmd.m_Object = brush;
      cmd.m_sProperty = "Materials";
      cmd.m_Index = static_cast<plInt32>(i);
      cmd.m_NewValue = conv.m_Materials[i];
      PL_SUCCEED_OR_RETURN(pHistory->AddCommand(cmd));
    }

    PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, "Shape", static_cast<plInt64>(plBrushShape::Editable)));
    PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, "StoredMesh", conv.m_Blob));

    if (!conv.m_FaceData.IsEmpty())
    {
      plDataBuffer faceData;
      plBrushFaceAttributeCodec::Write(conv.m_FaceData, faceData);
      PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, "FaceData", faceData));
    }

    // imported meshes carry their own normals; hard 0 would facet curved models
    PL_SUCCEED_OR_RETURN(SetProperty(pHistory, brush, "SmoothingAngle", plAngle::MakeFromDegree(60.0f)));

    PL_SUCCEED_OR_RETURN(RemoveComponent(pHistory, conv.m_ComponentGuid));
  }

  convert.Commit();

  return Done(plFmt("Converted {} mesh(es) into brushes. Skipped {} objects.", conversions.GetCount(), objects.GetCount() - conversions.GetCount()));
}


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_BrushExport);

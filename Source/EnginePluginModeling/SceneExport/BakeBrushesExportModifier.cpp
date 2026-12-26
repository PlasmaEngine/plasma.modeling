#include <EnginePluginModeling/EnginePluginModelingPCH.h>

#include <EnginePluginModeling/SceneExport/BakeBrushesExportModifier.h>
#include <ModelingPlugin/Modeling/BrushBakePolicy.h>
#include <ModelingPlugin/Modeling/BrushComponent.h>
#include <ModelingPlugin/Modeling/BrushGroupComponent.h>
#include <RendererCore/Material/MaterialResource.h>

// clang-format off
PL_BEGIN_DYNAMIC_REFLECTED_TYPE(plSceneExportModifier_BakeBrushes, 1, plRTTIDefaultAllocator<plSceneExportModifier_BakeBrushes>)
PL_END_DYNAMIC_REFLECTED_TYPE;
// clang-format on

namespace
{
  // Data/Base/Materials/Common/Pattern.plMaterialAsset — what an empty material slot renders with
  const char* s_szDefaultBrushMaterial = "{ 1c47ee4c-0379-4280-85f5-b8cda61941d2 }";

  /// Brushes merge only when everything the merged brush would apply to all of them is identical.
  struct MergeKey
  {
    const plBrushGroupComponent* m_pGroup = nullptr;
    const plTagSet* m_pTags = nullptr;
    plUInt16 m_uiTeam = 0;
    bool m_bCollision = false;
    bool m_bNavmesh = false;
    bool m_bOccluder = false;
    float m_fSmoothingDeg = 0.0f;
    plColor m_Color;
    plVec4 m_vCustomData;

    bool operator==(const MergeKey& other) const
    {
      return m_pGroup == other.m_pGroup && m_uiTeam == other.m_uiTeam && *m_pTags == *other.m_pTags &&
             m_bCollision == other.m_bCollision && m_bNavmesh == other.m_bNavmesh && m_bOccluder == other.m_bOccluder &&
             m_fSmoothingDeg == other.m_fSmoothingDeg && m_Color == other.m_Color && m_vCustomData == other.m_vCustomData;
    }
  };

  struct MergeBucket
  {
    MergeKey m_Key;
    plHybridArray<plBrushComponent*, 16> m_Brushes;
  };

  plString GetMaterialId(const plBrushComponent* pBrush, plUInt32 uiSlot)
  {
    const plMaterialResourceHandle hMaterial = pBrush->GetMaterial(uiSlot);
    return hMaterial.IsValid() ? plString(hMaterial.GetResourceID()) : plString(s_szDefaultBrushMaterial);
  }

  /// Material slots are local to a brush. Look up the shared material once per local slot.
  bool AppendPart(plBrushComponent& brush, const plTransform& destination, plEditableMesh& merged, plDynamicArray<plString>& materials, plUInt64& bytes)
  {
    using namespace plBrushBakePolicy;
    plEditableMesh part;
    brush.BuildEditableMesh(part);
    if (brush.HasDamagedMesh())
      return false;
    if (part.m_Faces.IsEmpty())
      return true;

    plUInt64 uiPartBytes = 0;
    if (!CanAppend(merged.m_Vertices.GetCount(), part.m_Vertices.GetCount(), MaxVertices) ||
        !CanAppend(merged.m_Faces.GetCount(), part.m_Faces.GetCount(), MaxFaces) ||
        !CanAppend(merged.m_Shells.GetCount(), part.m_Shells.GetCount(), MaxFaces) ||
        !part.GetBakePayloadSize(uiPartBytes, true) || uiPartBytes > MaxBytes - bytes)
      return false;

    const plTransform source = brush.GetOwner()->GetGlobalTransform();
    part.ConvertToExplicitUVs(brush.GetTextureLock() ? nullptr : &source);

    // Apply inverse rotation and inverse scale separately. Their order matters for a non-uniform destination.
    const plQuat inverseRotation = destination.m_qRotation.GetInverse();
    part.TransformVertices(plTransform(inverseRotation * (source.m_vPosition - destination.m_vPosition),
      inverseRotation * source.m_qRotation, source.m_vScale));
    part.TransformVertices(plTransform(plVec3::MakeZero(), plQuat::MakeIdentity(), plVec3(1.0f).CompDiv(destination.m_vScale)));

    plUInt32 remap[MaxMaterials];
    for (plUInt32& slot : remap)
      slot = plInvalidIndex;

    for (plBrushFace& face : part.m_Faces)
    {
      plUInt32& slot = remap[face.m_uiMaterialSlot];
      if (slot == plInvalidIndex)
      {
        const plString material = GetMaterialId(&brush, face.m_uiMaterialSlot);
        slot = materials.IndexOf(material);
        if (slot == plInvalidIndex)
        {
          if (!CanAddMaterial(materials.GetCount()))
            return false;
          slot = materials.GetCount();
          materials.PushBack(material);
        }
      }
      face.m_uiMaterialSlot = static_cast<plUInt8>(slot);
      face.m_uiFaceId = merged.m_uiNextFaceId++;
    }

    part.m_uiNextFaceId = merged.m_uiNextFaceId;
    merged.AppendMesh(part);
    bytes += uiPartBytes;
    return true;
  }

  bool TryMerge(const MergeBucket& bucket, plBrushComponentManager& manager)
  {
    // Reuse an initialized, static leaf. A new component is queued for the next world update and
    // would not receive a later static mesh collection message during this export.
    plBrushComponent* pDestination = bucket.m_Brushes[0];
    const plTransform destination = pDestination->GetOwner()->GetGlobalTransform();
    plDynamicArray<plString> materials;
    plEditableMesh merged;
    plUInt64 bytes = plBrushBakePolicy::HeaderBytes;
    for (plBrushComponent* pBrush : bucket.m_Brushes)
    {
      if (!AppendPart(*pBrush, destination, merged, materials, bytes))
        return false;
    }

    plUInt64 payload = 0;
    if (merged.m_Faces.IsEmpty() || !merged.GetBakePayloadSize(payload))
      return false;

    plDataBuffer blob;
    merged.ToDataBuffer(blob);
    if (blob.GetCount() != payload + plBrushBakePolicy::HeaderBytes || merged.FromDataBuffer(blob).Failed())
      return false;

    plDynamicArray<plMaterialResourceHandle> handles;
    for (const plString& material : materials)
    {
      auto handle = plResourceManager::LoadResource<plMaterialResource>(material);
      if (!handle.IsValid())
        return false;
      handles.PushBack(handle);
    }

    pDestination->SetStoredMesh(blob);
    pDestination->SetMergeOnExport(false);
    pDestination->SetTextureLock(true);
    for (plUInt32 i = 0; i < handles.GetCount(); ++i)
      pDestination->SetMaterial(i, handles[i]);

    for (plUInt32 i = 1; i < bucket.m_Brushes.GetCount(); ++i)
      manager.DeleteComponent(bucket.m_Brushes[i]->GetHandle());
    return true;
  }
} // namespace

void plSceneExportModifier_BakeBrushes::ModifyWorld(plWorld& ref_world, plStringView sDocumentType, const plUuid& documentGuid, bool bForExport)
{
  PL_IGNORE_UNUSED(sDocumentType);
  PL_IGNORE_UNUSED(documentGuid);

  // play-in-editor keeps the live, editable brushes
  if (!bForExport)
    return;

  PL_LOCK(ref_world.GetWriteMarker());

  plBrushComponentManager* pManager = ref_world.GetComponentManager<plBrushComponentManager>();

  if (pManager == nullptr)
    return;

  plDynamicArray<plBrushComponent*> additive;
  plDynamicArray<plComponentHandle> cutters;

  for (auto it = pManager->GetComponents(); it.IsValid(); it.Next())
  {
    if (!it->IsEligibleForBake())
      continue;

    if (it->GetSubtractive())
    {
      plEditableMesh cutter;
      if (it->BuildExportMesh(cutter).Failed() || cutter.m_Faces.IsEmpty() || !cutter.IsStructurallyValid())
      {
        plLog::Error("Invalid cutter '{}'. Preserving live brushes because the scene bake could not be completed.", it->GetOwner()->GetName());
        return;
      }
      cutters.PushBack(it->GetHandle());
    }
    else
      additive.PushBack(it);
  }

  // 1. evaluate everything first: every result must see all cutters still in place
  plDynamicArray<plDataBuffer> baked;
  baked.SetCount(additive.GetCount());

  for (plUInt32 i = 0; i < additive.GetCount(); ++i)
  {
    plEditableMesh mesh;
    plUInt64 payload = 0;
    if (additive[i]->BuildExportMesh(mesh).Failed() || !mesh.GetBakePayloadSize(payload))
    {
      plLog::Error("Brush '{}' failed export validation. Check mesh data, scale, cutter validity and size. Preserving live brushes.",
        additive[i]->GetOwner()->GetName());
      return;
    }

    mesh.ToDataBuffer(baked[i]);
    if (baked[i].GetCount() != payload + plBrushBakePolicy::HeaderBytes || mesh.FromDataBuffer(baked[i]).Failed())
    {
      plLog::Error("Brush '{}' could not reload its export data. Preserving live brushes.", additive[i]->GetOwner()->GetName());
      return;
    }
  }

  // 2. the evaluated meshes become the brushes' authored meshes; attributes are already applied
  for (plUInt32 i = 0; i < additive.GetCount(); ++i)
  {
    plBrushComponent* pBrush = additive[i];

    pBrush->SetShape(plBrushShape::Editable);
    pBrush->SetStoredMesh(baked[i]);
    pBrush->SetFaceData(plDataBuffer());
  }

  // SetStoredMesh owns a copy. Release the staging array before allocating any merged mesh.
  baked.Clear();

  // 3. cutters have done their job
  for (const plComponentHandle& hCutter : cutters)
  {
    pManager->DeleteComponent(hCutter);
  }

  // 4. static brushes in a merging group become one brush per shared settings
  plDynamicArray<MergeBucket> buckets;

  for (plBrushComponent* pBrush : additive)
  {
    const plGameObject* pOwner = pBrush->GetOwner();

    if (!pBrush->GetMergeOnExport() || !pOwner->IsStatic() || pBrush->HasDamagedMesh())
      continue;

    const plBrushGroupComponent* pGroup = plBrushGroupComponent::FindGroup(pOwner);

    // Do not move a brush across an activation boundary or combine objects with additional responsibilities.
    if (pGroup == nullptr || !pGroup->IsActiveAndInitialized() || pGroup->WasCreatedByPrefab() || !pGroup->GetMergeOnExport() ||
        pGroup->GetOwner() != pOwner->GetParent() || !pOwner->GetGlobalKey().IsEmpty() ||
        pOwner->GetComponents().GetCount() != 1 || pOwner->GetChildCount() != 0)
      continue;

    MergeKey key;
    key.m_pGroup = pGroup;
    key.m_pTags = &pOwner->GetTags();
    key.m_uiTeam = pOwner->GetTeamID();
    key.m_bCollision = pBrush->GetGenerateCollision();
    key.m_bNavmesh = pBrush->GetIncludeInNavmesh();
    key.m_bOccluder = pBrush->GetUseAsOccluder();
    key.m_fSmoothingDeg = pBrush->GetSmoothingAngle().GetDegree();
    key.m_Color = pBrush->GetColor();
    key.m_vCustomData = pBrush->GetCustomData();

    MergeBucket* pBucket = nullptr;
    for (MergeBucket& bucket : buckets)
    {
      if (bucket.m_Key == key)
      {
        pBucket = &bucket;
        break;
      }
    }

    if (pBucket == nullptr)
    {
      pBucket = &buckets.ExpandAndGetRef();
      pBucket->m_Key = key;
    }

    pBucket->m_Brushes.PushBack(pBrush);
  }

  plUInt32 uiMergedBrushes = 0;
  plUInt32 uiMergedMeshes = 0;

  for (const MergeBucket& bucket : buckets)
  {
    if (bucket.m_Brushes.GetCount() < 2)
      continue;

    if (!TryMerge(bucket, *pManager))
    {
      plLog::Warning("Brush group '{}' could not be merged within material, geometry or serialization limits. Keeping {} individual baked brushes.",
        bucket.m_Key.m_pGroup->GetOwner()->GetName(), bucket.m_Brushes.GetCount());
      continue;
    }

    uiMergedBrushes += bucket.m_Brushes.GetCount();
    ++uiMergedMeshes;
  }

  plLog::Info("Brushes baked for export: {} brushes, {} cutters removed, {} brushes merged into {} group meshes.", additive.GetCount(), cutters.GetCount(), uiMergedBrushes,
    uiMergedMeshes);
}


PL_STATICLINK_FILE(EnginePluginModeling, EnginePluginModeling_SceneExport_BakeBrushesExportModifier);

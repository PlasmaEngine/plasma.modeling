#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorPluginModeling/Brush/BrushCommands.h>
#include <EditorPluginModeling/Brush/BrushPicking.h>
#include <EditorPluginModeling/Brush/BrushUVCommands.h>
#include <ToolsFoundation/Command/TreeCommands.h>
#include <ToolsFoundation/CommandHistory/CommandHistory.h>
#include <ToolsFoundation/Document/Document.h>

namespace
{
  class UVTransaction
  {
  public:
    UVTransaction(plDocument* pDocument, plStringView sName)
      : m_pHistory(pDocument->GetCommandHistory())
    {
      m_bOwned = !m_pHistory->IsInTransaction();

      if (m_bOwned)
        m_pHistory->StartTransaction(sName);
    }

    ~UVTransaction()
    {
      if (m_bOwned && !m_bDone)
        m_pHistory->CancelTransaction();
    }

    void Commit()
    {
      if (m_bOwned)
        m_pHistory->FinishTransaction();

      m_bDone = true;
    }

    plCommandHistory* m_pHistory;

  private:
    bool m_bOwned = false;
    bool m_bDone = false;
  };

  void SetFaceData(plCommandHistory* pHistory, const plDocumentObject* pBrush, const plBrushFaceAttributeMap& attributes)
  {
    plDataBuffer blob;
    plBrushFaceAttributeCodec::Write(attributes, blob);

    plSetObjectPropertyCommand cmd;
    cmd.m_Object = pBrush->GetGuid();
    cmd.m_sProperty = "FaceData";
    cmd.m_NewValue = blob;
    pHistory->AddCommand(cmd).LogFailure();
  }

  plStatus WriteAttributes(plDocument* pDocument, const plDocumentObject* pBrush, const plBrushFaceAttributeMap& attributes, plStringView sActionName)
  {
    UVTransaction transaction(pDocument, sActionName);
    SetFaceData(transaction.m_pHistory, pBrush, attributes);
    transaction.Commit();
    return plStatus(PL_SUCCESS);
  }

  /// Finds the evaluated face showing the same polygon as a face of the authored mesh (same id, same corners
  /// in the same cyclic order); out_uiShift receives the evaluated corner of the base face's corner 0.
  plUInt32 FindMatchingFace(const plEditableMesh& base, plUInt32 uiBaseFace, const plEditableMesh& evaluated, plUInt32& out_uiShift)
  {
    const plBrushFace& baseFace = base.m_Faces[uiBaseFace];
    const plUInt32 n = baseFace.m_Corners.GetCount();

    for (plUInt32 uiFace = 0; uiFace < evaluated.m_Faces.GetCount(); ++uiFace)
    {
      const plBrushFace& face = evaluated.m_Faces[uiFace];

      if (face.m_uiFaceId != baseFace.m_uiFaceId || face.m_Corners.GetCount() != n)
        continue;

      for (plUInt32 uiShift = 0; uiShift < n; ++uiShift)
      {
        bool bMatch = true;

        for (plUInt32 c = 0; c < n && bMatch; ++c)
        {
          bMatch = base.m_Vertices[baseFace.m_Corners[c]].IsEqual(evaluated.m_Vertices[face.m_Corners[(c + uiShift) % n]], 1e-4f);
        }

        if (bMatch)
        {
          out_uiShift = uiShift;
          return uiFace;
        }
      }
    }

    return plInvalidIndex;
  }

  plResult LoadOrFail(const plDocumentObject* pBrush, plBrushUVState& out_state)
  {
    return plBrushUVCommands::Load(pBrush, out_state);
  }

  const char* c_szDamaged = "The brush's stored mesh is damaged and cannot be edited.";
} // namespace

//////////////////////////////////////////////////////////////////////////

void plBrushUVState::GatherFaces(const plHashSet<plUInt32>& faceIds, plDynamicArray<plUInt32>& out_faces) const
{
  out_faces.Clear();

  for (plUInt32 uiFace = 0; uiFace < m_Mesh.m_Faces.GetCount(); ++uiFace)
  {
    const plBrushFace& face = m_Mesh.m_Faces[uiFace];

    if ((face.m_uiFlags & plBrushFaceFlags::Internal) != 0)
      continue;

    if (faceIds.IsEmpty() || faceIds.Contains(face.m_uiFaceId))
      out_faces.PushBack(uiFace);
  }
}

plResult plBrushUVCommands::Load(const plDocumentObject* pBrush, plBrushUVState& out_state)
{
  if (plBrushPicking::BuildEvaluatedMeshFromObject(pBrush, out_state.m_Mesh).Failed())
    return PL_FAILURE;

  plBrushPicking::ReadFaceAttributes(pBrush, out_state.m_Attributes);
  plBrushSeams::Gather(out_state.m_Attributes, out_state.m_Seams);

  out_state.m_bWorldSpaceTiling = !pBrush->GetTypeAccessor().GetValue("TextureLock").ConvertTo<bool>();
  out_state.m_UVSpace = plBrushPicking::GetComponentGlobalTransform(pBrush);

  plMeshUV::ComputeLayout(out_state.m_Mesh, out_state.GetUVSpace(), out_state.m_Layout);
  return PL_SUCCESS;
}

plStatus plBrushUVCommands::Store(plDocument* pDocument, const plDocumentObject* pBrush, const plBrushUVState& state, plArrayPtr<const plUInt32> faces, plStringView sActionName)
{
  plBrushFaceAttributeMap attributes = state.m_Attributes;

  plDynamicArray<plUInt32> failedIds;
  plMeshUV::StoreLayout(state.m_Mesh, state.m_Layout, faces, attributes, failedIds);

  bool bMeshChanged = false;
  plEditableMesh base;
  plUInt32 uiApproximated = 0;

  if (!failedIds.IsEmpty())
  {
    if (plBrushPicking::BuildMeshFromObject(pBrush, base).Failed())
      return plStatus(c_szDamaged);

    plHashSet<plUInt32> approximate;

    for (plUInt32 uiId : failedIds)
    {
      // every authored polygon of the id must show unchanged in the evaluated mesh
      plHybridArray<plUInt32, 8> baseFaces;
      plHybridArray<plUInt32, 8> matches;
      plHybridArray<plUInt32, 8> shifts;
      bool bAllMatch = true;

      for (plUInt32 uiBase = 0; uiBase < base.m_Faces.GetCount() && bAllMatch; ++uiBase)
      {
        if (base.m_Faces[uiBase].m_uiFaceId != uiId)
          continue;

        plUInt32 uiShift = 0;
        const plUInt32 uiMatch = FindMatchingFace(base, uiBase, state.m_Mesh, uiShift);
        bAllMatch = uiMatch != plInvalidIndex;

        baseFaces.PushBack(uiBase);
        matches.PushBack(uiMatch);
        shifts.PushBack(uiShift);
      }

      if (!bAllMatch || baseFaces.IsEmpty())
      {
        approximate.Insert(uiId);
        continue;
      }

      for (plUInt32 i = 0; i < baseFaces.GetCount(); ++i)
      {
        plBrushFace& face = base.m_Faces[baseFaces[i]];
        const auto& uvs = state.m_Layout.m_FaceUVs[matches[i]];
        const plUInt32 n = face.m_Corners.GetCount();

        face.m_CornerUVs.SetCount(static_cast<plUInt16>(n));
        for (plUInt32 c = 0; c < n; ++c)
          face.m_CornerUVs[c] = uvs[(c + shifts[i]) % n];

        face.m_uiFlags |= plBrushFaceFlags::ExplicitUV;
        face.m_uiFlags &= ~plBrushFaceFlags::UVStale;
      }

      // a UV override would replace the corner UVs again
      if (plBrushFaceAttributes* pAttr = attributes.GetValue(uiId))
        pAttr->m_uiMask &= ~plBrushFaceAttributes::UV;

      bMeshChanged = true;
    }

    if (!approximate.IsEmpty())
    {
      plDynamicArray<plUInt32> approximateFaces;
      for (plUInt32 uiFace : faces)
      {
        if (approximate.Contains(state.m_Mesh.m_Faces[uiFace].m_uiFaceId))
          approximateFaces.PushBack(uiFace);
      }

      plDynamicArray<plUInt32> stillFailed;
      plMeshUV::StoreLayout(state.m_Mesh, state.m_Layout, approximateFaces, attributes, stillFailed, plMath::MaxValue<float>());
      uiApproximated = approximate.GetCount();
    }
  }

  // per-corner UVs live in the stored mesh, so a parametric brush becomes Editable
  const bool bConverts = bMeshChanged && pBrush->GetTypeAccessor().GetValue("Shape").ConvertTo<plInt32>() != plBrushShape::Editable;

  UVTransaction transaction(pDocument, sActionName);

  if (bMeshChanged)
    plBrushCommands::WriteMesh(transaction.m_pHistory, pBrush, base);

  SetFaceData(transaction.m_pHistory, pBrush, attributes);
  transaction.Commit();

  plStringBuilder sMessage;

  if (bConverts)
    sMessage = "The brush is now Editable: its curved faces keep their UVs per corner.";

  if (uiApproximated > 0)
  {
    if (!sMessage.IsEmpty())
      sMessage.Append(" ");
    sMessage.AppendFormat("{} face(s) bend their UVs where the brush is cut; they keep the closest flat map.", uiApproximated);
  }

  return sMessage.IsEmpty() ? plStatus(PL_SUCCESS) : plStatus(PL_SUCCESS, sMessage.GetView());
}

plStatus plBrushUVCommands::Unwrap(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds)
{
  plBrushUVState state;
  if (LoadOrFail(pBrush, state).Failed())
    return plStatus(c_szDamaged);

  plDynamicArray<plUInt32> faces;
  state.GatherFaces(faceIds, faces);

  if (faces.IsEmpty())
    return plStatus("Unwrap: the brush has no faces to unwrap.");

  plMeshUV::Unwrap(state.m_Mesh, state.m_Seams, faces, state.m_Layout);
  return Store(pDocument, pBrush, state, faces, "Unwrap UVs");
}

plStatus plBrushUVCommands::AutoUnwrap(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds)
{
  plBrushUVState state;
  if (LoadOrFail(pBrush, state).Failed())
    return plStatus(c_szDamaged);

  plDynamicArray<plUInt32> faces;
  state.GatherFaces(faceIds, faces);

  if (faces.IsEmpty())
    return plStatus("Auto Unwrap: the brush has no faces to unwrap.");

  plHashSet<plUInt64> automatic;
  plMeshUV::SeamsAutomatic(state.m_Mesh, automatic);

  // inside the selection the automatic seams replace the old ones; seams elsewhere stay
  plHashSet<plUInt32> ids;
  for (plUInt32 uiFace : faces)
    ids.Insert(state.m_Mesh.m_Faces[uiFace].m_uiFaceId);

  plHashSet<plUInt64> seams;
  for (plUInt64 uiKey : state.m_Seams)
  {
    if (!ids.Contains(plBrushSeams::GetLow(uiKey)) && !ids.Contains(plBrushSeams::GetHigh(uiKey)))
      seams.Insert(uiKey);
  }

  for (plUInt64 uiKey : automatic)
  {
    if (ids.Contains(plBrushSeams::GetLow(uiKey)) || ids.Contains(plBrushSeams::GetHigh(uiKey)))
      seams.Insert(uiKey);
  }

  plBrushSeams::Replace(state.m_Attributes, seams);
  state.m_Seams = seams;

  plMeshUV::Unwrap(state.m_Mesh, state.m_Seams, faces, state.m_Layout);
  return Store(pDocument, pBrush, state, faces, "Auto Unwrap UVs");
}

plStatus plBrushUVCommands::Project(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds, plMeshUVProjection::Enum projection)
{
  plBrushUVState state;
  if (LoadOrFail(pBrush, state).Failed())
    return plStatus(c_szDamaged);

  plDynamicArray<plUInt32> faces;
  state.GatherFaces(faceIds, faces);

  if (faces.IsEmpty())
    return plStatus("Project: the brush has no faces.");

  plMeshUV::Project(state.m_Mesh, faces, projection, state.m_Layout);
  return Store(pDocument, pBrush, state, faces, "Project UVs");
}

plStatus plBrushUVCommands::Pack(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds, const plMeshUVPackOptions& options)
{
  plBrushUVState state;
  if (LoadOrFail(pBrush, state).Failed())
    return plStatus(c_szDamaged);

  plDynamicArray<plUInt32> faces;
  state.GatherFaces(faceIds, faces);

  // packing moves whole islands, so every face of them is stored
  plMeshUVIslands islands;
  plMeshUV::BuildLayoutIslands(state.m_Mesh, state.m_Layout, islands);

  plHashSet<plUInt32> islandSet;
  for (plUInt32 uiFace : faces)
  {
    if (islands.m_IslandOfFace[uiFace] != plInvalidIndex)
      islandSet.Insert(islands.m_IslandOfFace[uiFace]);
  }

  plDynamicArray<plUInt32> islandFaces;
  for (plUInt32 uiFace = 0; uiFace < state.m_Mesh.m_Faces.GetCount(); ++uiFace)
  {
    if (islands.m_IslandOfFace[uiFace] != plInvalidIndex && islandSet.Contains(islands.m_IslandOfFace[uiFace]))
      islandFaces.PushBack(uiFace);
  }

  const plStatus packed = plMeshUV::Pack(state.m_Mesh, islandFaces, options, state.m_Layout);
  if (packed.Failed())
    return plStatus(plFmt("Pack: {}", packed.m_sMessage));

  return Store(pDocument, pBrush, state, islandFaces, "Pack UV Islands");
}

plStatus plBrushUVCommands::Reset(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds)
{
  plBrushFaceAttributeMap attributes;
  plBrushPicking::ReadFaceAttributes(pBrush, attributes);

  bool bChanged = false;
  for (auto it : attributes)
  {
    if ((faceIds.IsEmpty() || faceIds.Contains(it.Key())) && (it.Value().m_uiMask & plBrushFaceAttributes::UV) != 0)
    {
      it.Value().m_uiMask &= ~plBrushFaceAttributes::UV;
      it.Value().m_UV = plBrushFaceUV();
      bChanged = true;
    }
  }

  if (!bChanged)
    return plStatus("Reset UVs: the faces already use the brush's projection.");

  return WriteAttributes(pDocument, pBrush, attributes, "Reset UVs");
}

plStatus plBrushUVCommands::SetSeams(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt64>& edgeKeys, bool bMark)
{
  if (edgeKeys.IsEmpty())
    return plStatus(bMark ? "Mark Seam: select edges first." : "Clear Seam: select edges first.");

  plEditableMesh base;
  plEditableMesh evaluated;
  if (plBrushPicking::BuildMeshFromObject(pBrush, base).Failed() || plBrushPicking::BuildEvaluatedMeshFromObject(pBrush, evaluated).Failed())
    return plStatus(c_szDamaged);

  plBrushFaceAttributeMap attributes;
  plBrushPicking::ReadFaceAttributes(pBrush, attributes);

  plHashSet<plUInt64> pairs;
  for (plUInt64 uiEdge : edgeKeys)
  {
    const plUInt32 a = static_cast<plUInt32>(uiEdge & 0xFFFFFFFFu);
    const plUInt32 b = static_cast<plUInt32>(uiEdge >> 32);

    if (a >= base.m_Vertices.GetCount() || b >= base.m_Vertices.GetCount())
      continue;

    plHashSet<plUInt64> found;
    plMeshUV::FindSeamsAlongEdge(evaluated, base.m_Vertices[a], base.m_Vertices[b], found);

    for (plUInt64 uiKey : found)
      pairs.Insert(uiKey);
  }

  if (pairs.IsEmpty())
    return plStatus("The selected edges run inside one face: a seam needs two faces.");

  bool bChanged = false;
  for (plUInt64 uiKey : pairs)
    bChanged |= plBrushSeams::Set(attributes, plBrushSeams::GetLow(uiKey), plBrushSeams::GetHigh(uiKey), bMark);

  if (!bChanged)
    return plStatus(PL_SUCCESS);

  return WriteAttributes(pDocument, pBrush, attributes, bMark ? "Mark Seam" : "Clear Seam");
}

plStatus plBrushUVCommands::SeamsFromHardEdges(plDocument* pDocument, const plDocumentObject* pBrush)
{
  plEditableMesh evaluated;
  if (plBrushPicking::BuildEvaluatedMeshFromObject(pBrush, evaluated).Failed())
    return plStatus(c_szDamaged);

  plBrushFaceAttributeMap attributes;
  plBrushPicking::ReadFaceAttributes(pBrush, attributes);

  plHashSet<plUInt64> seams;
  plMeshUV::SeamsFromHardEdges(evaluated, pBrush->GetTypeAccessor().GetValue("SmoothingAngle").ConvertTo<plAngle>(), seams);
  plBrushSeams::Replace(attributes, seams);

  return WriteAttributes(pDocument, pBrush, attributes, "Seams From Hard Edges");
}

plStatus plBrushUVCommands::ClearSeams(plDocument* pDocument, const plDocumentObject* pBrush)
{
  plBrushFaceAttributeMap attributes;
  plBrushPicking::ReadFaceAttributes(pBrush, attributes);

  plHashSet<plUInt64> seams;
  plBrushSeams::Gather(attributes, seams);

  if (seams.IsEmpty())
    return plStatus("The brush has no seams.");

  plBrushSeams::Replace(attributes, plHashSet<plUInt64>());
  return WriteAttributes(pDocument, pBrush, attributes, "Clear Seams");
}

void plBrushUVCommands::GetSeamEdges(const plDocumentObject* pBrush, const plEditableMesh& baseMesh, plHashSet<plUInt64>& out_edgeKeys)
{
  out_edgeKeys.Clear();

  plBrushFaceAttributeMap attributes;
  plBrushPicking::ReadFaceAttributes(pBrush, attributes);

  plHashSet<plUInt64> seams;
  plBrushSeams::Gather(attributes, seams);

  if (seams.IsEmpty())
    return;

  // an authored edge is on a seam when the faces on its two sides form a seam pair
  plHashTable<plUInt64, plHybridArray<plUInt32, 2>> facesOfEdge;
  for (const plBrushFace& face : baseMesh.m_Faces)
  {
    const plUInt32 n = face.m_Corners.GetCount();
    for (plUInt32 c = 0; c < n; ++c)
    {
      const plUInt32 a = face.m_Corners[c];
      const plUInt32 b = face.m_Corners[(c + 1) % n];
      facesOfEdge[(static_cast<plUInt64>(plMath::Max(a, b)) << 32) | plMath::Min(a, b)].PushBack(face.m_uiFaceId);
    }
  }

  for (auto it : facesOfEdge)
  {
    const auto& ids = it.Value();

    for (plUInt32 i = 0; i < ids.GetCount(); ++i)
    {
      for (plUInt32 j = i + 1; j < ids.GetCount(); ++j)
      {
        if (ids[i] != ids[j] && seams.Contains(plBrushSeams::MakeKey(ids[i], ids[j])))
          out_edgeKeys.Insert(it.Key());
      }
    }
  }
}

void plBrushUVCommands::Report(const plBrushUVState& state, plBrushUVReport& out_report)
{
  out_report = plBrushUVReport();
  out_report.m_uiSeams = state.m_Seams.GetCount();

  for (const plBrushFace& face : state.m_Mesh.m_Faces)
  {
    if ((face.m_uiFlags & plBrushFaceFlags::Internal) != 0)
      continue;

    if ((face.m_uiFlags & plBrushFaceFlags::UVStale) != 0)
      ++out_report.m_uiStaleFaces;
    else if (face.m_UV.m_bBrushSpace || (face.m_uiFlags & plBrushFaceFlags::ExplicitUV) != 0)
      ++out_report.m_uiUnwrappedFaces;
    else
      ++out_report.m_uiProjectedFaces;
  }

  plMeshUVMetrics metrics;
  plMeshUV::ComputeMetrics(state.m_Mesh, state.m_Layout, metrics);

  // only unwrapped faces count: the world-aligned projection mirrors half the sides by design
  for (plUInt32 uiFace = 0; uiFace < state.m_Mesh.m_Faces.GetCount() && uiFace < metrics.m_FaceMirrored.GetCount(); ++uiFace)
  {
    const plBrushFace& face = state.m_Mesh.m_Faces[uiFace];
    const bool bUnwrapped = (face.m_uiFlags & plBrushFaceFlags::UVStale) == 0 && (face.m_UV.m_bBrushSpace || (face.m_uiFlags & plBrushFaceFlags::ExplicitUV) != 0);

    if (bUnwrapped && metrics.m_FaceMirrored[uiFace])
      ++out_report.m_uiMirroredFaces;
  }

  out_report.m_uiOverlappingIslandPairs = metrics.m_uiOverlappingIslandPairs;
  out_report.m_fMaxStretch = metrics.m_fMaxStretch;
}


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_BrushUVCommands);

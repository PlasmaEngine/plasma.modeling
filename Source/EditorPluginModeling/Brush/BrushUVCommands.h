#pragma once

#include <EditorPluginModeling/EditorPluginModelingDLL.h>
#include <Foundation/Containers/HashSet.h>
#include <Foundation/Types/Status.h>
#include <ModelingPlugin/Modeling/MeshUV.h>

class plDocument;
class plDocumentObject;

/// \brief A brush's UVs as the UV tools see them: its evaluated mesh (cuts and face attributes applied),
/// the attributes, the seams and the UVs every corner renders with.
struct PL_EDITORPLUGINMODELING_DLL plBrushUVState
{
  plEditableMesh m_Mesh;
  plBrushFaceAttributeMap m_Attributes;
  plHashSet<plUInt64> m_Seams;
  plMeshUVLayout m_Layout;
  bool m_bWorldSpaceTiling = false; ///< Texture Lock off
  plTransform m_UVSpace = plTransform::MakeIdentity();

  const plTransform* GetUVSpace() const { return m_bWorldSpaceTiling ? &m_UVSpace : nullptr; }

  /// \brief Face indices of the evaluated mesh that carry one of the ids (all rendered faces for an empty set).
  void GatherFaces(const plHashSet<plUInt32>& faceIds, plDynamicArray<plUInt32>& out_faces) const;
};

/// \brief A summary of a brush's UVs for the Health list and the panel.
struct PL_EDITORPLUGINMODELING_DLL plBrushUVReport
{
  plUInt32 m_uiUnwrappedFaces = 0;   ///< faces with an unwrapped (brush-space) map or per-corner UVs
  plUInt32 m_uiProjectedFaces = 0;   ///< faces still on a projection
  plUInt32 m_uiStaleFaces = 0;       ///< faces whose per-corner UVs an edit could not keep
  plUInt32 m_uiMirroredFaces = 0;
  plUInt32 m_uiOverlappingIslandPairs = 0;
  plUInt32 m_uiSeams = 0;
  float m_fMaxStretch = 1.0f;
};

/// \brief The UV operations as undoable document changes. Faces are addressed by id (as the Brush tool
/// selects them); an empty set means the whole brush. Results are stored per face id as brush-space maps in
/// the brush's FaceData, so they survive CSG cuts, baking and export.
namespace plBrushUVCommands
{
  /// \brief Reads a brush's UV state. Fails when its stored mesh is damaged.
  PL_EDITORPLUGINMODELING_DLL plResult Load(const plDocumentObject* pBrush, plBrushUVState& out_state);

  /// \brief Writes the layout of the listed faces (evaluated face indices) back, as one undo step. Layouts no
  /// affine map holds go into the authored mesh as per-corner UVs where its polygons match the evaluated
  /// ones, else they keep the closest affine map; the message then says how many.
  PL_EDITORPLUGINMODELING_DLL plStatus Store(plDocument* pDocument, const plDocumentObject* pBrush, const plBrushUVState& state, plArrayPtr<const plUInt32> faces, plStringView sActionName);

  PL_EDITORPLUGINMODELING_DLL plStatus Unwrap(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds);

  /// \brief Marks seams automatically (charts that unfold with little stretch), then unwraps.
  PL_EDITORPLUGINMODELING_DLL plStatus AutoUnwrap(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds);

  PL_EDITORPLUGINMODELING_DLL plStatus Project(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds, plMeshUVProjection::Enum projection);

  PL_EDITORPLUGINMODELING_DLL plStatus Pack(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds, const plMeshUVPackOptions& options);

  /// \brief Faces back to the brush's default world-aligned projection (their UV overrides removed).
  PL_EDITORPLUGINMODELING_DLL plStatus Reset(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt32>& faceIds);

  /// \brief Marks or clears seams along edges of the authored mesh (vertex index pairs as the Brush tool's
  /// edge keys hold them).
  PL_EDITORPLUGINMODELING_DLL plStatus SetSeams(plDocument* pDocument, const plDocumentObject* pBrush, const plHashSet<plUInt64>& edgeKeys, bool bMark);

  /// \brief Replaces every seam of the brush with its hard edges.
  PL_EDITORPLUGINMODELING_DLL plStatus SeamsFromHardEdges(plDocument* pDocument, const plDocumentObject* pBrush);

  PL_EDITORPLUGINMODELING_DLL plStatus ClearSeams(plDocument* pDocument, const plDocumentObject* pBrush);

  /// \brief The edges of the authored mesh that lie on seams (edge keys as the Brush tool holds them).
  PL_EDITORPLUGINMODELING_DLL void GetSeamEdges(const plDocumentObject* pBrush, const plEditableMesh& baseMesh, plHashSet<plUInt64>& out_edgeKeys);

  PL_EDITORPLUGINMODELING_DLL void Report(const plBrushUVState& state, plBrushUVReport& out_report);
} // namespace plBrushUVCommands

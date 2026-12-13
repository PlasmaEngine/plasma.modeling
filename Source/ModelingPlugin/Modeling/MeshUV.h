#pragma once

#include <ModelingPlugin/ModelingPluginDLL.h>

#include <Foundation/Containers/HashSet.h>
#include <Foundation/Containers/HashTable.h>
#include <Foundation/Types/Status.h>
#include <ModelingPlugin/Modeling/BrushFaceAttributes.h>

/// \brief A 2D affine transform of UVs: uv' = m_vX * uv.x + m_vY * uv.y + m_vT.
struct PL_MODELINGPLUGIN_DLL plMeshUVTransform
{
  plVec2 m_vX = plVec2(1, 0);
  plVec2 m_vY = plVec2(0, 1);
  plVec2 m_vT = plVec2::MakeZero();

  static plMeshUVTransform MakeIdentity() { return {}; }
  static plMeshUVTransform MakeTranslation(const plVec2& vDelta);

  /// \brief Rotation by the angle (counter-clockwise in UV coordinates) around a pivot.
  static plMeshUVTransform MakeRotation(plAngle angle, const plVec2& vPivot);

  /// \brief Scale per axis around a pivot. A negative factor mirrors.
  static plMeshUVTransform MakeScale(const plVec2& vScale, const plVec2& vPivot);

  plVec2 Apply(const plVec2& vUV) const { return m_vX * vUV.x + m_vY * vUV.y + m_vT; }

  /// \brief This transform followed by other.
  plMeshUVTransform Then(const plMeshUVTransform& other) const;

  float GetDeterminant() const { return m_vX.x * m_vY.y - m_vY.x * m_vX.y; }
};

/// \brief An affine map from brush space to UV: uv = (dot(pos, m_vU), dot(pos, m_vV)) + m_vOffset. Every
/// unwrap of a planar face that does not bend it is one of these, which is what lets layouts live in the
/// per-face overrides (plBrushFaceUV with free axes) instead of per-corner data.
struct PL_MODELINGPLUGIN_DLL plMeshUVMap
{
  plVec3 m_vU = plVec3(1, 0, 0);
  plVec3 m_vV = plVec3(0, 1, 0);
  plVec2 m_vOffset = plVec2::MakeZero();

  plVec2 Evaluate(const plVec3& vPos) const { return plVec2(vPos.Dot(m_vU) + m_vOffset.x, vPos.Dot(m_vV) + m_vOffset.y); }

  /// \brief This map followed by a UV transform.
  plMeshUVMap Transformed(const plMeshUVTransform& transform) const;

  /// \brief The face projection that evaluates to this map: free axes, unit scale, no rotation, brush space.
  plBrushFaceUV ToFaceUV() const;
};

/// \brief Corner UVs of every face of a mesh (indexed like plEditableMesh::m_Faces, one UV per corner).
struct PL_MODELINGPLUGIN_DLL plMeshUVLayout
{
  plDynamicArray<plSmallArray<plVec2, 4>> m_FaceUVs;
};

/// \brief Faces grouped into islands. Internal faces belong to none (plInvalidIndex).
struct PL_MODELINGPLUGIN_DLL plMeshUVIslands
{
  plDynamicArray<plUInt32> m_IslandOfFace;
  plDynamicArray<plDynamicArray<plUInt32>> m_Faces; ///< face indices per island, ascending
};

/// \brief Distortion and layout checks of a UV layout.
struct PL_MODELINGPLUGIN_DLL plMeshUVMetrics
{
  plDynamicArray<float> m_FaceStretch;  ///< per face: max(anisotropy, density ratio to the median), 1 = none
  plDynamicArray<bool> m_FaceMirrored;  ///< per face: the texture appears mirrored on it
  plDynamicArray<bool> m_FaceOverlaps;  ///< per face: overlaps a face of another island
  plUInt32 m_uiOverlappingIslandPairs = 0;
  plUInt32 m_uiMirroredFaces = 0;
  plUInt32 m_uiFacesOutsideUnit = 0; ///< faces with a corner outside 0..1
  float m_fMaxStretch = 1.0f;
  float m_fMedianDensity = 0.0f; ///< UV units per world unit
  float m_fDensitySpread = 0.0f; ///< largest / smallest island density, 1 = even
};

struct PL_MODELINGPLUGIN_DLL plMeshUVProjection
{
  enum Enum : plUInt8
  {
    Planar,   ///< one plane fitted to all the faces
    Box,      ///< each face from the nearest brush axis
    Cylinder, ///< unrolled around the brush's up axis, caps from above
    Default = Box
  };
};

struct PL_MODELINGPLUGIN_DLL plMeshUVPackOptions
{
  plUInt32 m_uiResolution = 1024; ///< texture size the margin is measured in
  float m_fMarginTexels = 4.0f;   ///< gap between islands and around the border
  bool m_bRotate = true;          ///< allow rotating islands to fit better
};

/// \brief The UV library: islands, unwrapping, projections, packing, island transforms and metrics.
///
/// Everything works on a mesh with its face attributes applied (UVs as they render) and on plMeshUVLayout,
/// so the editor's tools and the headless tests run the same code. Layouts are stored back per face id with
/// StoreLayout. Results never depend on thread timing, so two runs on equal input give equal bytes.
namespace plMeshUV
{
  /// \brief Default tolerance for storing a face's UVs as an affine map, in UV units.
  constexpr float c_fAffineTolerance = 1e-4f;

  // ---- reading ------------------------------------------------------------------

  /// \brief The UVs every corner renders with. pUVSpace is the brush's world transform when it tiles in
  /// world space (Texture Lock off), as for plEditableMesh::BuildRenderGeometry.
  PL_MODELINGPLUGIN_DLL void ComputeLayout(const plEditableMesh& mesh, const plTransform* pUVSpace, plMeshUVLayout& out_layout);

  /// \brief The brush-space affine map a face renders with (a fit for faces with per-corner UVs).
  PL_MODELINGPLUGIN_DLL plMeshUVMap GetFaceMap(const plEditableMesh& mesh, plUInt32 uiFace, const plTransform* pUVSpace);

  /// \brief Least-squares affine map through the corners of the faces and their UVs. out_fMaxError
  /// receives the largest distance between a corner's UV and the map, in UV units.
  PL_MODELINGPLUGIN_DLL plMeshUVMap FitAffine(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout, float& out_fMaxError);

  // ---- islands and seams ----------------------------------------------------------

  /// \brief Islands for unwrapping: faces joined across shared edges (matched by position, T-junctions
  /// included) unless the edge is a seam or the material slots differ. Faces with the same id always join.
  PL_MODELINGPLUGIN_DLL void BuildSeamIslands(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plMeshUVIslands& out_islands);

  /// \brief Islands as the UV editor shows them: faces joined where a shared edge has the same UVs on
  /// both sides.
  PL_MODELINGPLUGIN_DLL void BuildLayoutIslands(const plEditableMesh& mesh, const plMeshUVLayout& layout, plMeshUVIslands& out_islands);

  /// \brief Seams along every edge whose faces meet at more than the angle (0 = every edge between
  /// different face ids).
  PL_MODELINGPLUGIN_DLL void SeamsFromAngle(const plEditableMesh& mesh, plAngle angle, plHashSet<plUInt64>& out_seams);

  /// \brief Seams along every edge that renders hard: faces meeting at more than the smoothing angle,
  /// or a face marked HardEdges.
  PL_MODELINGPLUGIN_DLL void SeamsFromHardEdges(const plEditableMesh& mesh, plAngle smoothingAngle, plHashSet<plUInt64>& out_seams);

  /// \brief Seams along every edge whose two sides have different UVs (makes an imported layout's seams visible).
  PL_MODELINGPLUGIN_DLL void SeamsFromLayout(const plEditableMesh& mesh, const plMeshUVLayout& layout, plHashSet<plUInt64>& out_seams);

  /// \brief Seams for an automatic unwrap: charts that unfold with little distortion (xatlas charting).
  PL_MODELINGPLUGIN_DLL void SeamsAutomatic(const plEditableMesh& mesh, plHashSet<plUInt64>& out_seams);

  /// \brief The face-id pairs of the edges between the two corner positions, as seam keys. Edges inside
  /// one face id give nothing.
  PL_MODELINGPLUGIN_DLL void FindSeamsAlongEdge(const plEditableMesh& mesh, const plVec3& vPosA, const plVec3& vPosB, plHashSet<plUInt64>& out_seams);

  /// \brief The 3D segments of the seams (each shared edge once), for drawing.
  PL_MODELINGPLUGIN_DLL void GetSeamSegments(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plDynamicArray<plVec3>& out_lineVertices);

  // ---- unwrapping -----------------------------------------------------------------

  /// \brief Unwraps the faces at world scale (one UV unit per world unit): each seam island unfolds flat
  /// with its hinges kept (exact for developable islands), and an island that does not unfold is solved
  /// with a least-squares conformal map. Walls come out upright. The islands are laid out side by side
  /// from the faces' previous UV bounds. Only the listed faces change.
  PL_MODELINGPLUGIN_DLL void Unwrap(const plEditableMesh& mesh, const plHashSet<plUInt64>& seams, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout);

  /// \brief Projects the faces (world scale), keeping them where their previous UV bounds were.
  PL_MODELINGPLUGIN_DLL void Project(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVProjection::Enum projection, plMeshUVLayout& inout_layout);

  /// \brief Packs the islands of the listed faces (whole islands, as BuildLayoutIslands sees them) into
  /// 0..1 with uniform scale. Fails when nothing fits.
  PL_MODELINGPLUGIN_DLL plStatus Pack(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, const plMeshUVPackOptions& options, plMeshUVLayout& inout_layout);

  // ---- island tools ---------------------------------------------------------------

  PL_MODELINGPLUGIN_DLL void TransformFaces(plArrayPtr<const plUInt32> faces, const plMeshUVTransform& transform, plMeshUVLayout& inout_layout);

  /// \brief UV bounds of the faces.
  PL_MODELINGPLUGIN_DLL void GetBounds(plArrayPtr<const plUInt32> faces, const plMeshUVLayout& layout, plVec2& out_vMin, plVec2& out_vMax);

  struct AlignMode
  {
    enum Enum : plUInt8
    {
      MinU,
      CenterU,
      MaxU,
      MinV,
      CenterV,
      MaxV,
    };
  };

  /// \brief Moves every island of the faces so its bounds line up with the bounds of all of them.
  PL_MODELINGPLUGIN_DLL void Align(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, AlignMode::Enum mode, plMeshUVLayout& inout_layout);

  /// \brief Rotates every island of the faces so its longest boundary edge runs along U or V.
  PL_MODELINGPLUGIN_DLL void Straighten(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout);

  /// \brief Scales the faces uniformly into 0..1 with a small border, keeping their proportions.
  PL_MODELINGPLUGIN_DLL void FitToUnit(plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout);

  /// \brief Scales every island of the faces (around its centre) to the density, in texels per world unit
  /// at the resolution.
  PL_MODELINGPLUGIN_DLL void SetTexelDensity(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, float fTexelsPerUnit, plUInt32 uiResolution, plMeshUVLayout& inout_layout);

  /// \brief Scales every island of the faces to their average density.
  PL_MODELINGPLUGIN_DLL void NormalizeDensity(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout);

  /// \brief Moves (rotates and translates) the islands of the faces so each joins the island across one of
  /// its seams that is not being moved: the shared edge lines up. Islands without such a neighbour stay.
  PL_MODELINGPLUGIN_DLL void Stitch(const plEditableMesh& mesh, plArrayPtr<const plUInt32> faces, plMeshUVLayout& inout_layout);

  // ---- checks ---------------------------------------------------------------------

  PL_MODELINGPLUGIN_DLL void ComputeMetrics(const plEditableMesh& mesh, const plMeshUVLayout& layout, plMeshUVMetrics& out_metrics);

  /// \brief UV units per world unit of a face (square root of the area ratio). Zero for degenerate faces.
  PL_MODELINGPLUGIN_DLL float ComputeFaceDensity(const plEditableMesh& mesh, plUInt32 uiFace, const plMeshUVLayout& layout);

  // ---- storing --------------------------------------------------------------------

  /// \brief Writes the UVs of the listed faces as brush-space maps into the attribute map, one per face id
  /// (all faces carrying an id share its map). Ids whose faces no affine map fits within fTolerance are
  /// left alone and listed in out_failedFaceIds.
  PL_MODELINGPLUGIN_DLL void StoreLayout(const plEditableMesh& mesh, const plMeshUVLayout& layout, plArrayPtr<const plUInt32> faces, plBrushFaceAttributeMap& inout_attributes,
    plDynamicArray<plUInt32>& out_failedFaceIds, float fTolerance = c_fAffineTolerance);

  /// \brief Writes the UVs of the listed faces as per-corner UVs into the mesh itself (ExplicitUV), for
  /// layouts no affine map holds. The mesh must be the one the layout was computed on.
  PL_MODELINGPLUGIN_DLL void StoreCornerUVs(const plMeshUVLayout& layout, plArrayPtr<const plUInt32> faces, plEditableMesh& inout_mesh);
} // namespace plMeshUV

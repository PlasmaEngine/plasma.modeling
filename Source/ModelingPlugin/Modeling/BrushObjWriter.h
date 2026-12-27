#pragma once

#include <ModelingPlugin/Modeling/EditableMesh.h>

#include <Foundation/Strings/StringBuilder.h>

/// \brief One mesh for plBrushObjWriter: render geometry (as plEditableMesh::BuildRenderGeometry makes it),
/// the transform its vertices go through, and the material of each sub-mesh range.
struct PL_MODELINGPLUGIN_DLL plBrushObjMesh
{
  plStringView m_sName;
  const plGeometry* m_pGeometry = nullptr;
  plArrayPtr<const plBrushSubMeshRange> m_Ranges;
  plTransform m_Transform = plTransform::MakeIdentity();
  plArrayPtr<const plUInt32> m_RangeMaterials; ///< per range: index into the material names
};

/// \brief Writes OBJ text in the OBJ convention (right-handed, Y up, texture V up). The inverse of the mesh
/// importer's default transform, so a written file imports back unchanged.
namespace plBrushObjWriter
{
  /// \brief Plasma space (X forward, Y right, Z up) to OBJ space.
  PL_MODELINGPLUGIN_DLL plVec3 ToObj(const plVec3& v);

  /// \brief Flattened axes have no invertible normal transform. Reject them before opening either file.
  inline bool CanExport(const plTransform& transform)
  {
    const plVec3 scale = transform.m_vScale.Abs();
    return transform.IsValid() && plMath::Min(scale.x, scale.y, scale.z) > plMath::SmallEpsilon<float>();
  }

  inline plVec3 TransformNormal(const plTransform& transform, const plVec3& normal)
  {
    // (R S)^-T = R S^-1. Normalize after the inverse scale, including its signs.
    plVec3 n = transform.m_qRotation * normal.CompDiv(transform.m_vScale);
    n.NormalizeIfNotZero(plVec3::MakeAxisZ(), 0.0f).IgnoreResult();
    return n;
  }

  /// \brief The OBJ text: one object per mesh, positions, texture coordinates and normals per vertex, faces
  /// grouped by material ("usemtl m<index>_<name>").
  PL_MODELINGPLUGIN_DLL void Write(plArrayPtr<const plBrushObjMesh> meshes, plArrayPtr<const plString> materialNames, plStringView sMtlFileName, plStringBuilder& out_sObj);
} // namespace plBrushObjWriter

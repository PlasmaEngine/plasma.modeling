#pragma once

#include <ModelingPlugin/ModelingPluginDLL.h>

#include <Foundation/Containers/HashSet.h>
#include <Foundation/Containers/HashTable.h>
#include <Foundation/Types/VariantType.h>
#include <ModelingPlugin/Modeling/EditableMesh.h>

/// \brief Per-face overrides authored on a brush, keyed by face id. They apply on top of whatever produced
/// the mesh (generator, stored mesh, CSG), so a parametric brush can be textured without freezing it.
struct PL_MODELINGPLUGIN_DLL plBrushFaceAttributes
{
  enum Mask : plUInt8
  {
    Slot = PL_BIT(0),
    Flags = PL_BIT(1),
    UV = PL_BIT(2),
    Seams = PL_BIT(3),
  };

  plUInt8 m_uiMask = 0; ///< which of the fields below are set
  plUInt8 m_uiMaterialSlot = 0;
  plUInt8 m_uiFlags = 0; ///< only plBrushFaceFlags::HardEdges is applied
  plBrushFaceUV m_UV;

  /// \brief With Mask::Seams: the faces this face is cut from in UV space, ascending. Each seam is stored once,
  /// on the lower of its two face ids (see plBrushSeams).
  plSmallArray<plUInt32, 2> m_SeamFaceIds;
};

using plBrushFaceAttributeMap = plHashTable<plUInt32, plBrushFaceAttributes>;

namespace plBrushFaceAttributeCodec
{
  /// \brief Decodes the FaceData blob. Reads v1 (slot only), v2 and v3 (brush-space maps, seams); unknown
  /// versions and damaged data give an empty map.
  PL_MODELINGPLUGIN_DLL void Parse(const plDataBuffer& data, plBrushFaceAttributeMap& out_attributes);

  /// \brief Encodes the map, sorted by face id. Writes v2 unless a brush-space map or a seam needs v3, so
  /// blobs of brushes without UV-tool data keep their bytes.
  PL_MODELINGPLUGIN_DLL void Write(const plBrushFaceAttributeMap& attributes, plDataBuffer& out_data);

  /// \brief Applies the overrides to every face with a matching id.
  PL_MODELINGPLUGIN_DLL void Apply(const plBrushFaceAttributeMap& attributes, plEditableMesh& inout_mesh);
} // namespace plBrushFaceAttributeCodec

/// \brief UV seams of a brush. A seam is the shared boundary of two faces, named by their face ids, so seams
/// survive parameter changes, CSG and cutter moves the way per-face overrides do. Edges between pieces of
/// one face id can never be seams.
namespace plBrushSeams
{
  /// \brief The key of the seam between two faces (order does not matter).
  inline plUInt64 MakeKey(plUInt32 uiFaceIdA, plUInt32 uiFaceIdB)
  {
    const plUInt32 uiLow = plMath::Min(uiFaceIdA, uiFaceIdB);
    const plUInt32 uiHigh = plMath::Max(uiFaceIdA, uiFaceIdB);
    return (static_cast<plUInt64>(uiHigh) << 32) | uiLow;
  }

  inline plUInt32 GetLow(plUInt64 uiKey) { return static_cast<plUInt32>(uiKey & 0xFFFFFFFFu); }
  inline plUInt32 GetHigh(plUInt64 uiKey) { return static_cast<plUInt32>(uiKey >> 32); }

  /// \brief Every seam of the map.
  PL_MODELINGPLUGIN_DLL void Gather(const plBrushFaceAttributeMap& attributes, plHashSet<plUInt64>& out_seams);

  PL_MODELINGPLUGIN_DLL bool Has(const plBrushFaceAttributeMap& attributes, plUInt32 uiFaceIdA, plUInt32 uiFaceIdB);

  /// \brief Marks or clears one seam. Returns true when that changed anything.
  PL_MODELINGPLUGIN_DLL bool Set(plBrushFaceAttributeMap& inout_attributes, plUInt32 uiFaceIdA, plUInt32 uiFaceIdB, bool bSeam);

  /// \brief Replaces every seam of the map with the given set.
  PL_MODELINGPLUGIN_DLL void Replace(plBrushFaceAttributeMap& inout_attributes, const plHashSet<plUInt64>& seams);
} // namespace plBrushSeams

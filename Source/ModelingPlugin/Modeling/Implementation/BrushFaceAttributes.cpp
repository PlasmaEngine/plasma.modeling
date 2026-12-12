#include <ModelingPlugin/ModelingPluginPCH.h>

#include <Foundation/IO/MemoryStream.h>
#include <ModelingPlugin/Modeling/BrushFaceAttributes.h>

namespace
{
  // v1: (faceId u32, slot u8) pairs. v2: faceId u32, mask u8, then the masked fields.
  // v3: v2 plus a brush-space byte after each UV, and the Seams field (u16 count, then face ids).
  constexpr plUInt8 c_uiFaceDataVersion = 3;
  constexpr plUInt8 c_uiFaceDataVersionWithoutUVTools = 2;
  constexpr plUInt32 c_uiMaxEntries = 1024 * 1024;
  constexpr plUInt32 c_uiMaxSeamsPerFace = 4096;

  bool NeedsVersion3(const plBrushFaceAttributes& attr)
  {
    if ((attr.m_uiMask & plBrushFaceAttributes::Seams) != 0 && !attr.m_SeamFaceIds.IsEmpty())
      return true;

    return (attr.m_uiMask & plBrushFaceAttributes::UV) != 0 && attr.m_UV.m_bBrushSpace;
  }
} // namespace

void plBrushFaceAttributeCodec::Parse(const plDataBuffer& data, plBrushFaceAttributeMap& out_attributes)
{
  out_attributes.Clear();

  if (data.IsEmpty())
    return;

  plRawMemoryStreamReader reader(data.GetData(), data.GetCount());

  bool bOk = true;
  auto read = [&](auto& value)
  {
    if (bOk && reader.ReadBytes(&value, sizeof(value)) != sizeof(value))
      bOk = false;
  };

  plUInt8 uiVersion = 0;
  read(uiVersion);

  if (uiVersion == 0 || uiVersion > c_uiFaceDataVersion)
    return;

  plUInt32 uiCount = 0;
  read(uiCount);

  if (!bOk || uiCount > c_uiMaxEntries)
    return;

  out_attributes.Reserve(uiCount);

  for (plUInt32 i = 0; i < uiCount && bOk; ++i)
  {
    plUInt32 uiFaceId = 0;
    read(uiFaceId);

    plBrushFaceAttributes attr;

    if (uiVersion == 1)
    {
      read(attr.m_uiMaterialSlot);
      attr.m_uiMask = plBrushFaceAttributes::Slot;
    }
    else
    {
      read(attr.m_uiMask);

      if (attr.m_uiMask & plBrushFaceAttributes::Slot)
        read(attr.m_uiMaterialSlot);

      if (attr.m_uiMask & plBrushFaceAttributes::Flags)
        read(attr.m_uiFlags);

      if (attr.m_uiMask & plBrushFaceAttributes::UV)
      {
        read(attr.m_UV.m_vUAxis);
        read(attr.m_UV.m_vVAxis);
        read(attr.m_UV.m_vOffset);
        read(attr.m_UV.m_vScale);

        float fRotation = 0.0f;
        read(fRotation);
        attr.m_UV.m_Rotation = plAngle::MakeFromRadian(fRotation);

        plUInt8 uiWorldAligned = 1;
        read(uiWorldAligned);
        attr.m_UV.m_bWorldAligned = uiWorldAligned != 0;

        if (uiVersion >= 3)
        {
          plUInt8 uiBrushSpace = 0;
          read(uiBrushSpace);
          attr.m_UV.m_bBrushSpace = uiBrushSpace != 0;
        }
      }

      if (uiVersion >= 3 && (attr.m_uiMask & plBrushFaceAttributes::Seams))
      {
        plUInt16 uiSeams = 0;
        read(uiSeams);

        if (uiSeams > c_uiMaxSeamsPerFace)
          bOk = false;

        for (plUInt32 s = 0; s < uiSeams && bOk; ++s)
        {
          plUInt32 uiOther = 0;
          read(uiOther);
          attr.m_SeamFaceIds.PushBack(uiOther);
        }
      }
      else
      {
        // a v2 blob cannot carry seams
        attr.m_uiMask &= ~plBrushFaceAttributes::Seams;
      }
    }

    if (bOk)
    {
      out_attributes[uiFaceId] = attr;
    }
  }

  if (!bOk)
  {
    out_attributes.Clear();
  }
}

void plBrushFaceAttributeCodec::Write(const plBrushFaceAttributeMap& attributes, plDataBuffer& out_data)
{
  out_data.Clear();

  if (attributes.IsEmpty())
    return;

  // sorted by face id: identical overrides always produce identical bytes (stable content hashes)
  plDynamicArray<plUInt32> faceIds;
  faceIds.Reserve(attributes.GetCount());

  bool bVersion3 = false;

  for (auto it : attributes)
  {
    plUInt8 uiMask = it.Value().m_uiMask;

    if (it.Value().m_SeamFaceIds.IsEmpty())
      uiMask &= ~plBrushFaceAttributes::Seams;

    if (uiMask != 0)
    {
      faceIds.PushBack(it.Key());
      bVersion3 |= NeedsVersion3(it.Value());
    }
  }

  if (faceIds.IsEmpty())
    return;

  faceIds.Sort();

  const plUInt8 uiVersion = bVersion3 ? c_uiFaceDataVersion : c_uiFaceDataVersionWithoutUVTools;

  plDefaultMemoryStreamStorage storage;
  plMemoryStreamWriter writer(&storage);

  writer << uiVersion;
  writer << faceIds.GetCount();

  for (plUInt32 uiFaceId : faceIds)
  {
    const plBrushFaceAttributes& attr = *attributes.GetValue(uiFaceId);

    plUInt8 uiMask = attr.m_uiMask;

    if (attr.m_SeamFaceIds.IsEmpty() || uiVersion < 3)
      uiMask &= ~plBrushFaceAttributes::Seams;

    writer << uiFaceId;
    writer << uiMask;

    if (uiMask & plBrushFaceAttributes::Slot)
      writer << attr.m_uiMaterialSlot;

    if (uiMask & plBrushFaceAttributes::Flags)
      writer << attr.m_uiFlags;

    if (uiMask & plBrushFaceAttributes::UV)
    {
      writer << attr.m_UV.m_vUAxis;
      writer << attr.m_UV.m_vVAxis;
      writer << attr.m_UV.m_vOffset;
      writer << attr.m_UV.m_vScale;
      writer << attr.m_UV.m_Rotation.GetRadian();
      writer << static_cast<plUInt8>(attr.m_UV.m_bWorldAligned ? 1 : 0);

      if (uiVersion >= 3)
        writer << static_cast<plUInt8>(attr.m_UV.m_bBrushSpace ? 1 : 0);
    }

    if (uiMask & plBrushFaceAttributes::Seams)
    {
      writer << static_cast<plUInt16>(attr.m_SeamFaceIds.GetCount());

      for (plUInt32 uiOther : attr.m_SeamFaceIds)
        writer << uiOther;
    }
  }

  out_data.SetCountUninitialized(storage.GetStorageSize32());

  plRawMemoryStreamWriter rawWriter(out_data.GetData(), out_data.GetCount());
  storage.CopyToStream(rawWriter).IgnoreResult();
}

void plBrushFaceAttributeCodec::Apply(const plBrushFaceAttributeMap& attributes, plEditableMesh& inout_mesh)
{
  if (attributes.IsEmpty())
    return;

  for (plBrushFace& face : inout_mesh.m_Faces)
  {
    const plBrushFaceAttributes* pAttr = attributes.GetValue(face.m_uiFaceId);

    if (pAttr == nullptr)
      continue;

    if (pAttr->m_uiMask & plBrushFaceAttributes::Slot)
      face.m_uiMaterialSlot = pAttr->m_uiMaterialSlot;

    if (pAttr->m_uiMask & plBrushFaceAttributes::Flags)
      face.m_uiFlags = static_cast<plUInt8>((face.m_uiFlags & ~plBrushFaceFlags::HardEdges) | (pAttr->m_uiFlags & plBrushFaceFlags::HardEdges));

    if (pAttr->m_uiMask & plBrushFaceAttributes::UV)
    {
      face.m_UV = pAttr->m_UV;

      // an authored projection replaces imported per-corner UVs
      face.m_uiFlags &= ~(plBrushFaceFlags::ExplicitUV | plBrushFaceFlags::UVStale);
    }
  }
}

//////////////////////////////////////////////////////////////////////////
// seams

void plBrushSeams::Gather(const plBrushFaceAttributeMap& attributes, plHashSet<plUInt64>& out_seams)
{
  out_seams.Clear();

  for (auto it : attributes)
  {
    if ((it.Value().m_uiMask & plBrushFaceAttributes::Seams) == 0)
      continue;

    for (plUInt32 uiOther : it.Value().m_SeamFaceIds)
    {
      out_seams.Insert(MakeKey(it.Key(), uiOther));
    }
  }
}

bool plBrushSeams::Has(const plBrushFaceAttributeMap& attributes, plUInt32 uiFaceIdA, plUInt32 uiFaceIdB)
{
  const plUInt32 uiLow = plMath::Min(uiFaceIdA, uiFaceIdB);
  const plUInt32 uiHigh = plMath::Max(uiFaceIdA, uiFaceIdB);

  const plBrushFaceAttributes* pAttr = attributes.GetValue(uiLow);
  return pAttr != nullptr && (pAttr->m_uiMask & plBrushFaceAttributes::Seams) != 0 && pAttr->m_SeamFaceIds.Contains(uiHigh);
}

bool plBrushSeams::Set(plBrushFaceAttributeMap& inout_attributes, plUInt32 uiFaceIdA, plUInt32 uiFaceIdB, bool bSeam)
{
  if (uiFaceIdA == uiFaceIdB)
    return false;

  const plUInt32 uiLow = plMath::Min(uiFaceIdA, uiFaceIdB);
  const plUInt32 uiHigh = plMath::Max(uiFaceIdA, uiFaceIdB);

  if (bSeam)
  {
    plBrushFaceAttributes& attr = inout_attributes[uiLow];

    if (attr.m_SeamFaceIds.Contains(uiHigh))
      return false;

    // kept ascending, so equal seam sets always write equal bytes
    plUInt32 uiInsertAt = 0;
    while (uiInsertAt < attr.m_SeamFaceIds.GetCount() && attr.m_SeamFaceIds[uiInsertAt] < uiHigh)
      ++uiInsertAt;

    attr.m_SeamFaceIds.InsertAt(uiInsertAt, uiHigh);
    attr.m_uiMask |= plBrushFaceAttributes::Seams;
    return true;
  }

  plBrushFaceAttributes* pAttr = inout_attributes.GetValue(uiLow);

  if (pAttr == nullptr || !pAttr->m_SeamFaceIds.RemoveAndCopy(uiHigh))
    return false;

  if (pAttr->m_SeamFaceIds.IsEmpty())
  {
    pAttr->m_uiMask &= ~plBrushFaceAttributes::Seams;

    if (pAttr->m_uiMask == 0)
      inout_attributes.Remove(uiLow);
  }

  return true;
}

void plBrushSeams::Replace(plBrushFaceAttributeMap& inout_attributes, const plHashSet<plUInt64>& seams)
{
  plDynamicArray<plUInt32> emptied;

  for (auto it : inout_attributes)
  {
    it.Value().m_SeamFaceIds.Clear();
    it.Value().m_uiMask &= ~plBrushFaceAttributes::Seams;

    if (it.Value().m_uiMask == 0)
      emptied.PushBack(it.Key());
  }

  for (plUInt32 uiFaceId : emptied)
    inout_attributes.Remove(uiFaceId);

  // ascending keys give ascending per-face lists
  plDynamicArray<plUInt64> sorted;
  sorted.Reserve(seams.GetCount());
  for (plUInt64 uiKey : seams)
    sorted.PushBack(uiKey);
  sorted.Sort();

  for (plUInt64 uiKey : sorted)
  {
    Set(inout_attributes, GetLow(uiKey), GetHigh(uiKey), true);
  }
}


PL_STATICLINK_FILE(ModelingPlugin, ModelingPlugin_Modeling_Implementation_BrushFaceAttributes);

#pragma once

#include <cstdint>

/// Reader limits, slot width and scene bake admission. Check each addition before allocating a merged result.
namespace plBrushBakePolicy
{
  constexpr std::uint32_t MaxVertices = 4 * 1024 * 1024;
  constexpr std::uint32_t MaxFaces = 4 * 1024 * 1024;
  constexpr std::uint32_t MaxMaterials = 256;
  constexpr std::uint64_t MaxBytes = UINT32_MAX - 64ull;

  constexpr bool CanAppend(std::uint32_t used, std::uint32_t adding, std::uint32_t limit)
  {
    return used <= limit && adding <= limit - used;
  }

  constexpr bool CanAddMaterial(std::uint32_t used) { return used < MaxMaterials; }

  /// v3 has a 17-byte header and trailer, 12 bytes per vertex, 10 per shell, 54 per face,
  /// a four-byte index per corner and optionally two more floats per corner.
  constexpr std::uint64_t PayloadBytes(std::uint32_t vertices, std::uint32_t faces, std::uint32_t shells)
  {
    return 12ull * vertices + 54ull * faces + 10ull * shells;
  }

  constexpr std::uint64_t CornerBytes(std::uint32_t corners, bool explicitUVs)
  {
    return (explicitUVs ? 12ull : 4ull) * corners;
  }

  constexpr std::uint64_t HeaderBytes = 17;

  /// Prefab instances supply collision to the scene cook, but the world writer serializes their source prefab.
  template <class Component, class Name>
  bool IsEligible(const Component& component, bool includePrefabGeometry, const Name& editor, const Name& excluded)
  {
    if (!component.IsActiveAndInitialized() || (!includePrefabGeometry && component.WasCreatedByPrefab()) || !component.GetOwner())
      return false;

    for (auto* owner = component.GetOwner(); owner; owner = owner->GetParent())
    {
      if (!owner->IsActive() || (!includePrefabGeometry && owner->WasCreatedByPrefab()) ||
          owner->GetTags().IsSetByName(editor) || owner->GetTags().IsSetByName(excluded))
        return false;
    }
    return true;
  }
} // namespace plBrushBakePolicy

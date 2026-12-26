#pragma once

#include <cstdint>

namespace plBrushImportLimits
{
  // Editable mesh v3 stores per-face slots in one byte and accepts up to 4M vertices or faces.
  constexpr std::uint32_t MaxElements = 4 * 1024 * 1024;
  constexpr std::uint32_t MaxMaterials = 256;

  constexpr bool Fits(std::uint32_t slot, std::uint32_t first, std::uint32_t count, std::uint32_t available, std::uint32_t previous)
  {
    return slot < MaxMaterials && first <= available && count <= available - first && previous <= MaxElements && count <= MaxElements - previous;
  }
} // namespace plBrushImportLimits

/// One undo step. The first failed command exits the operation and cancels all earlier changes.
/// History can be the scene's command history or the asset's command accessor.
template <typename History>
class plBrushExportTransaction
{
public:
  plBrushExportTransaction(History& history, const char* szLabel)
    : m_History(history)
  {
    m_History.StartTransaction(szLabel);
  }

  plBrushExportTransaction(const plBrushExportTransaction&) = delete;
  plBrushExportTransaction& operator=(const plBrushExportTransaction&) = delete;

  ~plBrushExportTransaction()
  {
    if (!m_bCommitted)
      m_History.CancelTransaction();
  }

  void Commit()
  {
    m_History.FinishTransaction();
    m_bCommitted = true;
  }

private:
  History& m_History;
  bool m_bCommitted = false;
};

// Standalone. Build with a C++17 compiler and the package Source directory on the include path.
#include <EditorPluginModeling/Brush/BrushExportTransaction.h>
#include <cassert>

static_assert(plBrushImportLimits::Fits(255, 0, 1, 1, plBrushImportLimits::MaxElements - 1));
static_assert(!plBrushImportLimits::Fits(256, 0, 1, 1, 0));
static_assert(!plBrushImportLimits::Fits(255, 0, 1, 1, plBrushImportLimits::MaxElements));
static_assert(!plBrushImportLimits::Fits(0, UINT32_MAX, 1, UINT32_MAX, 0));
static_assert(!plBrushImportLimits::Fits(0, 4, 2, 5, 0));

struct History
{
  int before = 0, current = 17, committed = 0, cancelled = 0;
  void StartTransaction(const char*) { before = current; }
  void CancelTransaction()
  {
    current = before;
    ++cancelled;
  }
  void FinishTransaction() { ++committed; }
};

static void Replace(History& history, int failAt)
{
  plBrushExportTransaction transaction(history, "Replace");
  for (int command = 0; command < 12; ++command)
  {
    if (command == failAt)
      return;
    ++history.current;
  }
  transaction.Commit();
}

int main()
{
  for (int failure = 0; failure < 12; ++failure)
  {
    History history;
    Replace(history, failure);
    assert(history.current == 17 && history.committed == 0 && history.cancelled == 1);
    Replace(history, -1);
    assert(history.current == 29 && history.committed == 1 && history.cancelled == 1);
  }
}

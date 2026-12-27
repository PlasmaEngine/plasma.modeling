// Standalone C++17 regression test. Include the package Source directory.
#include <ModelingPlugin/Modeling/BrushBakePolicy.h>
#include <cassert>
#include <string_view>

using namespace plBrushBakePolicy;

static_assert(CanAppend(MaxVertices - 1, 1, MaxVertices));
static_assert(!CanAppend(MaxVertices, 1, MaxVertices));
static_assert(!CanAppend(1, UINT32_MAX, MaxFaces));
static_assert(!CanAppend(MaxFaces + 1, 0, MaxFaces));
static_assert(CanAddMaterial(255) && !CanAddMaterial(256));
static_assert(HeaderBytes + PayloadBytes(8, 6, 1) + 6 * CornerBytes(4, false) == 543);
static_assert(HeaderBytes + PayloadBytes(8, 6, 1) + 6 * CornerBytes(4, true) == 735);
static_assert(CornerBytes(65535, true) * MaxFaces > MaxBytes);

struct Node
{
  const Node* parent = nullptr;
  bool active = true, generated = false;
  std::string_view tag;

  bool IsSetByName(std::string_view name) const { return tag == name; }
  bool IsActive() const { return active; }
  bool WasCreatedByPrefab() const { return generated; }
  const Node& GetTags() const { return *this; }
  const Node* GetParent() const { return parent; }
};

struct Brush
{
  const Node* owner = nullptr;
  bool ready = true, generated = false;
  const Node* GetOwner() const { return owner; }
  bool IsActiveAndInitialized() const { return ready; }
  bool WasCreatedByPrefab() const { return generated; }
};

static bool eligible(const Brush& b, bool staticCollision = false)
{
  return IsEligible(b, staticCollision, std::string_view("Editor"), std::string_view("Exclude From Export"));
}

int main()
{
  Node group, child;
  child.parent = &group;
  Brush brush{&child};
  assert(eligible(brush));
  assert(!eligible(Brush{}));
  brush.ready = false;
  assert(!eligible(brush, true));
  brush.ready = true;
  brush.generated = true;
  assert(!eligible(brush) && eligible(brush, true));
  brush.generated = false;
  for (Node* node : {&child, &group})
  {
    node->active = false;
    assert(!eligible(brush) && !eligible(brush, true));
    node->active = true;
    node->generated = true;
    assert(!eligible(brush) && eligible(brush, true));
    node->generated = false;
    for (const char* tag : {"Editor", "Exclude From Export"})
    {
      node->tag = tag;
      assert(!eligible(brush) && !eligible(brush, true));
    }
    node->tag = "Gameplay";
    assert(eligible(brush));
  }
}

// Arcs that lead back to their own prim, its descendants or its ancestors must be ignored by every composed query of
// the usd::Stage API instead of being followed without end (parity_arc_cycles.usda).
#include "freeusd/io/usda.hpp"
#include "freeusd/sdf/layer.hpp"
#include "freeusd/usd/prim.hpp"
#include "freeusd/usd/stage.hpp"

#include <cstdio>
#include <string>
#include <vector>

using freeusd::sdf::Layer;
using freeusd::sdf::Path;
using freeusd::tf::Token;
using freeusd::usd::Stage;

#define CHECK(x)                                                   \
  do {                                                             \
    if (!(x)) {                                                    \
      std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
      return 1;                                                    \
    }                                                              \
  } while (0)

namespace {

double Read(const Stage& stage, const char* prim, const char* name) {
  freeusd::vt::Value v;
  double d = -1;
  return stage.ReadFieldAtEvaluatedTime(Path::FromString(prim), Token(name), 1.0, &v) && v.GetDouble(&d) ? d : -1;
}

// Queries with no answer visit every arc, which is where a missed cycle would hang.
void QueryEverything(const Stage& stage, const Path& p) {
  freeusd::vt::Value v;
  std::string name;
  std::vector<Path> targets;
  stage.ReadFieldAtEvaluatedTime(p, Token("absent"), 1.0, &v);
  stage.ReadRelationship(p, Token("absent"), &targets);
  stage.PrimPathInUse(p);
  stage.ResolvePrimKind(p);
  stage.ResolveHasPrimKind(p);
  stage.ResolvePrimActive(p);
  stage.ResolveHasPrimActiveOpinion(p);
  stage.ResolvePrimSpecifierKind(p);
  stage.GetComposedPrimCustomData(p, "absent", &v);
  stage.PrimCustomDataKeyInAnyLayer(p, "absent");
  stage.ListComposedPrimCustomDataKeys(p);
  stage.GetComposedPrimVariantSelection(p, "absent", &name);
  stage.PrimVariantSelectionSetInAnyLayer(p, "absent");
  stage.ListComposedPrimVariantSelectionSets(p);
  stage.ListComposedPrimVariantSetNames(p);
  stage.PrimVariantSetDeclaredInAnyLayer(p, "absent");
  stage.GetComposedPrimVariantNames(p, "absent");
  stage.ListComposedFieldNames(p);
  stage.GetChildren(p);
}

int CheckFixture(const std::string& name, const std::vector<std::string>& expected) {
  std::string err;
  auto stage = Stage::OpenFromRootFile(std::string(FREEUSD_TEST_FIXTURES_DIR) + "/" + name,
                                       freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
  CHECK(stage);
  std::vector<std::string> paths;
  for (const Path& p : stage->ListComposedPrimPaths()) {
    if (p.IsAbsoluteRootPath()) {
      continue;
    }
    paths.push_back(p.GetString());
    QueryEverything(*stage, p);
    QueryEverything(*stage, p.AppendChild(Token("Absent")));
  }
  CHECK(paths == expected);
  return 0;
}

}  // namespace

int main() {
  if (CheckFixture("parity_arc_cycles.usda",
                   {"/Base", "/Base/Other", "/Base/Part", "/FileGrow", "/FileGrow/Child", "/FileSelf",
                    "/FileSelf/Child", "/GrowA", "/GrowA/D", "/GrowB", "/GrowB/C", "/Shared", "/Shared/Other",
                    "/Shared/Part", "/ToChild", "/ToChild/Child", "/ToChild/Child/Leaf", "/ToParent",
                    "/ToParent/Child", "/Up", "/Up/Child", "/UpClass", "/UpClass/Child", "/Uses", "/Uses/Other",
                    "/Uses/Part"})) {
    return 1;
  }
  if (CheckFixture("parity_variant_set_blocks_cycle.usda",
                   {"/Inherits", "/Inherits/Child", "/Inherits/Child/Leaf", "/Self", "/Self/Child"})) {
    return 1;
  }

  std::string err;
  auto stage = Stage::OpenFromRootFile(std::string(FREEUSD_TEST_FIXTURES_DIR) + "/parity_arc_cycles.usda",
                                       freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
  CHECK(stage);
  // Arcs that are not cycles still contribute, also when one is followed twice for different prims.
  CHECK(Read(*stage, "/FileGrow", "fromChild") == 5);
  CHECK(Read(*stage, "/Up/Child", "fromClass") == 4);
  CHECK(Read(*stage, "/Uses", "d") == 7);
  CHECK(Read(*stage, "/Uses/Part", "own") == 1);
  CHECK(Read(*stage, "/Uses/Part", "fromOther") == 2);

  // An inherited connection may lead back below the inheriting prim, through the same arc again.
  auto wired = Layer::NewAnonymous("wired.usda");
  CHECK(freeusd::io::usda::LoadFromString(
            "#usda 1.0\n"
            "def \"Wired\"\n{\n  double x.connect = </Wire/Sub.x>\n  def \"Sub\"\n  {\n    double x = 3\n  }\n}\n"
            "def \"Wire\" (\n  prepend inherits = </Wired>\n)\n{\n}\n",
            wired)
            .ok);
  CHECK(Read(*Stage::AttachRootLayer(wired), "/Wire", "x") == 3);

  // A connection that leads back to itself through an arc has no value.
  auto loop = Layer::NewAnonymous("loop.usda");
  CHECK(freeusd::io::usda::LoadFromString(
            "#usda 1.0\n"
            "def \"A\" (\n  prepend inherits = </B>\n)\n{\n}\n"
            "def \"B\"\n{\n  double x.connect = </A.x>\n}\n",
            loop)
            .ok);
  CHECK(Read(*Stage::AttachRootLayer(loop), "/A", "x") == -1);
  return 0;
}

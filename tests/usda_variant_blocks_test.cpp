// Standard `variantSet "x" = { "a" { ... } }` blocks through the sdf::Layer / usd::Stage API.
#include "freeusd/sdf/layer.hpp"
#include "freeusd/io/usda.hpp"
#include "freeusd/usd/stage.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

using freeusd::sdf::Layer;
using freeusd::sdf::Path;
using freeusd::tf::Token;
using freeusd::usd::Stage;

#define CHECK(x)                                                     \
  do {                                                               \
    if (!(x)) {                                                      \
      std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);   \
      return 1;                                                      \
    }                                                                \
  } while (0)

namespace {

const Path kCar = Path::FromString("/Car");
const Path kSurface = Path::FromString("/Car/Looks/Paint/Surface");
const Path kFlakes = Path::FromString("/Car/Looks/Paint/Flakes");

bool Read(const Stage& stage, const Path& prim, const char* name, double* out) {
  freeusd::vt::Value v;
  return stage.ReadFieldAtEvaluatedTime(prim, Token(name), 1.0, &v) && v.GetDouble(out);
}

bool Lists(const Stage& stage, const Path& prim) {
  const auto paths = stage.ListComposedPrimPaths();
  return std::find(paths.begin(), paths.end(), prim) != paths.end();
}

int CheckStage(const Stage& stage) {
  double d = 0;
  CHECK(stage.GetComposedPrimVariantNames(kCar, "paint") == (std::vector<std::string>{"red", "blue-2"}));
  CHECK(stage.GetComposedPrimVariantNames(kCar, "trim") == (std::vector<std::string>{"base", "sport"}));
  // Overs and new prims nested inside the selected variant.
  CHECK(Read(stage, kSurface, "hue", &d) && d == 1.0);
  CHECK(Read(stage, kSurface, "roughness", &d) && d == 0.5);  // the prim's own opinion is stronger
  CHECK(stage.PrimPathInUse(kFlakes) && Lists(stage, kFlakes));
  CHECK(Read(stage, kFlakes, "density", &d) && d == 3.0);
  // A reference in the variant's own metadata.
  CHECK(Read(stage, kCar, "rideHeight", &d) && d == 0.1);
  CHECK(Read(stage, kCar, "downforce", &d) && d == 7.0);
  CHECK(Lists(stage, Path::FromString("/Car/Wing/Flap")));
  CHECK(Read(stage, Path::FromString("/Car/Wing/Flap"), "angle", &d) && d == 12.0);
  return 0;
}

int CheckRejected(const std::string& body, std::size_t line) {
  auto layer = Layer::NewAnonymous("bad.usda");
  const auto r = freeusd::io::usda::LoadFromString("#usda 1.0\ndef \"P\"\n{\n" + body + "\n}\n", layer);
  if (r.ok || r.line != line) {
    std::fprintf(stderr, "expected an error on line %zu, got ok=%d line=%zu %s\nfor: %s\n", line, r.ok ? 1 : 0, r.line,
                 r.message.c_str(), body.c_str());
    return 1;
  }
  return 0;
}

}  // namespace

int main() {
  const std::string path = std::string(FREEUSD_TEST_FIXTURES_DIR) + "/parity_variant_set_blocks.usda";
  std::string err;
  auto stage = Stage::OpenFromRootFile(path, freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
  if (!stage) {
    std::fprintf(stderr, "open failed: %s\n", err.c_str());
    return 1;
  }
  if (CheckStage(*stage)) return 1;
  // Type names authored inside a variant, or across the variant's reference (a stage opened from
  // a file reads them from the composition engine; in-memory layers keep variant bodies as text).
  CHECK(stage->ResolvePrimKind(kFlakes).GetText() == "Shader");
  CHECK(stage->ResolvePrimKind(Path::FromString("/Car/Wing")).GetText() == "Scope");

  auto layer = Layer::NewAnonymous(path);
  CHECK(freeusd::io::usda::LoadFromFile(path, layer).ok);

  // Without a backing file every read goes through the layer, not the composition engine.
  if (CheckStage(*Stage::AttachRootLayer(layer))) return 1;

  // Switching the selection swaps the nested opinions.
  layer->SetPrimVariantSelectionEntry(kCar, "paint", "blue-2");
  layer->SetPrimVariantSelectionEntry(kCar, "trim", "base");
  auto blue = Stage::AttachRootLayer(layer);
  double d = 0;
  CHECK(Read(*blue, kSurface, "hue", &d) && d == 2.0);
  CHECK(!blue->PrimPathInUse(kFlakes) && !Lists(*blue, kFlakes));
  CHECK(!Read(*blue, kCar, "downforce", &d));

  // Saving keeps every variant, and the text is standard USDA that the strict importer accepts.
  layer->SetPrimVariantSelectionEntry(kCar, "paint", "red");
  layer->SetPrimVariantSelectionEntry(kCar, "trim", "sport");
  const std::string saved = freeusd::io::usda::SaveToString(*layer);
  auto again = Layer::NewAnonymous(path);
  const auto reparsed = freeusd::io::usda::LoadFromString(saved, again);
  if (!reparsed.ok) {
    std::fprintf(stderr, "line %zu: %s\n%s\n", reparsed.line, reparsed.message.c_str(), saved.c_str());
    return 1;
  }
  if (CheckStage(*Stage::AttachRootLayer(again))) return 1;
  std::vector<std::uint8_t> crate;
  const auto encoded = freeusd::io::usda::SaveToCrate(*layer, &crate);
  if (!encoded.ok) {
    std::fprintf(stderr, "line %zu: %s\n%s\n", encoded.line, encoded.message.c_str(), saved.c_str());
    return 1;
  }
  auto from_crate = Layer::NewAnonymous(path);
  CHECK(freeusd::io::usda::LoadFromBytes(std::string(crate.begin(), crate.end()), from_crate).ok);
  if (CheckStage(*Stage::AttachRootLayer(from_crate))) return 1;

  // Compact and empty forms.
  auto small = Layer::NewAnonymous("small.usda");
  CHECK(freeusd::io::usda::LoadFromString(
            "#usda 1.0\ndef \"P\" (variantSets = \"v\")\n{\n  variantSet \"v\" = { \"a\" {} \"b\" { double x = 1 } }\n"
            "  variantSet \"none\" = {\n  }\n  double y = 2\n}\n",
            small)
            .ok);
  const Path p = Path::FromString("/P");
  CHECK(small->ListPrimVariantNames(p, "v").size() == 2 && small->ListPrimVariantNames(p, "none").empty());
  CHECK(small->ListFieldNames(p) == std::vector<std::string>{"y"});

  // Cyclic arcs, directly or from inside a variant, must not recurse forever.
  auto cyclic = Stage::OpenFromRootFile(std::string(FREEUSD_TEST_FIXTURES_DIR) + "/parity_variant_set_blocks_cycle.usda",
                                        freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
  CHECK(cyclic);
  CHECK(Lists(*cyclic, Path::FromString("/Self/Child")));
  CHECK(Lists(*cyclic, Path::FromString("/Inherits/Child/Leaf")));

  // Reference parameters spread over lines and half quaternions load (the importer reads them).
  auto params = Layer::NewAnonymous("params.usda");
  CHECK(freeusd::io::usda::LoadFromString("#usda 1.0\ndef \"P\" (\n    references = @./asset.usda@</T> (\n"
                                          "        offset = 1\n    )\n)\n{\n    quath q = (0.7071, 0, 0.7071, 0)\n}\n",
                                          params)
            .ok);
  {
    const auto refs = params->ListPrimReferences(Path::FromString("/P"));
    CHECK(refs.size() == 1 && refs[0].asset_path == "./asset.usda" && refs[0].prim_path &&
          refs[0].prim_path->GetText() == "/T");
  }

  // Malformed blocks fail with the line they are on.
  if (CheckRejected("variantSet \"v\" = {\n  \"a\" {", 4)) return 1;
  if (CheckRejected("variantSet \"v\" {\n}", 4)) return 1;
  if (CheckRejected("variantSet \"v\" = {\n  \"a\" {\n  }\n  oops {\n  }\n}", 7)) return 1;
  if (CheckRejected("variantSet \"v\" = {\n  \"a\"\n}", 6)) return 1;
  if (CheckRejected("variantSet \"v\" = {\n} double x = 1", 5)) return 1;
  return 0;
}

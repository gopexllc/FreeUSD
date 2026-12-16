/* SPDX-License-Identifier: MIT */
// Opens spec-conformant .usdc scenes through usd::Stage (crate -> USDA bridge) and checks
// composed results.
//
// Fixtures parity_crate_scene.usdc and parity_crate_scene_sub.usdc are written by this test
// from the documents below; set FREEUSD_REGENERATE_FIXTURES=1 to rewrite them.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "freeusd/sdf/path.hpp"
#include "freeusd/usd/stage.hpp"
#include "freeusd/usdGeom/mesh.hpp"
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/writer.hpp"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

using namespace freeusd::usdc;
using freeusd::sdf::Path;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                                 \
    }                                                                               \
  } while (0)

std::string fixture(const char* name) { return std::string(FREEUSD_TEST_FIXTURES_DIR) + "/" + name; }

Value tok(const std::string& s) {
  Value v;
  v.type = ValueType::Token;
  v.strings = {s};
  return v;
}
Value toks(ValueType t, std::vector<std::string> s) {
  Value v;
  v.type = t;
  v.strings = std::move(s);
  return v;
}
Value spec_def() {
  Value v;
  v.type = ValueType::Specifier;
  v.ints = {0};
  return v;
}
Value real(ValueType t, std::vector<double> x, bool array = false) {
  Value v;
  v.type = t;
  v.is_array = array;
  v.reals = std::move(x);
  return v;
}

Spec prim(const std::string& path, const std::string& type, std::vector<std::string> children,
          std::vector<std::string> props) {
  Spec s;
  s.path = path;
  s.form = SpecForm::Prim;
  s.fields.push_back({"specifier", spec_def()});
  if (!type.empty()) s.fields.push_back({"typeName", tok(type)});
  if (!children.empty()) s.fields.push_back({"primChildren", toks(ValueType::TokenVector, children)});
  if (!props.empty()) s.fields.push_back({"properties", toks(ValueType::TokenVector, props)});
  return s;
}

Spec attribute(const std::string& path, const std::string& type_name, Value def) {
  Spec s;
  s.path = path;
  s.form = SpecForm::Attribute;
  s.fields.push_back({"typeName", tok(type_name)});
  if (def.type != ValueType::Invalid) s.fields.push_back({"default", std::move(def)});
  return s;
}

CrateDocument root_document() {
  CrateDocument doc;
  Spec root;
  root.path = "/";
  root.form = SpecForm::Layer;
  root.fields.push_back({"defaultPrim", tok("World")});
  root.fields.push_back({"upAxis", tok("Y")});
  root.fields.push_back({"metersPerUnit", real(ValueType::Double, {0.01})});
  root.fields.push_back({"subLayers", toks(ValueType::StringVector, {"./parity_crate_scene_sub.usdc"})});
  root.fields.push_back({"primChildren", toks(ValueType::TokenVector, {"World"})});
  doc.specs.push_back(root);

  Spec world = prim("/World", "Xform", {"Mesh"}, {"speed", "xformOp:translate", "xformOpOrder", "lookAt"});
  world.fields.push_back({"kind", tok("assembly")});
  doc.specs.push_back(world);
  doc.specs.push_back(attribute("/World.xformOp:translate", "double3", real(ValueType::Vec3d, {1, 2, 3})));
  Spec order = attribute("/World.xformOpOrder", "token[]", toks(ValueType::Token, {"xformOp:translate"}));
  order.fields.back().value.is_array = true;
  Value uniform;
  uniform.type = ValueType::Variability;
  uniform.ints = {1};
  order.fields.push_back({"variability", uniform});
  doc.specs.push_back(order);

  Spec speed = attribute("/World.speed", "double", real(ValueType::Double, {1}));
  Value samples;
  samples.type = ValueType::TimeSamples;
  samples.time_samples = std::make_shared<TimeSamples>();
  samples.time_samples->times = {0, 10};
  samples.time_samples->values = {real(ValueType::Double, {0}), real(ValueType::Double, {100})};
  speed.fields.push_back({"timeSamples", samples});
  doc.specs.push_back(speed);

  Spec rel;
  rel.path = "/World.lookAt";
  rel.form = SpecForm::Relationship;
  Value targets;
  targets.type = ValueType::PathListOp;
  targets.list_op = std::make_shared<ListOp>();
  targets.list_op->header = ListOp::kMakeExplicit | ListOp::kHasExplicitItems;
  targets.list_op->explicit_items = toks(ValueType::PathVector, {"/World/Mesh"});
  rel.fields.push_back({"targetPaths", targets});
  doc.specs.push_back(rel);

  doc.specs.push_back(prim("/World/Mesh", "Mesh", {}, {"points", "faceVertexCounts", "faceVertexIndices"}));
  doc.specs.push_back(
      attribute("/World/Mesh.points", "point3f[]", real(ValueType::Vec3f, {0, 0, 0, 1, 0, 0, 0, 1, 0}, true)));
  Value counts;
  counts.type = ValueType::Int;
  counts.is_array = true;
  counts.ints = {3};
  doc.specs.push_back(attribute("/World/Mesh.faceVertexCounts", "int[]", counts));
  Value idx;
  idx.type = ValueType::Int;
  idx.is_array = true;
  idx.ints = {0, 1, 2};
  doc.specs.push_back(attribute("/World/Mesh.faceVertexIndices", "int[]", idx));
  return doc;
}

CrateDocument sub_document() {
  CrateDocument doc;
  Spec root;
  root.path = "/";
  root.form = SpecForm::Layer;
  root.fields.push_back({"primChildren", toks(ValueType::TokenVector, {"World", "FromSub"})});
  doc.specs.push_back(root);
  // Weaker opinion on /World.speed default; the root layer's opinion must win.
  Spec world;
  world.path = "/World";
  world.form = SpecForm::Prim;
  Value over;
  over.type = ValueType::Specifier;
  over.ints = {1};
  world.fields.push_back({"specifier", over});
  world.fields.push_back({"properties", toks(ValueType::TokenVector, {"speed", "fromSubOnly"})});
  doc.specs.push_back(world);
  doc.specs.push_back(attribute("/World.speed", "double", real(ValueType::Double, {-1})));
  doc.specs.push_back(attribute("/World.fromSubOnly", "float", real(ValueType::Float, {0.5})));
  doc.specs.push_back(prim("/FromSub", "Scope", {}, {}));
  return doc;
}

void write_or_check(const CrateDocument& doc, const char* name) {
  const std::string path = fixture(name);
  std::string err;
  const char* regen = std::getenv("FREEUSD_REGENERATE_FIXTURES");
  if (regen && std::string(regen) == "1") CHECK(WriteCrateFile(doc, path, &err));
  std::vector<std::uint8_t> fresh;
  CHECK(WriteCrate(doc, &fresh, &err));
  std::ifstream f(path, std::ios::binary);
  const std::vector<std::uint8_t> on_disk((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(on_disk == fresh);
}

}  // namespace

int main() {
  write_or_check(root_document(), "parity_crate_scene.usdc");
  write_or_check(sub_document(), "parity_crate_scene_sub.usdc");

  std::string err;
  auto stage = freeusd::usd::Stage::OpenFromRootFile(fixture("parity_crate_scene.usdc"),
                                                     freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
  if (!stage) {
    std::fprintf(stderr, "open failed: %s\n", err.c_str());
    return 1;
  }
  CHECK(stage->GetDefaultPrimName() == "World");
  CHECK(stage->GetComposeLayers().size() == 2u);
  CHECK(stage->PrimPathInUse(Path::FromString("/World/Mesh")));
  CHECK(stage->PrimPathInUse(Path::FromString("/FromSub")));

  freeusd::vt::Value v;
  double d = 0;
  CHECK(stage->ReadFieldAtEvaluatedTime(Path::FromString("/World"), freeusd::tf::Token("speed"), 5.0, &v));
  CHECK(v.GetDouble(&d) && std::fabs(d - 50.0) < 1e-9);  // linear between samples (0, 0) and (10, 100)
  CHECK(stage->ReadFieldAtEvaluatedTime(Path::FromString("/World"), freeusd::tf::Token("fromSubOnly"), 0.0, &v));
  float f = 0;
  CHECK(v.GetFloat(&f) && f == 0.5f);

  std::vector<Path> targets;
  CHECK(stage->ReadRelationship(Path::FromString("/World"), freeusd::tf::Token("lookAt"), &targets));
  CHECK(targets.size() == 1u && targets[0].GetString() == "/World/Mesh");

  freeusd::usdGeom::Mesh mesh(stage->GetPrimAtPath(Path::FromString("/World/Mesh")));
  const auto pts = mesh.GetPoints(0.0);
  CHECK(pts.size() == 3u);
  if (pts.size() == 3u) CHECK(pts[1].x() == 1.0f && pts[2].y() == 1.0f);

  // USDA export of the crate document is stable text.
  CrateDocument doc;
  CHECK(ReadCrateFile(fixture("parity_crate_scene.usdc"), &doc, &err));
  const std::string usda = ExportToUsda(doc);
  CHECK(usda.find("def Xform \"World\"") != std::string::npos);
  CHECK(usda.find("point3f[] points = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]") != std::string::npos);
  CHECK(usda.find("double speed.timeSamples = {") != std::string::npos);

  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::puts("usdc_stage_test: ok");
  return 0;
}

/* SPDX-License-Identifier: MIT */
// Schema registry built from the embedded OpenUSD v26.11 schema data, and the schema-aware
// queries of ComposedStage. Expectations were also checked against a local OpenUSD build used
// as a black box (scripts/schema_openusd_conformance.py); no OpenUSD output is stored.

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "freeusd/compose/schemaRegistry.hpp"
#include "freeusd/compose/stage.hpp"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

using freeusd::compose::ComposedStage;
using freeusd::compose::SchemaKind;
using freeusd::compose::SchemaRegistry;
using freeusd::usdc::Value;

namespace {

std::string Str(const Value& v) { return v.strings.empty() ? std::string() : v.strings[0]; }
double Real(const Value& v) { return v.reals.empty() ? -1.0 : v.reals[0]; }

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

bool Has(const std::vector<std::string>& v, const std::string& s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}

void RegistryBasics() {
  const SchemaRegistry& reg = SchemaRegistry::Get();
  Check(reg.Schemas().size() > 100, "registry has more than 100 schemas");
  Check(std::string(SchemaRegistry::SourceVersion()) == "26.11", "source version");

  const auto* mesh = reg.Find("Mesh");
  Check(mesh != nullptr, "Mesh registered");
  if (mesh) {
    Check(mesh->library == "usdGeom", "Mesh library");
    Check(mesh->base == "PointBased", "Mesh base");
    Check(mesh->kind == SchemaKind::ConcreteTyped, "Mesh concrete");
    const auto* scheme = mesh->FindProperty("subdivisionScheme");
    Check(scheme && scheme->uniform && scheme->type_name == "token", "subdivisionScheme uniform token");
    Check(scheme && scheme->fallback && Str(*scheme->fallback) == "catmullClark",
          "subdivisionScheme fallback catmullClark");
    Check(scheme && Has(scheme->allowed_tokens, "bilinear"), "subdivisionScheme allowed tokens");
    Check(mesh->FindProperty("visibility") != nullptr, "Mesh inherits visibility from Imageable");
  }
  Check(reg.IsA("Mesh", "Gprim") && reg.IsA("Mesh", "Typed") && !reg.IsA("Mesh", "Xform"), "Mesh IsA chain");
  const auto* gprim = reg.Find("Gprim");
  Check(gprim && gprim->kind == SchemaKind::AbstractTyped, "Gprim abstract");
  const auto* coll = reg.Find("CollectionAPI");
  Check(coll && coll->kind == SchemaKind::MultipleApplyAPI, "CollectionAPI multiple-apply");
  const auto* mb = reg.Find("MaterialBindingAPI");
  Check(mb && mb->kind == SchemaKind::SingleApplyAPI, "MaterialBindingAPI single-apply");

  auto def = reg.PrimDefinition("Mesh", {"CollectionAPI:lights"});
  bool expansion = false, rel = false;
  for (const auto& p : def) {
    if (p.name == "collection:lights:expansionRule") expansion = p.fallback && Str(*p.fallback) == "expandPrims";
    if (p.name == "collection:lights:includes") rel = p.relationship;
    Check(p.name.find("__INSTANCE_NAME__") == std::string::npos, "instance name substituted: " + p.name);
  }
  Check(expansion, "collection:lights:expansionRule fallback expandPrims");
  Check(rel, "collection:lights:includes is a relationship");
}

void StageQueries() {
  std::string err;
  auto stage = ComposedStage::Open(std::string(FREEUSD_TEST_FIXTURES_DIR) + "/compose/schema_root.usda", {}, &err);
  Check(stage != nullptr, "open schema_root: " + err);
  if (!stage) return;

  Check(stage->IsA("/World/Ground", "Gprim"), "Ground IsA Gprim");
  Check(stage->IsA("/World/Ball", "Boundable"), "Ball IsA Boundable");
  Check(!stage->IsA("/World/Group", "Xformable"), "Scope is not Xformable");
  Check(!stage->IsA("/World/Untyped", "Typed"), "untyped prim IsA nothing");

  auto applied = stage->AppliedApiSchemas("/World/Ground");
  Check(applied.size() == 2 && applied[0] == "CollectionAPI:lights" && applied[1] == "MaterialBindingAPI",
        "applied API schemas in order");
  Check(stage->HasAPI("/World/Ground", "MaterialBindingAPI"), "HasAPI MaterialBindingAPI");
  Check(stage->HasAPI("/World/Ground", "CollectionAPI"), "HasAPI CollectionAPI (any instance)");
  Check(!stage->HasAPI("/World/Ball", "MaterialBindingAPI"), "Ball lacks MaterialBindingAPI");

  auto names = stage->PropertyNames("/World/Ground");
  Check(Has(names, "note") && Has(names, "points") && !Has(names, "material:binding") &&
            Has(names, "collection:lights:includes"),
        "property names merge authored and schema properties");
  Check(std::is_sorted(names.begin(), names.end(), freeusd::compose::DictionaryLess), "property names sorted");

  Value v;
  Check(stage->ResolveAtTimeOrFallback("/World/Ground.subdivisionScheme", 0.0, &v) && Str(v) == "none",
        "authored value wins over fallback");
  Check(stage->ResolveAtTimeOrFallback("/World/Ground.orientation", 0.0, &v) && Str(v) == "rightHanded",
        "orientation fallback");
  Check(stage->ResolveAtTimeOrFallback("/World/Ball.radius", 0.0, &v) && Real(v) == 1.0, "radius fallback");
  Check(!stage->ResolveAtTimeOrFallback("/World/Untyped.radius", 0.0, &v), "no fallback on untyped prim");
}

}  // namespace

int main() {
  RegistryBasics();
  StageQueries();
  if (g_failures) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("schema registry ok\n");
  return 0;
}

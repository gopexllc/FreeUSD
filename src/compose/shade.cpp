// SPDX-License-Identifier: MIT
// UsdShade material binding resolution. Behavior checked as a black box against OpenUSD v26.11
// (scripts/shade_openusd_conformance.py); see docs/material-binding.md.

#include "freeusd/compose/shade.hpp"

#include <algorithm>

#include "freeusd/compose/collection.hpp"

namespace freeusd::compose {
namespace {

constexpr const char* kBinding = "material:binding";
constexpr const char* kCollectionPrefix = "material:binding:collection:";

bool IsAllPurpose(const std::string& p) { return p.empty() || p == "allPurpose"; }

std::string Parent(const std::string& path) {
  const std::size_t s = path.rfind('/');
  return s == 0 ? "/" : path.substr(0, s);
}

bool IsRelationship(const ComposedStage& stage, const std::string& prop) {
  return stage.PropertyKind(prop) == "relationship";
}

bool Stronger(const ComposedStage& stage, const std::string& rel) {
  freeusd::usdc::Value v;
  return stage.ResolveField(rel, "bindMaterialAs", &v) && !v.strings.empty() &&
         v.strings[0] == "strongerThanDescendants";
}

struct Candidate {
  std::string rel;
  std::string material;
};

// The bindings a prim's own properties give \p target for one purpose: its direct binding and
// the collection bindings (in property name order) whose collection includes the target.
void BindingsAt(const ComposedStage& stage, const std::string& prim, const std::string& target,
                const std::string& purpose, std::vector<Candidate>* direct, std::vector<Candidate>* collections) {
  const ComposedPrim* p = stage.GetPrim(prim);
  if (!p) return;
  const std::string drel = prim + "." + kBinding + (IsAllPurpose(purpose) ? "" : ":" + purpose);
  if (IsRelationship(stage, drel)) {
    const auto targets = stage.ResolveTargets(drel, "targetPaths");
    if (targets.size() == 1) direct->push_back({drel, targets[0]});  // exactly one material
  }
  std::vector<std::string> names = p->properties;
  std::sort(names.begin(), names.end(), DictionaryLess);
  const std::string prefix = kCollectionPrefix;
  for (const auto& n : names) {
    if (n.compare(0, prefix.size(), prefix) != 0) continue;
    const std::string rest = n.substr(prefix.size());
    const std::size_t colon = rest.find(':');
    const std::string pur = colon == std::string::npos ? "" : rest.substr(0, colon);
    const std::string name = colon == std::string::npos ? rest : rest.substr(colon + 1);
    if (name.empty() || name.find(':') != std::string::npos) continue;
    if (IsAllPurpose(purpose) ? !pur.empty() : pur != purpose) continue;
    const std::string rel = prim + "." + n;
    if (!IsRelationship(stage, rel)) continue;
    const auto targets = stage.ResolveTargets(rel, "targetPaths");
    if (targets.size() != 2) continue;
    const bool first_is_collection = targets[0].find(".collection:") != std::string::npos;
    const std::string& collection = first_is_collection ? targets[0] : targets[1];
    const std::string& material = first_is_collection ? targets[1] : targets[0];
    if (collection.find(".collection:") == std::string::npos) continue;
    if (!CollectionIncludesPath(stage, collection, target)) continue;
    collections->push_back({rel, material});
  }
}

bool Resolve(const ComposedStage& stage, const std::string& prim_path, const std::string& purpose, Candidate* out) {
  bool found = false;
  for (std::string p = prim_path; p != "/"; p = Parent(p)) {
    std::vector<Candidate> direct, collections;
    BindingsAt(stage, p, prim_path, purpose, &direct, &collections);
    // The closest binding wins, unless an ancestor's binding is stronger than descendants. At
    // one prim a collection binding beats the direct binding.
    bool here = false;
    for (const auto& c : direct) {
      if (!found || Stronger(stage, c.rel)) {
        *out = c;
        found = here = true;
      }
    }
    for (const auto& c : collections) {
      if (!found || here || Stronger(stage, c.rel)) {
        *out = c;
        found = true;
        break;
      }
    }
  }
  return found;
}

}  // namespace

bool ComputeBoundMaterial(const ComposedStage& stage, const std::string& prim_path, const std::string& purpose,
                          BoundMaterial* out) {
  if (!stage.GetPrim(prim_path) || prim_path == "/") return false;
  Candidate c;
  // A purpose-specific binding anywhere up the chain beats every all-purpose binding.
  bool found = !IsAllPurpose(purpose) && Resolve(stage, prim_path, purpose, &c);
  if (!found) found = Resolve(stage, prim_path, "", &c);
  if (!found) return false;
  out->binding = c.rel;
  out->material = stage.GetPrim(c.material) && stage.IsA(c.material, "Material") ? c.material : std::string();
  return true;
}

std::string MaterialBindingsToJson(const ComposedStage& stage, const std::vector<std::string>& purposes) {
  std::string out = "{\"prims\":[";
  bool first = true;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || p.path.compare(0, 12, "/__Prototype") == 0) continue;
    out += first ? "" : ",\n";
    first = false;
    out += "{\"path\":\"" + p.path + "\",\"bindings\":{";
    for (std::size_t i = 0; i < purposes.size(); ++i) {
      BoundMaterial b;
      out += (i ? "," : "") + std::string("\"") + (purposes[i].empty() ? "allPurpose" : purposes[i]) + "\":";
      if (ComputeBoundMaterial(stage, p.path, purposes[i], &b)) {
        out += "{\"material\":" + (b.material.empty() ? std::string("null") : "\"" + b.material + "\"") +
               ",\"binding\":\"" + b.binding + "\"}";
      } else {
        out += "null";
      }
    }
    out += "}}";
  }
  return out + "]}";
}

}  // namespace freeusd::compose

// SPDX-License-Identifier: MIT
// UsdLux light linking and light lists, UsdPhysics collision groups. Behavior checked as a black
// box against OpenUSD v26.11 (scripts/lux_openusd_conformance.py); see docs/lights-physics.md.

#include "freeusd/compose/lux.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "freeusd/compose/collection.hpp"

namespace freeusd::compose {
namespace {

using freeusd::usdc::Value;

std::string Parent(const std::string& path) {
  const std::size_t s = path.rfind('/');
  return s == 0 ? "/" : path.substr(0, s);
}

std::string Kind(const ComposedStage& s, const std::string& p) {
  Value v;
  return s.ResolveField(p, "kind", &v) && !v.strings.empty() ? v.strings[0] : std::string();
}

bool IsSubkind(const std::string& kind, const std::string& base) {
  static const std::map<std::string, std::string> parent = {
      {"model", ""}, {"group", "model"}, {"assembly", "group"}, {"component", "model"}, {"subcomponent", ""}};
  for (std::string k = kind; !k.empty();) {
    if (k == base) return true;
    auto it = parent.find(k);
    if (it == parent.end()) return false;
    k = it->second;
  }
  return false;
}

bool IsGroup(const ComposedStage& s, const std::string& p);

bool IsModel(const ComposedStage& s, const std::string& p) {
  if (p == "/" || !IsSubkind(Kind(s, p), "model")) return false;
  const std::string parent = Parent(p);
  return parent == "/" || IsGroup(s, parent);
}

bool IsGroup(const ComposedStage& s, const std::string& p) { return IsSubkind(Kind(s, p), "group") && IsModel(s, p); }

// OpenUSD's default traversal: active, defined (no over in the chain), not abstract.
bool Traversable(const ComposedStage& s, const std::string& p) {
  if (!s.GetPrim(p)) return false;
  Value v;
  if (s.ResolveField(p, "active", &v) && !v.ints.empty() && v.ints[0] == 0) return false;
  const int spec = s.ResolveSpecifier(p);
  return spec == 0;  // def
}

bool IsLight(const ComposedStage& s, const std::string& p) { return s.HasAPI(p, "LightAPI") || s.IsA(p, "LightFilter"); }

std::vector<std::string> Children(const ComposedStage& s, const std::string& p) {
  const ComposedPrim* cp = s.GetPrim(p);
  std::vector<std::string> out;
  if (!cp) return out;
  for (const auto& c : cp->children) out.push_back(p == "/" ? "/" + c : p + "/" + c);
  return out;
}

void Gather(const ComposedStage& s, const std::string& p, LightListMode mode, bool top, std::set<std::string>* out) {
  if (p != "/" && !Traversable(s, p)) return;
  if (mode == LightListMode::kConsultModelHierarchyCache && p != "/") {
    Value b;
    const std::string behavior =
        s.ResolveAtTimeOrFallback(p + ".lightList:cacheBehavior", 0, &b) && !b.strings.empty() ? b.strings[0] : "";
    if (behavior == "consumeAndHalt" || behavior == "consumeAndContinue") {
      if (s.PropertyKind(p + ".lightList") == "relationship") {
        for (const auto& t : s.ResolveTargets(p + ".lightList", "targetPaths")) out->insert(t);
      }
      if (behavior == "consumeAndHalt") return;
    }
  }
  if (p != "/" && IsLight(s, p)) out->insert(p);
  for (const auto& c : Children(s, p)) {
    if (mode == LightListMode::kConsultModelHierarchyCache && !IsModel(s, c)) continue;
    Gather(s, c, mode, false, out);
  }
  (void)top;
}

std::string Q(const std::string& s) { return "\"" + s + "\""; }
std::string List(const std::vector<std::string>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + Q(v[i]);
  return s + "]";
}

}  // namespace

bool LightIlluminates(const ComposedStage& stage, const std::string& light, const std::string& prim) {
  return CollectionIncludesPath(stage, light + ".collection:lightLink", prim);
}

bool LightShadows(const ComposedStage& stage, const std::string& light, const std::string& prim) {
  return CollectionIncludesPath(stage, light + ".collection:shadowLink", prim);
}

std::vector<std::string> ComputeLightList(const ComposedStage& stage, const std::string& prim, LightListMode mode) {
  std::set<std::string> out;
  if (prim == "/" || stage.GetPrim(prim)) Gather(stage, prim, mode, true, &out);
  return {out.begin(), out.end()};
}

bool CollisionGroupTable::IsCollisionEnabled(const std::string& a, const std::string& b) const {
  const auto ia = std::find(groups.begin(), groups.end(), a), ib = std::find(groups.begin(), groups.end(), b);
  if (ia == groups.end() || ib == groups.end()) return true;
  return enabled[(ia - groups.begin()) * groups.size() + (ib - groups.begin())];
}

CollisionGroupTable ComputeCollisionGroupTable(const ComposedStage& stage) {
  CollisionGroupTable t;
  for (const auto& p : stage.Prims()) {
    if (p.path != "/" && stage.IsA(p.path, "PhysicsCollisionGroup") && Traversable(stage, p.path)) t.groups.push_back(p.path);
  }
  const std::size_t n = t.groups.size();
  // Merge sets: groups with the same mergeGroup name act as one.
  std::vector<std::size_t> set(n);
  std::map<std::string, std::size_t> by_name;
  for (std::size_t i = 0; i < n; ++i) {
    Value v;
    const std::string name =
        stage.ResolveAtTimeOrFallback(t.groups[i] + ".physics:mergeGroup", 0, &v) && !v.strings.empty() ? v.strings[0] : "";
    set[i] = i;
    if (!name.empty()) set[i] = by_name.emplace(name, i).first->second;
  }
  // Each group's own list (as merge sets) and invert flag. A merge set filters another group
  // when any of its members does.
  std::vector<std::set<std::size_t>> listed(n);
  std::vector<bool> invert(n, false);
  for (std::size_t i = 0; i < n; ++i) {
    Value v;
    invert[i] = stage.ResolveAtTimeOrFallback(t.groups[i] + ".physics:invertFilteredGroups", 0, &v) && !v.ints.empty() &&
                v.ints[0] != 0;
    const std::string rel = t.groups[i] + ".physics:filteredGroups";
    if (stage.PropertyKind(rel) != "relationship") continue;
    for (const auto& target : stage.ResolveTargets(rel, "targetPaths")) {
      // OpenUSD 26.11 counts a target that is not a collision group as the first group.
      auto it = std::find(t.groups.begin(), t.groups.end(), target);
      listed[i].insert(set[it != t.groups.end() ? it - t.groups.begin() : 0]);
    }
  }
  auto filters = [&](std::size_t a, std::size_t b) {
    for (std::size_t m = 0; m < n; ++m) {
      if (set[m] != set[a]) continue;
      const bool in = listed[m].count(set[b]) > 0;
      if (invert[m] ? !in : in) return true;
    }
    return false;
  };
  t.enabled.assign(n * n, true);
  for (std::size_t a = 0; a < n; ++a) {
    for (std::size_t b = 0; b < n; ++b) t.enabled[a * n + b] = !(filters(a, b) || filters(b, a));
  }
  return t;
}

std::string LuxPhysicsToJson(const ComposedStage& stage) {
  std::vector<std::string> prims;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || p.path.compare(0, 12, "/__Prototype") == 0) continue;
    bool ok = true;
    for (std::string q = p.path; q != "/"; q = Parent(q)) ok = ok && Traversable(stage, q);
    if (ok) prims.push_back(p.path);
  }
  std::string links, lists;
  for (const auto& l : prims) {
    if (!stage.HasAPI(l, "LightAPI")) continue;
    std::vector<std::string> lit, shad;
    for (const auto& p : prims) {
      if (LightIlluminates(stage, l, p)) lit.push_back(p);
      if (LightShadows(stage, l, p)) shad.push_back(p);
    }
    links += (links.empty() ? "" : ",\n") + Q(l) + ":{\"light\":" + List(lit) + ",\"shadow\":" + List(shad) + "}";
  }
  std::vector<std::string> all{"/"};
  all.insert(all.end(), prims.begin(), prims.end());
  for (const auto& p : all) {
    lists += (lists.empty() ? "" : ",\n") + Q(p) + ":{\"ignore\":" + List(ComputeLightList(stage, p, LightListMode::kIgnoreCache)) +
             ",\"consult\":" + List(ComputeLightList(stage, p, LightListMode::kConsultModelHierarchyCache)) + "}";
  }
  const CollisionGroupTable t = ComputeCollisionGroupTable(stage);
  std::string rows;
  for (std::size_t a = 0; a < t.groups.size(); ++a) {
    rows += a ? ",[" : "[";
    for (std::size_t b = 0; b < t.groups.size(); ++b) rows += std::string(b ? "," : "") + (t.enabled[a * t.groups.size() + b] ? "true" : "false");
    rows += "]";
  }
  return "{\"links\":{" + links + "},\n\"lightlists\":{" + lists + "},\n\"collision\":{\"groups\":" + List(t.groups) +
         ",\"enabled\":[" + rows + "]}}";
}

}  // namespace freeusd::compose

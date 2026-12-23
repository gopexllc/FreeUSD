// SPDX-License-Identifier: MIT
// UsdShade material binding resolution. Behavior checked as a black box against OpenUSD v26.11
// (scripts/shade_openusd_conformance.py); see docs/material-binding.md.

#include "freeusd/compose/shade.hpp"

#include <algorithm>
#include <cstring>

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

// ---- Shading networks ----

namespace freeusd::compose {
namespace {

bool StartsWith(const std::string& s, const char* p) { return s.compare(0, std::strlen(p), p) == 0; }

std::string PrimOf(const std::string& prop) { return prop.substr(0, prop.rfind('.')); }
std::string NameOf(const std::string& prop) { return prop.substr(prop.rfind('.') + 1); }

bool IsContainer(const ComposedStage& stage, const std::string& prim) {
  return stage.IsA(prim, "NodeGraph") || stage.IsA(prim, "Material");
}

bool IsConnectable(const ComposedStage& stage, const std::string& prim) {
  return stage.GetPrim(prim) && (stage.IsA(prim, "Shader") || IsContainer(stage, prim));
}

bool IsShadingAttr(const std::string& name) { return StartsWith(name, "inputs:") || StartsWith(name, "outputs:"); }

bool HasValue(const ComposedStage& stage, const std::string& attr) {
  freeusd::usdc::Value v;
  return stage.ResolveAtTime(attr, 0, &v);
}

std::vector<std::string> Connections(const ComposedStage& stage, const std::string& attr) {
  if (stage.PropertyKind(attr) != "attribute") return {};
  return stage.ResolveTargets(attr, "connectionPaths");
}


// A connection source counts when its prim is connectable and the attribute exists there.
bool ValidSource(const ComposedStage& stage, const std::string& src) {
  if (src.find('.') == std::string::npos) return false;
  const std::string prim = PrimOf(src), name = NameOf(src);
  return IsShadingAttr(name) && IsConnectable(stage, prim) && stage.PropertyKind(src) == "attribute";
}

// The connections of \p attr that lead to a shading attribute of a connectable prim.
std::vector<std::string> ValidSources(const ComposedStage& stage, const std::string& attr) {
  std::vector<std::string> valid;
  for (const auto& s : Connections(stage, attr)) {
    if (ValidSource(stage, s)) valid.push_back(s);
  }
  return valid;
}

void Walk(const ComposedStage& stage, const std::string& attr, bool outputs_only, std::vector<std::string>* seen,
          std::vector<std::string>* out) {
  for (const auto& src : ValidSources(stage, attr)) {
    const bool output = StartsWith(NameOf(src), "outputs:");
    const bool container = IsContainer(stage, PrimOf(src));
    if (output && !container) {
      out->push_back(src);  // a shader output produces the value
      continue;
    }
    if (!container) continue;  // a shader's input is not a source of anything
    if (std::find(seen->begin(), seen->end(), src) != seen->end()) continue;
    // Through a node graph / material (the path so far guards against cycles); an interface
    // input whose upstream gives nothing produces its own value.
    seen->push_back(src);
    const std::size_t before = out->size();
    Walk(stage, src, outputs_only, seen, out);
    seen->pop_back();
    if (out->size() == before && !output && !outputs_only && HasValue(stage, src)) out->push_back(src);
  }
}

}  // namespace

std::vector<std::string> ComputeValueProducingAttributes(const ComposedStage& stage, const std::string& attr,
                                                         bool outputs_only) {
  std::vector<std::string> out, seen{attr};
  if (!ValidSource(stage, attr)) return out;
  Walk(stage, attr, outputs_only, &seen, &out);
  // Nothing upstream: an input's own value is what counts.
  if (out.empty() && !outputs_only && StartsWith(NameOf(attr), "inputs:") && HasValue(stage, attr)) out.push_back(attr);
  return out;
}

bool ComputeMaterialSource(const ComposedStage& stage, const std::string& material, const std::string& terminal,
                           const std::string& render_context, MaterialSource* out) {
  if (!stage.GetPrim(material) || !stage.IsA(material, "Material")) return false;
  std::vector<std::string> outputs;
  if (!render_context.empty()) outputs.push_back(material + ".outputs:" + render_context + ":" + terminal);
  outputs.push_back(material + ".outputs:" + terminal);
  for (const auto& o : outputs) {
    if (stage.PropertyKind(o) != "attribute") continue;
    for (const auto& src : ComputeValueProducingAttributes(stage, o, true)) {
      if (!stage.IsA(PrimOf(src), "Shader")) continue;
      out->shader = PrimOf(src);
      out->output_name = NameOf(src).substr(8);
      return true;
    }
  }
  return false;
}

std::vector<CoordSysBinding> ComputeCoordSysBindings(const ComposedStage& stage, const std::string& prim) {
  // Each applied CoordSysAPI:<name> instance, in apiSchemas order, on the prim and then on each
  // ancestor; the nearest binding of a name wins, and one with no target is skipped.
  std::vector<CoordSysBinding> out;
  std::vector<std::string> names;
  for (std::string p = prim; !p.empty() && p != "/"; p = Parent(p)) {
    if (!stage.GetPrim(p)) continue;
    for (const auto& api : stage.AppliedApiSchemas(p)) {
      if (!StartsWith(api, "CoordSysAPI:")) continue;
      const std::string name = api.substr(12);
      const std::string rel = p + ".coordSys:" + name + ":binding";
      if (stage.PropertyKind(rel) != "relationship") continue;
      const auto targets = stage.ResolveTargets(rel, "targetPaths");
      if (targets.empty() || std::find(names.begin(), names.end(), name) != names.end()) continue;
      names.push_back(name);
      out.push_back({name + ":binding", rel, targets[0]});
    }
  }
  return out;
}

namespace {
std::string Q(const std::string& s) { return "\"" + s + "\""; }
std::string List(const std::vector<std::string>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + Q(v[i]);
  return s + "]";
}
}  // namespace

std::string ShadeNetworkToJson(const ComposedStage& stage, const std::vector<std::string>& contexts) {
  std::string attrs, mats, cs;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || StartsWith(p.path, "/__Prototype")) continue;
    if (IsConnectable(stage, p.path)) {
      std::vector<std::string> props = p.properties;
      if (stage.IsA(p.path, "Material")) {
        // The schema's own terminals exist on every Material.
        for (const char* b : {"outputs:surface", "outputs:displacement", "outputs:volume"}) {
          if (std::find(props.begin(), props.end(), b) == props.end()) props.push_back(b);
        }
        std::sort(props.begin(), props.end());
      }
      for (const auto& prop : props) {
        const std::string full = p.path + "." + prop;
        if (!IsShadingAttr(prop) || (stage.PropertyKind(full) != "attribute" && !stage.IsA(p.path, "Material"))) continue;
        attrs += (attrs.empty() ? "" : ",\n") + Q(full) + ":{\"all\":" + List(ComputeValueProducingAttributes(stage, full, false)) +
                 ",\"outputs\":" + List(ComputeValueProducingAttributes(stage, full, true)) + "}";
      }
    }
    if (stage.IsA(p.path, "Material")) {
      std::string rec;
      for (const char* term : {"surface", "displacement", "volume"}) {
        std::string r;
        for (const auto& ctx : contexts) {
          MaterialSource s;
          r += (r.empty() ? "" : ",") + Q(ctx.empty() ? "universal" : ctx) + ":" +
               (ComputeMaterialSource(stage, p.path, term, ctx, &s) ? "[" + Q(s.shader) + "," + Q(s.output_name) + ",\"Output\"]"
                                                                    : std::string("null"));
        }
        rec += (rec.empty() ? "" : ",") + Q(term) + ":{" + r + "}";
      }
      mats += (mats.empty() ? "" : ",\n") + Q(p.path) + ":{" + rec + "}";
    }
    const auto b = ComputeCoordSysBindings(stage, p.path);
    if (!b.empty()) {
      std::string r;
      for (const auto& x : b) r += (r.empty() ? "[" : ",[") + Q(x.name) + "," + Q(x.binding) + "," + Q(x.target) + "]";
      cs += (cs.empty() ? "" : ",\n") + Q(p.path) + ":[" + r + "]";
    }
  }
  return "{\"attrs\":{" + attrs + "},\n\"materials\":{" + mats + "},\n\"coordsys\":{" + cs + "}}";
}

}  // namespace freeusd::compose

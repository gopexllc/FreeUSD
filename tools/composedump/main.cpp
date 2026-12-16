/* SPDX-License-Identifier: MIT */
// composedump: print a composed stage (freeusd::compose) as JSON for differential tests.
//
//   freeusd_composedump [--no-payloads] [--times t1,t2,...] root.usda
//
// Output: {"errors": [...], "prims": [{"path", "specifier", "typeName", "active", "kind",
// "children", "properties", "variants", "attrs": {name: {"default", "samples", "at": [...]}},
// "rels": {name: [targets]}, "customData"}]}

#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/usdc/usdaExport.hpp"

using namespace freeusd::compose;
using freeusd::usdc::ValueType;

namespace {

std::string Esc(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += c;
    else if (c == '\n') o += "\\n";
    else if (static_cast<unsigned char>(c) < 0x20) {
      char b[8];
      std::snprintf(b, sizeof b, "\\u%04x", c);
      o += b;
    } else o += c;
  }
  return o + "\"";
}

std::string Num(double d) {
  if (std::isnan(d)) return "\"nan\"";
  if (std::isinf(d)) return d < 0 ? "\"-inf\"" : "\"inf\"";
  char b[40];
  std::snprintf(b, sizeof b, "%.17g", d);
  return b;
}

// Values as JSON: scalars as numbers/strings, tuples and arrays as lists, quaternions real-first.
std::string Json(const Value& v);

std::string Element(const Value& v, std::size_t i) {
  const auto sk = freeusd::usdc::ValueTypeStorage(v.type);
  const std::size_t comps = std::max<std::size_t>(1, freeusd::usdc::ValueTypeComponentCount(v.type));
  const bool quat = v.type == ValueType::Quatd || v.type == ValueType::Quatf || v.type == ValueType::Quath;
  auto num = [&](std::size_t k) -> std::string {
    if (sk == freeusd::usdc::StorageKind::Int) return std::to_string(v.ints[k]);
    if (sk == freeusd::usdc::StorageKind::UInt64) return std::to_string(v.uints[k]);
    return Num(v.reals[k]);
  };
  if (sk == freeusd::usdc::StorageKind::String) return Esc(v.strings[i]);
  if (comps == 1) return num(i);
  std::string s = "[";
  for (std::size_t c = 0; c < comps; ++c) {
    std::size_t k = i * comps + c;
    if (quat) k = i * 4 + (c == 0 ? 3 : c - 1);
    if (c) s += ",";
    s += num(k);
  }
  return s + "]";
}

std::string Json(const Value& v) {
  using freeusd::usdc::StorageKind;
  const auto sk = freeusd::usdc::ValueTypeStorage(v.type);
  if (v.type == ValueType::Dictionary) {
    std::string s = "{";
    if (v.dictionary) {
      for (std::size_t i = 0; i < v.dictionary->keys.size(); ++i) {
        if (i) s += ",";
        s += Esc(v.dictionary->keys[i]) + ":" + Json(v.dictionary->values[i]);
      }
    }
    return s + "}";
  }
  if (v.type == ValueType::TokenVector || v.type == ValueType::StringVector || v.type == ValueType::PathVector) {
    std::string s = "[";
    for (std::size_t i = 0; i < v.strings.size(); ++i) s += (i ? "," : "") + Esc(v.strings[i]);
    return s + "]";
  }
  if (v.list_op) {
    std::string s = "[";
    const auto& items = v.list_op->explicit_items;
    for (std::size_t i = 0; i < items.strings.size(); ++i) s += (i ? "," : "") + Esc(items.strings[i]);
    return s + "]";
  }
  if ((v.type == ValueType::Value || v.type == ValueType::UnregisteredValue) && v.inner) return Json(*v.inner);
  if (sk == StorageKind::Composite || sk == StorageKind::None) return "null";
  const std::size_t n = v.ElementCount();
  if (!v.is_array) return n ? Element(v, 0) : "null";
  std::string s = "[";
  for (std::size_t i = 0; i < n; ++i) s += (i ? "," : "") + Element(v, i);
  return s + "]";
}

std::string List(const std::vector<std::string>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + Esc(v[i]);
  return s + "]";
}

}  // namespace

int main(int argc, char** argv) {
  StageOptions opt;
  std::vector<double> times = {-5, 0, 0.5, 1, 2.5, 7, 10, 13, 24, 100};
  const char* root = nullptr;
  std::string show;  // --opinions <path>: print the prim index and opinions instead
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--no-payloads") opt.load_payloads = false;
    else if (a == "--opinions" && i + 1 < argc) show = argv[++i];
    else if (a == "--times" && i + 1 < argc) {
      times.clear();
      std::stringstream ss(argv[++i]);
      std::string t;
      while (std::getline(ss, t, ',')) times.push_back(std::stod(t));
    } else root = argv[i];
  }
  if (!root) {
    std::fprintf(stderr, "usage: %s [--no-payloads] [--times a,b] root.usda\n", argv[0]);
    return 2;
  }
  std::string err;
  auto stage = ComposedStage::Open(root, opt, &err);
  if (!stage) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  if (!show.empty()) {
    std::string prim = show.substr(0, show.find('.', show.rfind('/')));
    const PrimIndex& idx = stage->IndexFor(prim);
    for (int ni : idx.strength_order) {
      const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
      int depth = 0;
      for (int k = n.parent; k >= 0; k = idx.nodes[static_cast<std::size_t>(k)].parent) ++depth;
      std::printf("%*snode %d %s %s @%s@ off=(%g,%g) depth=%d order=%d%s%s\n", depth * 2, "", ni, ArcTypeName(n.arc),
                  n.path.c_str(), n.stack->root_identifier.c_str(), n.offset.offset, n.offset.scale, n.namespace_depth,
                  n.sibling_order, n.implied ? " implied" : "", n.inert ? " inert" : "");
    }
    for (const auto& op : stage->OpinionsFor(show)) {
      std::printf("opinion %s <%s> node %d off=(%g,%g)\n", op.layer->Identifier().c_str(), op.path.c_str(), op.node,
                  op.offset.offset, op.offset.scale);
    }
    return 0;
  }
  std::string out = "{\"errors\":" + List(stage->Errors()) + ",\"prims\":[";
  bool first = true;
  for (const auto& p : stage->Prims()) {
    if (p.path == "/") continue;
    if (!first) out += ",\n";
    first = false;
    out += "{\"path\":" + Esc(p.path);
    out += ",\"specifier\":" + std::to_string(stage->ResolveSpecifier(p.path));
    Value v;
    out += ",\"typeName\":" + Esc(stage->ResolveField(p.path, "typeName", &v) && !v.strings.empty() ? v.strings[0] : "");
    out += std::string(",\"active\":") + (p.active ? "true" : "false");
    out += ",\"kind\":" + Esc(stage->ResolveField(p.path, "kind", &v) && !v.strings.empty() ? v.strings[0] : "");
    out += ",\"children\":" + List(p.children);
    out += ",\"properties\":" + List(p.properties);
    out += ",\"variants\":{";
    bool f2 = true;
    for (const auto& [set, sel] : stage->ResolveVariantSelections(p.path)) {
      out += (f2 ? "" : ",") + Esc(set) + ":" + Esc(sel);
      f2 = false;
    }
    out += "}";
    out += ",\"customData\":" + (stage->ResolveField(p.path, "customData", &v) ? Json(v) : std::string("{}"));
    out += ",\"apiSchemas\":" + (stage->ResolveField(p.path, "apiSchemas", &v) ? Json(v) : std::string("[]"));
    out += ",\"attrs\":{";
    std::string rels = ",\"rels\":{";
    bool fa = true, fr = true;
    for (const auto& name : p.properties) {
      const std::string pp = p.path + "." + name;
      const std::string kind = stage->PropertyKind(pp);
      if (kind == "relationship") {
        rels += (fr ? "" : ",") + Esc(name) + ":" + List(stage->ResolveTargets(pp, "targetPaths"));
        fr = false;
        continue;
      }
      out += (fa ? "" : ",") + Esc(name) + ":{";
      fa = false;
      out += "\"default\":" + (stage->ResolveDefault(pp, &v) ? Json(v) : std::string("null"));
      std::string samples = "[";
      const auto ts = stage->ResolveTimeSamples(pp);
      for (std::size_t i = 0; i < ts.size(); ++i) samples += (i ? "," : "") + Num(ts[i]);
      out += ",\"samples\":" + samples + "]";
      out += ",\"at\":[";
      for (std::size_t i = 0; i < times.size(); ++i) {
        out += (i ? "," : "") + (stage->ResolveAtTime(pp, times[i], &v) ? Json(v) : std::string("null"));
      }
      out += "]";
      out += ",\"connections\":" + List(stage->ResolveTargets(pp, "connectionPaths"));
      out += "}";
    }
    out += "}" + rels + "}}";
  }
  out += "]}\n";
  std::fputs(out.c_str(), stdout);
  return 0;
}

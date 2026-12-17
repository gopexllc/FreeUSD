/* SPDX-License-Identifier: MIT */
#include "freeusd/compose/json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "freeusd/compose/schemaRegistry.hpp"
#include "freeusd/usdc/value.hpp"

namespace freeusd::compose {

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

std::string ValueToJson(const Value& value) { return Json(value); }

std::string ToJson(const ComposedStage& stage, const JsonOptions& options) {
  std::string out = "{\"errors\":" + List(stage.Errors()) + ",\"prims\":[";
  bool first = true;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/") continue;
    if (!first) out += ",\n";
    first = false;
    out += "{\"path\":" + Esc(p.path);
    out += ",\"specifier\":" + std::to_string(stage.ResolveSpecifier(p.path));
    Value v;
    out += ",\"typeName\":" + Esc(stage.ResolveField(p.path, "typeName", &v) && !v.strings.empty() ? v.strings[0] : "");
    out += std::string(",\"active\":") + (p.active ? "true" : "false");
    if (p.instance) out += ",\"prototype\":" + Esc(p.prototype);
    if (options.load_state) {
      out += std::string(",\"loaded\":") + (p.loaded ? "true" : "false");
      out += std::string(",\"hasPayload\":") + (p.has_payload ? "true" : "false");
    }
    out += ",\"kind\":" + Esc(stage.ResolveField(p.path, "kind", &v) && !v.strings.empty() ? v.strings[0] : "");
    out += ",\"children\":" + List(p.children);
    out += ",\"properties\":" + List(p.properties);
    out += ",\"variants\":{";
    bool f2 = true;
    for (const auto& [set, sel] : stage.ResolveVariantSelections(p.path)) {
      out += (f2 ? "" : ",") + Esc(set) + ":" + Esc(sel);
      f2 = false;
    }
    out += "}";
    out += ",\"customData\":" + (stage.ResolveField(p.path, "customData", &v) ? Json(v) : std::string("{}"));
    out += ",\"apiSchemas\":" + (stage.ResolveField(p.path, "apiSchemas", &v) ? Json(v) : std::string("[]"));
    out += ",\"attrs\":{";
    std::string rels = ",\"rels\":{";
    bool fa = true, fr = true;
    for (const auto& name : p.properties) {
      const std::string pp = p.path + "." + name;
      const std::string kind = stage.PropertyKind(pp);
      if (kind == "relationship") {
        rels += (fr ? "" : ",") + Esc(name) + ":" + List(stage.ResolveTargets(pp, "targetPaths"));
        fr = false;
        continue;
      }
      out += (fa ? "" : ",") + Esc(name) + ":{";
      fa = false;
      out += "\"default\":" + (stage.ResolveDefault(pp, &v) ? (options.evaluate_assets ? (stage.EvaluateAssetPaths(pp, &v), Json(v)) : Json(v)) : std::string("null"));
      std::string samples = "[";
      const auto ts = stage.ResolveTimeSamples(pp);
      for (std::size_t i = 0; i < ts.size(); ++i) samples += (i ? "," : "") + Num(ts[i]);
      out += ",\"samples\":" + samples + "]";
      out += ",\"at\":[";
      for (std::size_t i = 0; i < options.times.size(); ++i) {
        out += (i ? "," : "") + (stage.ResolveAtTime(pp, options.times[i], &v)
                                     ? (options.evaluate_assets ? (stage.EvaluateAssetPaths(pp, &v), Json(v)) : Json(v))
                                     : std::string("null"));
      }
      out += "]";
      out += ",\"connections\":" + List(stage.ResolveTargets(pp, "connectionPaths"));
      out += "}";
    }
    out += "}" + rels + "}";
    if (options.schema) {
      const auto& reg = SchemaRegistry::Get();
      std::vector<std::string> isa;
      for (const auto& s : reg.Schemas()) {
        if (s.kind != SchemaKind::SingleApplyAPI && s.kind != SchemaKind::MultipleApplyAPI &&
            s.kind != SchemaKind::NonAppliedAPI && stage.IsA(p.path, s.name)) {
          isa.push_back(s.name);
        }
      }
      std::sort(isa.begin(), isa.end());
      out += ",\"isA\":" + List(isa);
      out += ",\"propertyNames\":" + List(stage.PropertyNames(p.path));
      Value tn;
      const std::string type = stage.ResolveField(p.path, "typeName", &tn) && !tn.strings.empty() ? tn.strings[0] : "";
      out += ",\"schemaValues\":{";
      bool fs = true;
      for (const auto& d : reg.PrimDefinition(type, stage.AppliedApiSchemas(p.path))) {
        if (d.relationship) continue;
        Value dv;
        const std::string pp = p.path + "." + d.name;
        std::string j = "null";
        if (stage.ResolveDefault(pp, &dv)) j = Json(dv);
        else if (d.fallback) j = Json(*d.fallback);
        out += (fs ? "" : ",") + Esc(d.name) + ":" + j;
        fs = false;
      }
      out += "}";
    }
    out += "}";
  }
  out += "]}\n";
  return out;
}

std::string SchemaRegistryToJson() {
  const SchemaRegistry& reg = SchemaRegistry::Get();
  std::string out = "{\"version\":" + Esc(SchemaRegistry::SourceVersion()) + ",\"schemas\":[";
  bool first = true;
  for (const auto& s : reg.Schemas()) {
    out += first ? "" : ",";
    first = false;
    out += "{\"name\":" + Esc(s.name) + ",\"library\":" + Esc(s.library) + ",\"base\":" + Esc(s.base) +
           ",\"kind\":" + Esc(SchemaKindName(s.kind)) + ",\"builtinApiSchemas\":" + List(s.builtin_api_schemas) +
           ",\"properties\":[";
    bool fp = true;
    for (const auto& prop : s.properties) {
      out += fp ? "" : ",";
      fp = false;
      out += "{\"name\":" + Esc(prop.name);
      if (prop.relationship) {
        out += ",\"relationship\":true}";
        continue;
      }
      out += ",\"typeName\":" + Esc(prop.type_name) + ",\"uniform\":" + (prop.uniform ? "true" : "false") +
             ",\"fallback\":" + (prop.fallback ? Json(*prop.fallback) : std::string("null"));
      if (!prop.allowed_tokens.empty()) out += ",\"allowedTokens\":" + List(prop.allowed_tokens);
      out += "}";
    }
    out += "]}";
  }
  out += "]}\n";
  return out;
}

}  // namespace freeusd::compose

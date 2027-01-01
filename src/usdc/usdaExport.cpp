/* SPDX-License-Identifier: MIT */
// Crate document to USDA text (clean-room; follows the USDA grammar in AOUSD Core
// Specification 1.0).

#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/spline.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sstream>
#include <unordered_map>

namespace freeusd::usdc {

namespace {

std::string number(double v, ValueType t) {
  if (std::isnan(v)) return "nan";
  if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
  char buf[48];
  // Shortest text that reads back to the same value at the type's precision.
  for (int prec = 1; prec <= 17; ++prec) {
    std::snprintf(buf, sizeof(buf), "%.*g", prec, v);
    const double back = std::strtod(buf, nullptr);
    const bool same = (t == ValueType::Double || t == ValueType::TimeCode || t == ValueType::Matrix2d ||
                       t == ValueType::Matrix3d || t == ValueType::Matrix4d || t == ValueType::Quatd ||
                       t == ValueType::Vec2d || t == ValueType::Vec3d || t == ValueType::Vec4d)
                          ? back == v
                          : static_cast<float>(back) == static_cast<float>(v);
    if (same) break;
  }
  // Prefer plain integers over exponent notation (e.g. "100", not "1e+02").
  if (std::strchr(buf, 'e') && std::floor(v) == v && std::fabs(v) < 1e15) std::snprintf(buf, sizeof(buf), "%.0f", v);
  return buf;
}

std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out += c;
    }
  }
  return out + "\"";
}

std::string asset(const std::string& s) {
  if (s.find('@') != std::string::npos) return "@@@" + s + "@@@";
  return "@" + s + "@";
}

std::string path(const std::string& p) { return "<" + p + ">"; }

bool is_identifier(const std::string& s) {
  if (s.empty() || !(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
  for (char c : s) {
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':')) return false;
  }
  return true;
}

std::string key(const std::string& k) { return is_identifier(k) ? k : quoted(k); }

std::string indent(int n) { return std::string(static_cast<std::size_t>(n) * 4, ' '); }

std::string scalar_element(const Value& v, std::size_t i) {
  const ValueType t = v.type;
  const std::size_t comps = ValueTypeComponentCount(t) ? ValueTypeComponentCount(t) : 1;
  const StorageKind sk = ValueTypeStorage(t);
  auto num = [&](std::size_t k) {
    if (sk == StorageKind::Int) return std::to_string(v.ints[k]);
    if (sk == StorageKind::UInt64) return std::to_string(v.uints[k]);
    return number(v.reals[k], t);
  };
  switch (t) {
    case ValueType::String:
    case ValueType::Token:
    case ValueType::PathExpression: return quoted(v.strings[i]);
    case ValueType::Asset: return asset(v.strings[i]);
    case ValueType::Quatd:
    case ValueType::Quatf:
    case ValueType::Quath: {
      // Stored imaginary first; USDA writes the real part first.
      const std::size_t b = i * 4;
      return "(" + num(b + 3) + ", " + num(b) + ", " + num(b + 1) + ", " + num(b + 2) + ")";
    }
    case ValueType::Matrix2d:
    case ValueType::Matrix3d:
    case ValueType::Matrix4d: {
      const std::size_t n = t == ValueType::Matrix2d ? 2 : t == ValueType::Matrix3d ? 3 : 4;
      std::string s = "( ";
      for (std::size_t r = 0; r < n; ++r) {
        if (r) s += ", ";
        s += "(";
        for (std::size_t c = 0; c < n; ++c) {
          if (c) s += ", ";
          s += num(i * n * n + r * n + c);
        }
        s += ")";
      }
      return s + " )";
    }
    default:
      break;
  }
  if (comps == 1) return num(i);
  std::string s = "(";
  for (std::size_t c = 0; c < comps; ++c) {
    if (c) s += ", ";
    s += num(i * comps + c);
  }
  return s + ")";
}

std::string list(const std::vector<std::string>& items) {
  std::string s = "[";
  for (std::size_t i = 0; i < items.size(); ++i) {
    if (i) s += ", ";
    s += items[i];
  }
  return s + "]";
}

std::string dictionary_text(const Dictionary* d, int depth);
std::string reference_text(const Reference& r, bool is_payload, int depth);

std::string value_text(const Value& v, int depth) {
  if (v.type == ValueType::Permission && !v.ints.empty()) return v.ints[0] ? "private" : "public";
  const StorageKind sk = ValueTypeStorage(v.type);
  if (sk != StorageKind::Composite && sk != StorageKind::None) {
    const std::size_t n = v.ElementCount();
    if (!v.is_array) return n ? scalar_element(v, 0) : "None";
    std::vector<std::string> items;
    items.reserve(n);
    for (std::size_t i = 0; i < n; ++i) items.push_back(scalar_element(v, i));
    return list(items);
  }
  std::vector<std::string> items;
  switch (v.type) {
    case ValueType::ValueBlock: return "None";
    case ValueType::Dictionary: return dictionary_text(v.dictionary.get(), depth);
    case ValueType::PathVector:
      for (const auto& s : v.strings) items.push_back(path(s));
      return list(items);
    case ValueType::TokenVector:
    case ValueType::StringVector:
      for (const auto& s : v.strings) items.push_back(quoted(s));
      return list(items);
    case ValueType::DoubleVector:
      for (double d : v.reals) items.push_back(number(d, ValueType::Double));
      return list(items);
    case ValueType::VariantSelectionMap: {
      std::string s = "{\n";
      for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) {
        s += indent(depth + 1) + "string " + key(v.strings[i]) + " = " + quoted(v.strings[i + 1]) + "\n";
      }
      return s + indent(depth) + "}";
    }
    case ValueType::Relocates: {
      std::string s = "{\n";
      for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) {
        s += indent(depth + 1) + path(v.strings[i]) + ": " + path(v.strings[i + 1]) + ",\n";
      }
      return s + indent(depth) + "}";
    }
    case ValueType::Payload:
      return v.references.empty() ? "None" : reference_text(v.references[0], true, depth);
    case ValueType::Value:
    case ValueType::UnregisteredValue:
      return v.inner ? value_text(*v.inner, depth) : "None";
    default:
      return "None";
  }
}

std::string reference_text(const Reference& r, bool is_payload, int depth) {
  std::string s;
  if (!r.asset_path.empty()) s += asset(r.asset_path);
  if (!r.prim_path.empty() && r.prim_path != "/") s += path(r.prim_path);
  if (s.empty()) s = "None";
  std::vector<std::string> meta;
  if (r.layer_offset.offset != 0) meta.push_back("offset = " + number(r.layer_offset.offset, ValueType::Double));
  if (r.layer_offset.scale != 1) meta.push_back("scale = " + number(r.layer_offset.scale, ValueType::Double));
  if (!is_payload && r.custom_data && !r.custom_data->keys.empty()) {
    meta.push_back("customData = " + dictionary_text(r.custom_data.get(), depth + 1));
  }
  if (meta.empty()) return s;
  s += " (\n";
  for (const auto& m : meta) s += indent(depth + 1) + m + "\n";
  return s + indent(depth) + ")";
}

std::string dictionary_text(const Dictionary* d, int depth) {
  if (!d || d->keys.empty()) return "{\n" + indent(depth) + "}";
  std::string s = "{\n";
  for (std::size_t i = 0; i < d->keys.size(); ++i) {
    const Value& v = d->values[i];
    const Value& shown = (v.type == ValueType::Value || v.type == ValueType::UnregisteredValue) && v.inner ? *v.inner : v;
    std::string type = UsdaTypeName(shown);
    if (type.empty()) continue;  // composite values without a dictionary type name
    s += indent(depth + 1) + type + " " + key(d->keys[i]) + " = " + value_text(shown, depth + 1) + "\n";
  }
  return s + indent(depth) + "}";
}

// ---- splines (16.2.13) -----------------------------------------------------------------

std::string spline_value(double v, const Spline& s) {
  const SplineValueType t = s.value_type;
  if (t == SplineValueType::Half || s.time_valued) {
    if (std::isnan(v) || std::isinf(v)) return number(v, ValueType::Float);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
  }
  return number(v, t == SplineValueType::Float ? ValueType::Float : ValueType::Double);
}

std::string inline_dictionary(const Dictionary* d) {
  std::string s = "{ ";
  bool first = true;
  std::vector<std::size_t> order;
  for (std::size_t i = 0; d && i < d->keys.size(); ++i) order.push_back(i);
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return d->keys[a] < d->keys[b]; });
  for (std::size_t i : order) {
    const Value& v = d->values[i];
    const Value& shown = (v.type == ValueType::Value || v.type == ValueType::UnregisteredValue) && v.inner ? *v.inner : v;
    std::string body;
    std::string type;
    if (shown.type == ValueType::Dictionary) {
      type = "dictionary";
      body = inline_dictionary(shown.dictionary.get());
    } else {
      type = UsdaTypeName(shown);
      if (type.empty()) continue;
      body = value_text(shown, 0);
    }
    if (!first) s += "; ";
    first = false;
    s += type + " " + key(d->keys[i]) + " = " + body;
  }
  return s + " }";
}

std::string extrap_text(SplineExtrap m, double slope) {
  switch (m) {
    case SplineExtrap::ValueBlock: return "none";
    case SplineExtrap::Held: return "held";
    case SplineExtrap::Linear: return "linear";
    case SplineExtrap::Sloped: return "sloped(" + number(slope, ValueType::Double) + ")";
    case SplineExtrap::LoopRepeat: return "loop repeat";
    case SplineExtrap::LoopReset: return "loop reset";
    case SplineExtrap::LoopOscillate: return "loop oscillate";
  }
  return "held";
}

std::string tangent_text(const Spline& s, double width, double slope, SplineTangentAlgorithm algo) {
  std::string r = "(";
  if (!s.hermite) r += number(width, ValueType::Double) + ", ";
  r += spline_value(slope, s);
  if (algo == SplineTangentAlgorithm::AutoEase) r += ", autoEase";
  else if (algo == SplineTangentAlgorithm::Custom) r += ", custom";
  return r + ")";
}

// ---- documents --------------------------------------------------------------------------

class Exporter {
 public:
  Exporter(const CrateDocument& doc, std::vector<std::string>* skipped) : doc_(doc), skipped_(skipped) {
    for (const auto& s : doc.specs) by_path_[s.path] = &s;
  }

  std::string Run() {
    bool v11 = false;
    for (const auto& s : doc_.specs) {
      const Value* sp = s.FindField("spline");
      Spline parsed;
      if (sp && DecodeSpline(*sp, &parsed) && SplineNeedsUsda11(parsed)) v11 = true;
    }
    os_ << (v11 ? "#usda 1.1\n" : "#usda 1.0\n");
    const Spec* root = Find("/");
    if (root) LayerMetadata(*root);
    if (const Value* order = root ? root->FindField("primOrder") : nullptr) {
      os_ << "\nreorder rootPrims = " << NameListText(order->strings) << "\n";
    }
    const Value* children = root ? root->FindField("primChildren") : nullptr;
    for (const auto& name : Ordered(children, "/", SpecForm::Prim)) {
      os_ << "\n";
      Prim("/" + name, name, 0);
    }
    return os_.str();
  }

 private:
  const Spec* Find(const std::string& p) const {
    auto it = by_path_.find(p);
    return it == by_path_.end() ? nullptr : it->second;
  }

  void Skip(const std::string& what) {
    if (skipped_) skipped_->push_back(what);
  }

  // Child names from an ordering field, falling back to any specs of the given form found
  // directly under parent (in document order) that the field does not list.
  std::vector<std::string> Ordered(const Value* field, const std::string& parent, SpecForm form) const {
    std::vector<std::string> names;
    std::set<std::string> seen;
    if (field) {
      for (const auto& n : field->strings) {
        if (seen.insert(n).second) names.push_back(n);
      }
    }
    for (const auto& s : doc_.specs) {
      if (s.form != form) continue;
      std::string prefix;
      if (form == SpecForm::Attribute || form == SpecForm::Relationship) {
        prefix = parent + ".";
      } else {
        prefix = (parent == "/" || parent.back() == '}') ? parent : parent + "/";
      }
      if (s.path.size() <= prefix.size() || s.path.compare(0, prefix.size(), prefix) != 0) continue;
      const std::string rest = s.path.substr(prefix.size());
      if (rest.find_first_of("/.{[") != std::string::npos) continue;
      if (seen.insert(rest).second) names.push_back(rest);
    }
    return names;
  }

  void LayerMetadata(const Spec& root) {
    std::vector<std::string> lines;
    const Value* subs = root.FindField("subLayers");
    const Value* offs = root.FindField("subLayerOffsets");
    for (const auto& f : root.fields) {
      const std::string& n = f.name;
      if (n == "primChildren" || n == "subLayerOffsets" || n == "primOrder") continue;
      if (n == "comment") {
        if (!f.value.strings.empty()) lines.push_back(quoted(f.value.strings[0]));
        continue;
      }
      if (n == "subLayers" && subs) {
        std::string s = "subLayers = [\n";
        for (std::size_t i = 0; i < subs->strings.size(); ++i) {
          s += indent(2) + asset(subs->strings[i]);
          if (offs && i < offs->layer_offsets.size()) {
            const LayerOffset& lo = offs->layer_offsets[i];
            if (lo.offset != 0 || lo.scale != 1) {
              s += " (offset = " + number(lo.offset, ValueType::Double) + "; scale = " + number(lo.scale, ValueType::Double) + ")";
            }
          }
          s += i + 1 < subs->strings.size() ? ",\n" : "\n";
        }
        lines.push_back(s + indent(1) + "]");
        continue;
      }
      if (n == "layerRelocates") {
        lines.push_back("relocates = " + value_text(f.value, 1));
        continue;
      }
      lines.push_back(Metadata(n, f.value, 1));
    }
    if (lines.empty()) return;
    os_ << "(\n";
    for (const auto& l : lines) os_ << indent(1) << l << "\n";
    os_ << ")\n";
  }

  // One metadata line (without indentation for the first line), handling list ops.
  std::string Metadata(const std::string& name, const Value& v, int depth) {
    if (v.list_op) return ListOpLines(name, v, depth);
    if (name == "variantSelection") return "variants = " + value_text(v, depth);
    if (name == "payload" && v.type == ValueType::Payload) return "payload = " + value_text(v, depth);
    // Metadata booleans are written as words, as OpenUSD does (attribute values stay 0 / 1).
    if (v.type == ValueType::Bool && !v.is_array && v.ints.size() == 1) {
      return MetadataName(name) + " = " + (v.ints[0] ? "true" : "false");
    }
    return MetadataName(name) + " = " + value_text(v, depth);
  }

  static std::string MetadataName(const std::string& field) {
    if (field == "inheritPaths") return "inherits";
    if (field == "variantSetNames") return "variantSets";
    if (field == "variantSelection") return "variants";
    if (field == "documentation") return "doc";
    return field;
  }

  std::string ListItems(const Value& op_value, const Value& items, int depth) {
    std::vector<std::string> out;
    switch (op_value.type) {
      case ValueType::ReferenceListOp:
      case ValueType::PayloadListOp:
        for (const auto& r : items.references) {
          out.push_back(reference_text(r, op_value.type == ValueType::PayloadListOp, depth + 1));
        }
        break;
      case ValueType::PathListOp:
        for (const auto& s : items.strings) out.push_back(path(s));
        break;
      case ValueType::TokenListOp:
      case ValueType::StringListOp:
        for (const auto& s : items.strings) out.push_back(quoted(s));
        break;
      case ValueType::IntListOp:
      case ValueType::Int64ListOp:
      case ValueType::UIntListOp:
        for (auto x : items.ints) out.push_back(std::to_string(x));
        break;
      case ValueType::UInt64ListOp:
        for (auto x : items.uints) out.push_back(std::to_string(x));
        break;
      default:
        break;
    }
    if (out.size() == 1 && op_value.type != ValueType::TokenListOp && op_value.type != ValueType::StringListOp &&
        op_value.type != ValueType::IntListOp && op_value.type != ValueType::Int64ListOp &&
        op_value.type != ValueType::UIntListOp && op_value.type != ValueType::UInt64ListOp) {
      return out[0];
    }
    if (op_value.type == ValueType::ReferenceListOp || op_value.type == ValueType::PayloadListOp) {
      std::string s = "[\n";
      for (std::size_t i = 0; i < out.size(); ++i) {
        s += indent(depth + 1) + out[i] + (i + 1 < out.size() ? ",\n" : "\n");
      }
      return s + indent(depth) + "]";
    }
    return list(out);
  }

  // A list op as one or more "[prepend ]name = [...]" lines joined by newline+indent.
  std::string ListOpLines(const std::string& field, const Value& v, int depth, const std::string& decl_prefix = "") {
    const ListOp& op = *v.list_op;
    const std::string name = decl_prefix + MetadataName(field);
    std::vector<std::string> lines;
    if (op.IsExplicit()) {
      if (op.explicit_items.ElementCount() == 0 && op.explicit_items.references.empty() &&
          op.explicit_items.strings.empty()) {
        lines.push_back(name + " = None");
      } else {
        lines.push_back(name + " = " + ListItems(v, op.explicit_items, depth));
      }
    }
    const std::pair<const char*, const Value*> ops[] = {{"delete ", &op.deleted_items},
                                                        {"add ", &op.added_items},
                                                        {"prepend ", &op.prepended_items},
                                                        {"append ", &op.appended_items},
                                                        {"reorder ", &op.ordered_items}};
    const std::uint8_t bits[] = {ListOp::kHasDeletedItems, ListOp::kHasAddedItems, ListOp::kHasPrependedItems,
                                 ListOp::kHasAppendedItems, ListOp::kHasOrderedItems};
    for (std::size_t i = 0; i < 5; ++i) {
      if (!(op.header & bits[i])) continue;
      const Value& items = *ops[i].second;
      if (items.strings.empty() && items.references.empty() && items.ints.empty() && items.uints.empty()) continue;
      lines.push_back(std::string(ops[i].first) + name + " = " + ListItems(v, items, depth));
    }
    std::string s;
    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (i) s += "\n" + indent(depth);
      s += lines[i];
    }
    return s;
  }

  static bool IsPrimStructural(const std::string& n) {
    return n == "specifier" || n == "typeName" || n == "primChildren" || n == "properties" ||
           n == "variantChildren" || n == "variantSetChildren" || n == "primOrder" || n == "propertyOrder";
  }

  static std::string NameListText(const std::vector<std::string>& names) {
    std::vector<std::string> q;
    for (const auto& n : names) q.push_back(quoted(n));
    return list(q);
  }

  void Prim(const std::string& p, const std::string& name, int depth) {
    const Spec* spec = Find(p);
    std::string spec_word = "over";
    std::string type;
    if (spec) {
      const Value* sp = spec->FindField("specifier");
      if (sp && !sp->ints.empty()) spec_word = sp->ints[0] == 0 ? "def" : sp->ints[0] == 2 ? "class" : "over";
      const Value* tn = spec->FindField("typeName");
      if (tn && !tn->strings.empty() && !tn->strings[0].empty()) type = tn->strings[0] + " ";
    }
    os_ << indent(depth) << spec_word << " " << type << quoted(name);
    PrimBody(spec, p, depth);
  }

  void PrimBody(const Spec* spec, const std::string& p, int depth) {
    std::vector<std::string> meta;
    if (spec) {
      for (const auto& f : spec->fields) {
        if (IsPrimStructural(f.name)) continue;
        meta.push_back(Metadata(f.name, f.value, depth + 1));
      }
    }
    if (!meta.empty()) {
      os_ << " (\n";
      for (const auto& m : meta) os_ << indent(depth + 1) << m << "\n";
      os_ << indent(depth) << ")";
    }
    os_ << "\n" << indent(depth) << "{\n";
    const Value* props = spec ? spec->FindField("properties") : nullptr;
    std::vector<std::string> prop_names = Ordered(props, p, SpecForm::Attribute);
    for (const auto& extra : Ordered(nullptr, p, SpecForm::Relationship)) {
      if (std::find(prop_names.begin(), prop_names.end(), extra) == prop_names.end()) prop_names.push_back(extra);
    }
    for (const auto& n : prop_names) Property(p + "." + n, n, depth + 1);
    if (const Value* po = spec ? spec->FindField("propertyOrder") : nullptr) {
      os_ << indent(depth + 1) << "reorder properties = " << NameListText(po->strings) << "\n";
    }
    if (const Value* no = spec ? spec->FindField("primOrder") : nullptr) {
      os_ << indent(depth + 1) << "reorder nameChildren = " << NameListText(no->strings) << "\n";
    }
    const Value* kids = spec ? spec->FindField("primChildren") : nullptr;
    const auto child_names = Ordered(kids, p, SpecForm::Prim);
    for (std::size_t i = 0; i < child_names.size(); ++i) {
      if (i || !prop_names.empty()) os_ << "\n";
      const std::string child = (p.back() == '}') ? p + child_names[i] : p + "/" + child_names[i];
      Prim(child, child_names[i], depth + 1);
    }
    std::vector<std::string> sets;
    if (const Value* f = spec ? spec->FindField("variantSetChildren") : nullptr) sets = f->strings;
    for (const auto& s : doc_.specs) {
      const std::string prefix = p + "{";
      if (s.form != SpecForm::VariantSet || s.path.size() < prefix.size() + 2 ||
          s.path.compare(0, prefix.size(), prefix) != 0 || s.path.compare(s.path.size() - 2, 2, "=}") != 0) {
        continue;
      }
      const std::string n = s.path.substr(prefix.size(), s.path.size() - prefix.size() - 2);
      if (n.find_first_of("{}/.=") == std::string::npos && std::find(sets.begin(), sets.end(), n) == sets.end()) {
        sets.push_back(n);
      }
    }
    for (const auto& set : sets) VariantSet(p, set, depth + 1);
    os_ << indent(depth) << "}\n";
  }

  void VariantSet(const std::string& prim, const std::string& set_name, int depth) {
    // Variant set specs live at "/Prim{set=}"; variants at "/Prim{set=variant}".
    const std::string& name = set_name;
    const Spec* vs = Find(prim + "{" + name + "=}");
    os_ << "\n" << indent(depth) << "variantSet " << quoted(name) << " = {\n";
    std::vector<std::string> variants;
    if (vs) {
      const Value* kids = vs->FindField("variantChildren");
      if (kids) variants = kids->strings;
    }
    for (const auto& s : doc_.specs) {
      const std::string prefix = prim + "{" + name + "=";
      if (s.form == SpecForm::Variant && s.path.compare(0, prefix.size(), prefix) == 0 && s.path.back() == '}') {
        const std::string v = s.path.substr(prefix.size(), s.path.size() - prefix.size() - 1);
        if (std::find(variants.begin(), variants.end(), v) == variants.end()) variants.push_back(v);
      }
    }
    for (const auto& v : variants) {
      const std::string vp = prim + "{" + name + "=" + v + "}";
      os_ << indent(depth + 1) << quoted(v);
      PrimBody(Find(vp), vp, depth + 1);
    }
    os_ << indent(depth) << "}\n";
  }

  void Property(const std::string& p, const std::string& name, int depth) {
    const Spec* spec = Find(p);
    if (!spec) return;
    const bool is_rel = spec->form == SpecForm::Relationship;
    std::string decl;
    const Value* custom = spec->FindField("custom");
    if (custom && !custom->ints.empty() && custom->ints[0]) decl += "custom ";
    const Value* var = spec->FindField("variability");
    if (var && !var->ints.empty() && var->ints[0] == 1 && !is_rel) decl += "uniform ";
    std::string type_name = "rel";
    if (!is_rel) {
      const Value* tn = spec->FindField("typeName");
      type_name = tn && !tn->strings.empty() ? tn->strings[0] : std::string();
      if (type_name.empty()) {
        const Value* def = spec->FindField("default");
        type_name = def ? UsdaTypeName(*def) : "float";
      }
    }
    decl += type_name + " " + name;
    // list op, connect and timeSamples lines keep "uniform" (OpenUSD needs it to parse them back)
    const std::string plain =
        (var && !var->ints.empty() && var->ints[0] == 1 && !is_rel ? "uniform " : "") + type_name + " " + name;

    std::vector<std::string> meta;
    const Value* def = nullptr;
    const Value* samples = nullptr;
    const Value* conns = nullptr;
    const Value* targets = nullptr;
    const Value* spline = nullptr;
    for (const auto& f : spec->fields) {
      const std::string& n = f.name;
      if (n == "custom" || n == "variability" || n == "typeName") continue;
      if (n == "default") def = &f.value;
      else if (n == "timeSamples") samples = &f.value;
      else if (n == "connectionPaths") conns = &f.value;
      else if (n == "targetPaths") targets = &f.value;
      else if (n == "spline") spline = &f.value;
      else if (n == "targetChildren" || n == "connectionChildren") continue;
      else meta.push_back(Metadata(n, f.value, depth + 1));
    }
    std::string meta_block;
    if (!meta.empty()) {
      meta_block = " (\n";
      for (const auto& m : meta) meta_block += indent(depth + 1) + m + "\n";
      meta_block += indent(depth) + ")";
    }
    if (is_rel) {
      if (targets && targets->list_op) {
        // Declaration first (carries metadata), then one line per list op component.
        os_ << indent(depth) << decl << meta_block << "\n";
        os_ << indent(depth) << ListOpLines("", *targets, depth, plain) << "\n";
        return;
      }
      os_ << indent(depth) << decl << meta_block << "\n";
      return;
    }
    os_ << indent(depth) << decl;
    if (def) os_ << " = " << value_text(*def, depth);
    os_ << meta_block << "\n";
    if (samples && samples->time_samples) {
      os_ << indent(depth) << plain << ".timeSamples = {\n";
      for (std::size_t i = 0; i < samples->time_samples->times.size(); ++i) {
        os_ << indent(depth + 1) << number(samples->time_samples->times[i], ValueType::Double) << ": "
            << value_text(samples->time_samples->values[i], depth + 1) << ",\n";
      }
      os_ << indent(depth) << "}\n";
    }
    if (spline) {
      Spline s;
      if (DecodeSpline(*spline, &s)) os_ << indent(depth) << plain << ".spline = " << FormatSplineText(s, depth) << "\n";
      else Skip(p + ".spline");
    }
    if (conns && conns->list_op) {
      os_ << indent(depth) << ListOpLines("", *conns, depth, plain + ".connect") << "\n";
    }
  }

  const CrateDocument& doc_;
  std::vector<std::string>* skipped_;
  std::unordered_map<std::string, const Spec*> by_path_;
  std::ostringstream os_;
};

}  // namespace

std::string UsdaTypeName(const Value& v) {
  std::string base;
  switch (v.type) {
    case ValueType::Bool: base = "bool"; break;
    case ValueType::UChar: base = "uchar"; break;
    case ValueType::Int: base = "int"; break;
    case ValueType::UInt: base = "uint"; break;
    case ValueType::Int64: base = "int64"; break;
    case ValueType::UInt64: base = "uint64"; break;
    case ValueType::Half: base = "half"; break;
    case ValueType::Float: base = "float"; break;
    case ValueType::Double: base = "double"; break;
    case ValueType::String: base = "string"; break;
    case ValueType::Token: base = "token"; break;
    case ValueType::Asset: base = "asset"; break;
    case ValueType::Matrix2d: base = "matrix2d"; break;
    case ValueType::Matrix3d: base = "matrix3d"; break;
    case ValueType::Matrix4d: base = "matrix4d"; break;
    case ValueType::Quatd: base = "quatd"; break;
    case ValueType::Quatf: base = "quatf"; break;
    case ValueType::Quath: base = "quath"; break;
    case ValueType::Vec2d: base = "double2"; break;
    case ValueType::Vec2f: base = "float2"; break;
    case ValueType::Vec2h: base = "half2"; break;
    case ValueType::Vec2i: base = "int2"; break;
    case ValueType::Vec3d: base = "double3"; break;
    case ValueType::Vec3f: base = "float3"; break;
    case ValueType::Vec3h: base = "half3"; break;
    case ValueType::Vec3i: base = "int3"; break;
    case ValueType::Vec4d: base = "double4"; break;
    case ValueType::Vec4f: base = "float4"; break;
    case ValueType::Vec4h: base = "half4"; break;
    case ValueType::Vec4i: base = "int4"; break;
    case ValueType::Dictionary: return "dictionary";
    case ValueType::TimeCode: base = "timecode"; break;
    case ValueType::PathExpression: base = "pathExpression"; break;
    case ValueType::TokenVector: return "token[]";
    case ValueType::StringVector: return "string[]";
    case ValueType::DoubleVector: return "double[]";
    case ValueType::Value:
    case ValueType::UnregisteredValue: return v.inner ? UsdaTypeName(*v.inner) : std::string();
    default: return std::string();
  }
  return v.is_array ? base + "[]" : base;
}

std::string FormatSplineText(const Spline& s, int depth) {
  std::string out = "{\n";
  const std::string in = indent(depth + 1);
  bool any_curve = false;
  for (std::size_t i = 0; i + 1 < s.knots.size(); ++i) any_curve = any_curve || s.knots[i].next_interp == SplineInterp::Curve;
  if (s.hermite) out += in + "hermite,\n";
  else if (any_curve) out += in + "bezier,\n";
  if (s.pre_extrap != SplineExtrap::Held) out += in + "pre: " + extrap_text(s.pre_extrap, s.pre_slope) + ",\n";
  if (s.post_extrap != SplineExtrap::Held) out += in + "post: " + extrap_text(s.post_extrap, s.post_slope) + ",\n";
  if (s.has_inner_loop) {
    out += in + "loop: (" + number(s.loop_start, ValueType::Double) + ", " + number(s.loop_end, ValueType::Double) + ", " +
           std::to_string(s.num_pre_loops) + ", " + std::to_string(s.num_post_loops) + ", " +
           number(s.loop_value_offset, ValueType::Double) + "),\n";
  }
  for (std::size_t i = 0; i < s.knots.size(); ++i) {
    const SplineKnot& k = s.knots[i];
    std::string line = in + number(k.time, ValueType::Double) + ": ";
    if (k.dual_valued) line += spline_value(k.pre_value, s) + " & ";
    line += spline_value(k.value, s);
    if (i == 0 || s.knots[i - 1].next_interp == SplineInterp::Curve)
      line += "; pre " + tangent_text(s, k.pre_width, k.pre_slope, k.pre_algorithm);
    switch (k.next_interp) {
      case SplineInterp::ValueBlock: line += "; post none"; break;
      case SplineInterp::Held: line += "; post held"; break;
      case SplineInterp::Linear: line += "; post linear"; break;
      case SplineInterp::Curve: line += "; post curve " + tangent_text(s, k.post_width, k.post_slope, k.post_algorithm); break;
    }
    if (k.custom_data && !k.custom_data->keys.empty()) line += "; " + inline_dictionary(k.custom_data.get());
    out += line + ",\n";
  }
  return out + indent(depth) + "}";
}

std::string FormatUsdaValue(const Value& value) { return value_text(value, 0); }

std::string ExportToUsda(const CrateDocument& doc, std::vector<std::string>* skipped_out) {
  Exporter e(doc, skipped_out);
  return e.Run();
}

}  // namespace freeusd::usdc

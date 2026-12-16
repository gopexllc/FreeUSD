/* SPDX-License-Identifier: MIT */

#include "freeusd/usdc/value.hpp"

#include <cmath>
#include <cstdio>
#include <sstream>

namespace freeusd::usdc {

namespace {

struct TypeInfo {
  const char* name;
  StorageKind storage;
  std::size_t components;
};

const TypeInfo& info(ValueType t) noexcept {
  static const TypeInfo kTable[] = {
      {"unknown", StorageKind::None, 0},
      {"bool", StorageKind::Int, 1},
      {"uchar", StorageKind::Int, 1},
      {"int", StorageKind::Int, 1},
      {"uint", StorageKind::Int, 1},
      {"int64", StorageKind::Int, 1},
      {"uint64", StorageKind::UInt64, 1},
      {"half", StorageKind::Real, 1},
      {"float", StorageKind::Real, 1},
      {"double", StorageKind::Real, 1},
      {"string", StorageKind::String, 1},
      {"token", StorageKind::String, 1},
      {"asset", StorageKind::String, 1},
      {"matrix2d", StorageKind::Real, 4},
      {"matrix3d", StorageKind::Real, 9},
      {"matrix4d", StorageKind::Real, 16},
      {"quatd", StorageKind::Real, 4},
      {"quatf", StorageKind::Real, 4},
      {"quath", StorageKind::Real, 4},
      {"double2", StorageKind::Real, 2},
      {"float2", StorageKind::Real, 2},
      {"half2", StorageKind::Real, 2},
      {"int2", StorageKind::Int, 2},
      {"double3", StorageKind::Real, 3},
      {"float3", StorageKind::Real, 3},
      {"half3", StorageKind::Real, 3},
      {"int3", StorageKind::Int, 3},
      {"double4", StorageKind::Real, 4},
      {"float4", StorageKind::Real, 4},
      {"half4", StorageKind::Real, 4},
      {"int4", StorageKind::Int, 4},
      {"dictionary", StorageKind::Composite, 0},
      {"TokenListOp", StorageKind::Composite, 0},
      {"StringListOp", StorageKind::Composite, 0},
      {"PathListOp", StorageKind::Composite, 0},
      {"ReferenceListOp", StorageKind::Composite, 0},
      {"IntListOp", StorageKind::Composite, 0},
      {"Int64ListOp", StorageKind::Composite, 0},
      {"UIntListOp", StorageKind::Composite, 0},
      {"UInt64ListOp", StorageKind::Composite, 0},
      {"PathVector", StorageKind::Composite, 0},
      {"TokenVector", StorageKind::Composite, 0},
      {"Specifier", StorageKind::Int, 1},
      {"Permission", StorageKind::Int, 1},
      {"Variability", StorageKind::Int, 1},
      {"VariantSelectionMap", StorageKind::Composite, 0},
      {"TimeSamples", StorageKind::Composite, 0},
      {"Payload", StorageKind::Composite, 0},
      {"DoubleVector", StorageKind::Composite, 0},
      {"LayerOffsetVector", StorageKind::Composite, 0},
      {"StringVector", StorageKind::Composite, 0},
      {"ValueBlock", StorageKind::None, 0},
      {"Value", StorageKind::Composite, 0},
      {"UnregisteredValue", StorageKind::Composite, 0},
      {"UnregisteredValueListOp", StorageKind::Composite, 0},
      {"PayloadListOp", StorageKind::Composite, 0},
      {"timecode", StorageKind::Real, 1},
      {"pathExpression", StorageKind::String, 1},
      {"Relocates", StorageKind::Composite, 0},
      {"Splines", StorageKind::Composite, 0},
  };
  const auto idx = static_cast<std::size_t>(t);
  return idx < sizeof(kTable) / sizeof(kTable[0]) ? kTable[idx] : kTable[0];
}

void format_real(std::ostringstream& os, double v) {
  if (std::isnan(v)) {
    os << "nan";
  } else if (std::isinf(v)) {
    os << (v < 0 ? "-inf" : "inf");
  } else {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    os << buf;
  }
}

void format_quoted(std::ostringstream& os, const std::string& s) {
  os << '"';
  for (char c : s) {
    if (c == '"' || c == '\\') os << '\\';
    if (c == '\n') {
      os << "\\n";
      continue;
    }
    os << c;
  }
  os << '"';
}

void format_value(std::ostringstream& os, const Value& v);

void format_dictionary(std::ostringstream& os, const Dictionary* d) {
  os << '{';
  if (d) {
    for (std::size_t i = 0; i < d->keys.size(); ++i) {
      if (i) os << ", ";
      format_quoted(os, d->keys[i]);
      os << ": ";
      format_value(os, d->values[i]);
    }
  }
  os << '}';
}

void format_reference(std::ostringstream& os, const Reference& r) {
  os << '@' << r.asset_path << '@' << '<' << r.prim_path << '>';
  os << "(offset=";
  format_real(os, r.layer_offset.offset);
  os << ", scale=";
  format_real(os, r.layer_offset.scale);
  if (r.custom_data) {
    os << ", customData=";
    format_dictionary(os, r.custom_data.get());
  }
  os << ')';
}

void format_items(std::ostringstream& os, const Value& v) {
  os << '[';
  bool first = true;
  auto sep = [&] {
    if (!first) os << ", ";
    first = false;
  };
  for (const auto& s : v.strings) {
    sep();
    format_quoted(os, s);
  }
  for (auto i : v.ints) {
    sep();
    os << i;
  }
  for (auto u : v.uints) {
    sep();
    os << u;
  }
  for (const auto& r : v.references) {
    sep();
    format_reference(os, r);
  }
  os << ']';
}

void format_value(std::ostringstream& os, const Value& v) {
  os << ValueTypeName(v.type);
  if (v.is_array) os << "[]";
  os << ' ';
  const TypeInfo& ti = info(v.type);
  switch (ti.storage) {
    case StorageKind::None:
      os << "None";
      return;
    case StorageKind::Int:
    case StorageKind::UInt64:
    case StorageKind::Real:
    case StorageKind::String: {
      const std::size_t n = ti.storage == StorageKind::Int      ? v.ints.size()
                            : ti.storage == StorageKind::UInt64 ? v.uints.size()
                            : ti.storage == StorageKind::Real   ? v.reals.size()
                                                                : v.strings.size();
      const std::size_t comps = ti.components ? ti.components : 1;
      const bool tuple = comps > 1;
      if (v.is_array) os << '[';
      for (std::size_t i = 0; i < n; ++i) {
        if (i % comps == 0) {
          if (i) os << ", ";
          if (tuple) os << '(';
        } else {
          os << ", ";
        }
        if (ti.storage == StorageKind::Int) os << v.ints[i];
        if (ti.storage == StorageKind::UInt64) os << v.uints[i];
        if (ti.storage == StorageKind::Real) format_real(os, v.reals[i]);
        if (ti.storage == StorageKind::String) format_quoted(os, v.strings[i]);
        if (tuple && i % comps == comps - 1) os << ')';
      }
      if (v.is_array) os << ']';
      return;
    }
    case StorageKind::Composite:
      break;
  }
  switch (v.type) {
    case ValueType::Dictionary:
      format_dictionary(os, v.dictionary.get());
      return;
    case ValueType::TokenListOp:
    case ValueType::StringListOp:
    case ValueType::PathListOp:
    case ValueType::ReferenceListOp:
    case ValueType::PayloadListOp:
    case ValueType::IntListOp:
    case ValueType::Int64ListOp:
    case ValueType::UIntListOp:
    case ValueType::UInt64ListOp:
    case ValueType::UnregisteredValueListOp: {
      const ListOp* op = v.list_op.get();
      if (!op) {
        os << "{}";
        return;
      }
      os << '{';
      bool first = true;
      auto list = [&](const char* name, std::uint8_t bit, const Value& items) {
        if (!(op->header & bit)) return;
        if (!first) os << ", ";
        first = false;
        os << name << '=';
        if (v.type == ValueType::UnregisteredValueListOp) {
          os << '[';
          if (items.dictionary) {
            for (std::size_t i = 0; i < items.dictionary->values.size(); ++i) {
              if (i) os << ", ";
              format_value(os, items.dictionary->values[i]);
            }
          }
          os << ']';
        } else {
          format_items(os, items);
        }
      };
      if (op->IsExplicit()) {
        os << "explicit";
        first = false;
      }
      list("explicitItems", ListOp::kHasExplicitItems, op->explicit_items);
      list("addedItems", ListOp::kHasAddedItems, op->added_items);
      list("prependedItems", ListOp::kHasPrependedItems, op->prepended_items);
      list("appendedItems", ListOp::kHasAppendedItems, op->appended_items);
      list("deletedItems", ListOp::kHasDeletedItems, op->deleted_items);
      list("orderedItems", ListOp::kHasOrderedItems, op->ordered_items);
      os << '}';
      return;
    }
    case ValueType::PathVector:
    case ValueType::TokenVector:
    case ValueType::StringVector:
      format_items(os, v);
      return;
    case ValueType::DoubleVector:
      os << '[';
      for (std::size_t i = 0; i < v.reals.size(); ++i) {
        if (i) os << ", ";
        format_real(os, v.reals[i]);
      }
      os << ']';
      return;
    case ValueType::LayerOffsetVector:
      os << '[';
      for (std::size_t i = 0; i < v.layer_offsets.size(); ++i) {
        if (i) os << ", ";
        os << '(';
        format_real(os, v.layer_offsets[i].offset);
        os << ", ";
        format_real(os, v.layer_offsets[i].scale);
        os << ')';
      }
      os << ']';
      return;
    case ValueType::VariantSelectionMap:
    case ValueType::Relocates:
      os << '{';
      for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) {
        if (i) os << ", ";
        format_quoted(os, v.strings[i]);
        os << ": ";
        format_quoted(os, v.strings[i + 1]);
      }
      os << '}';
      return;
    case ValueType::Payload:
      if (!v.references.empty()) format_reference(os, v.references[0]);
      return;
    case ValueType::TimeSamples:
      os << '{';
      if (v.time_samples) {
        for (std::size_t i = 0; i < v.time_samples->times.size(); ++i) {
          if (i) os << ", ";
          format_real(os, v.time_samples->times[i]);
          os << ": ";
          format_value(os, v.time_samples->values[i]);
        }
      }
      os << '}';
      return;
    case ValueType::Value:
    case ValueType::UnregisteredValue:
      if (v.inner) {
        format_value(os, *v.inner);
      } else {
        os << "None";
      }
      return;
    case ValueType::Splines:
      os << "<" << v.bytes.size() << " spline bytes>";
      if (v.dictionary) {
        os << ' ';
        format_dictionary(os, v.dictionary.get());
      }
      return;
    default:
      os << "?";
      return;
  }
}

}  // namespace

const char* ValueTypeName(ValueType type) noexcept { return info(type).name; }

StorageKind ValueTypeStorage(ValueType type) noexcept { return info(type).storage; }

std::size_t ValueTypeComponentCount(ValueType type) noexcept { return info(type).components; }

const char* SpecFormName(SpecForm form) noexcept {
  switch (form) {
    case SpecForm::Unknown: return "Unknown";
    case SpecForm::Attribute: return "Attribute";
    case SpecForm::Connection: return "Connection";
    case SpecForm::Expression: return "Expression";
    case SpecForm::Mapper: return "Mapper";
    case SpecForm::MapperArg: return "MapperArg";
    case SpecForm::Prim: return "Prim";
    case SpecForm::Layer: return "Layer";
    case SpecForm::Relationship: return "Relationship";
    case SpecForm::RelationshipTarget: return "RelationshipTarget";
    case SpecForm::Variant: return "Variant";
    case SpecForm::VariantSet: return "VariantSet";
  }
  return "Unknown";
}

std::size_t Value::ElementCount() const noexcept {
  const TypeInfo& ti = info(type);
  const std::size_t comps = ti.components ? ti.components : 1;
  switch (ti.storage) {
    case StorageKind::Int: return ints.size() / comps;
    case StorageKind::UInt64: return uints.size() / comps;
    case StorageKind::Real: return reals.size() / comps;
    case StorageKind::String: return strings.size();
    default: return 0;
  }
}

std::string FormatValue(const Value& value) {
  std::ostringstream os;
  format_value(os, value);
  return os.str();
}

}  // namespace freeusd::usdc

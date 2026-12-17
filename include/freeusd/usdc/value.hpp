#pragma once
/* SPDX-License-Identifier: MIT */

// Generic value model for spec-conformant USDC (Crate) documents.
//
// Clean-room implementation of AOUSD Core Specification 1.0, section 16.3 ("Binary").
// The model is deliberately type-generic: every value records its spec type id and stores
// its payload in flat, typed buffers so that it can be bridged to C, Python, Go, Rust and D
// without one wrapper per value type.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "freeusd/export.hpp"

namespace freeusd::usdc {

/// Value type ids from the Core Specification type table (16.3.10.1).
enum class ValueType : std::uint8_t {
  Invalid = 0,
  Bool = 1,
  UChar = 2,
  Int = 3,
  UInt = 4,
  Int64 = 5,
  UInt64 = 6,
  Half = 7,
  Float = 8,
  Double = 9,
  String = 10,
  Token = 11,
  Asset = 12,
  Matrix2d = 13,
  Matrix3d = 14,
  Matrix4d = 15,
  Quatd = 16,
  Quatf = 17,
  Quath = 18,
  Vec2d = 19,
  Vec2f = 20,
  Vec2h = 21,
  Vec2i = 22,
  Vec3d = 23,
  Vec3f = 24,
  Vec3h = 25,
  Vec3i = 26,
  Vec4d = 27,
  Vec4f = 28,
  Vec4h = 29,
  Vec4i = 30,
  Dictionary = 31,
  TokenListOp = 32,
  StringListOp = 33,
  PathListOp = 34,
  ReferenceListOp = 35,
  IntListOp = 36,
  Int64ListOp = 37,
  UIntListOp = 38,
  UInt64ListOp = 39,
  PathVector = 40,
  TokenVector = 41,
  Specifier = 42,
  Permission = 43,
  Variability = 44,
  VariantSelectionMap = 45,
  TimeSamples = 46,
  Payload = 47,
  DoubleVector = 48,
  LayerOffsetVector = 49,
  StringVector = 50,
  ValueBlock = 51,
  Value = 52,
  UnregisteredValue = 53,
  UnregisteredValueListOp = 54,
  PayloadListOp = 55,
  TimeCode = 56,
  PathExpression = 57,
  Relocates = 58,
  Splines = 59,
};

/// Highest type id this implementation knows.
constexpr std::uint8_t kMaxValueTypeId = 59;

/// Spec forms from the Core Specification (16.3.8.4.6). Values 2-5 and 9 are compatibility forms.
enum class SpecForm : std::uint32_t {
  Unknown = 0,
  Attribute = 1,
  Connection = 2,
  Expression = 3,
  Mapper = 4,
  MapperArg = 5,
  Prim = 6,
  Layer = 7,
  Relationship = 8,
  RelationshipTarget = 9,
  Variant = 10,
  VariantSet = 11,
};

/// Spec name of a value type, e.g. ``"float3"`` or ``"TokenListOp"``. Unknown ids return ``"unknown"``.
FREEUSD_API const char* ValueTypeName(ValueType type) noexcept;

/// Spec name of a spec form, e.g. ``"Prim"``.
FREEUSD_API const char* SpecFormName(SpecForm form) noexcept;

/// How a value type stores its components in ``Value``.
enum class StorageKind : std::uint8_t {
  None,       ///< No payload (ValueBlock, Invalid).
  Int,        ///< ``Value::ints`` (bool, uchar, int, uint, int64, int tuples, enums).
  UInt64,     ///< ``Value::uints``.
  Real,       ///< ``Value::reals`` (half, float, double, tuples, quaternions, matrices, TimeCode).
  String,     ///< ``Value::strings`` (string, token, asset, path expression).
  Composite,  ///< Structured payload (dictionary, list ops, vectors, references, time samples, ...).
};

/// Storage kind and per-element component count of a scalar or array element of \p type.
FREEUSD_API StorageKind ValueTypeStorage(ValueType type) noexcept;
FREEUSD_API std::size_t ValueTypeComponentCount(ValueType type) noexcept;

struct Dictionary;
struct ListOp;
struct TimeSamples;

/// Layer offset: time offset and scale (16.3.10.20).
struct LayerOffset {
  double offset = 0.0;
  double scale = 1.0;
};

struct Value;

/// Reference or payload (16.3.10.21). ``custom_data`` is only present for references.
struct Reference {
  std::string asset_path;
  std::string prim_path;
  LayerOffset layer_offset;
  std::shared_ptr<Dictionary> custom_data;
};

/// One decoded value.
///
/// Numeric data is flattened: an array of ``float3`` with N elements stores 3*N entries in
/// ``reals``. Quaternions keep the on-disk order (imaginary i, j, k, then real). Matrices are
/// row-major. ``half`` values are widened to double exactly.
struct FREEUSD_API Value {
  ValueType type = ValueType::Invalid;
  bool is_array = false;

  std::vector<std::int64_t> ints;
  std::vector<std::uint64_t> uints;
  std::vector<double> reals;
  /// Scalar strings, string arrays, token/string/path vectors, and key/value pairs for
  /// ``VariantSelectionMap`` and ``Relocates`` (flattened: key0, value0, key1, value1, ...).
  std::vector<std::string> strings;
  /// ``Payload`` (one entry) and reference/payload list items.
  std::vector<Reference> references;
  /// ``LayerOffsetVector`` entries.
  std::vector<LayerOffset> layer_offsets;
  std::shared_ptr<Dictionary> dictionary;
  std::shared_ptr<ListOp> list_op;
  std::shared_ptr<TimeSamples> time_samples;
  /// ``Value`` and ``UnregisteredValue`` indirections.
  std::shared_ptr<Value> inner;
  /// Raw bytes for ``Splines`` (spline blob; custom data in ``dictionary`` keyed by time text).
  std::vector<std::uint8_t> bytes;

  /// Number of array elements, or 1 for a non-empty scalar of a fixed-size type.
  std::size_t ElementCount() const noexcept;
};

/// Dictionary in on-disk order. Keys are unique within a dictionary.
struct Dictionary {
  std::vector<std::string> keys;
  std::vector<Value> values;
};

/// List operation (16.3.10.25). Each list is a ``Value`` holding items of the list op's core
/// type (for example a token array, or references); ``present_mask`` reports which lists were
/// authored using the header bits from the specification.
struct ListOp {
  static constexpr std::uint8_t kMakeExplicit = 0x01;
  static constexpr std::uint8_t kHasExplicitItems = 0x02;
  static constexpr std::uint8_t kHasAddedItems = 0x04;
  static constexpr std::uint8_t kHasDeletedItems = 0x08;
  static constexpr std::uint8_t kHasOrderedItems = 0x10;
  static constexpr std::uint8_t kHasPrependedItems = 0x20;
  static constexpr std::uint8_t kHasAppendedItems = 0x40;

  std::uint8_t header = 0;
  Value explicit_items;
  Value added_items;
  Value prepended_items;
  Value appended_items;
  Value deleted_items;
  Value ordered_items;

  bool IsExplicit() const noexcept { return (header & kMakeExplicit) != 0; }
};

/// Time samples (16.3.10.31): parallel arrays of times and values.
struct TimeSamples {
  std::vector<double> times;
  std::vector<Value> values;
};

/// Deterministic, human-readable text for a value (used by tests, dumps and bindings).
FREEUSD_API std::string FormatValue(const Value& value);

}  // namespace freeusd::usdc

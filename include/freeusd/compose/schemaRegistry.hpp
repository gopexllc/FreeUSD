#pragma once
/* SPDX-License-Identifier: MIT */

// Schema registry: prim and API schema definitions for OpenUSD v26.11 (typed schemas, API
// schemas, their inheritance, built-in API schemas, and every property with its type,
// variability, fallback value and allowed tokens).
//
// The data is embedded from schemas/openusd-v26.11/*.usda, which tools/schemagen reduces from
// the published generatedSchema.usda / schema.usda files (documentation removed). See
// docs/schema-registry.md.

#include <optional>
#include <string>
#include <vector>

#include "freeusd/export.hpp"
#include "freeusd/usdc/value.hpp"

namespace freeusd::compose {

enum class SchemaKind {
  AbstractBase,      ///< Typed or APISchemaBase themselves.
  AbstractTyped,     ///< Typed schema with no type name of its own (e.g. Imageable, Gprim).
  ConcreteTyped,     ///< Typed schema usable as a prim type name (e.g. Mesh).
  NonAppliedAPI,
  SingleApplyAPI,
  MultipleApplyAPI,
};

FREEUSD_API const char* SchemaKindName(SchemaKind kind) noexcept;

struct SchemaProperty {
  std::string name;  ///< For multiple-apply schemas this may contain "__INSTANCE_NAME__".
  bool relationship = false;
  std::string type_name;  ///< USDA type name of an attribute (e.g. "point3f[]").
  bool uniform = false;
  std::optional<freeusd::usdc::Value> fallback;
  std::vector<std::string> allowed_tokens;
};

struct SchemaInfo {
  std::string name;
  std::string library;  ///< e.g. "usdGeom".
  std::string base;     ///< Base schema name; empty for Typed and APISchemaBase.
  SchemaKind kind = SchemaKind::AbstractTyped;
  std::vector<std::string> builtin_api_schemas;  ///< apiSchemas the definition applies itself.
  std::vector<SchemaProperty> properties;        ///< Flattened: includes inherited properties.

  const SchemaProperty* FindProperty(const std::string& name) const noexcept;
};

class FREEUSD_API SchemaRegistry {
 public:
  /// The registry of the embedded OpenUSD v26.11 schema data (built once, thread-safe).
  static const SchemaRegistry& Get();

  const std::vector<SchemaInfo>& Schemas() const noexcept { return schemas_; }
  const SchemaInfo* Find(const std::string& name) const noexcept;

  /// True when \p schema is \p base or derives from it.
  bool IsA(const std::string& schema, const std::string& base) const;

  /// Properties a prim gets from its type and applied API schemas ("Name" or "Name:instance"
  /// entries; built-in API schemas of each are included), in a stable sorted order, with
  /// "__INSTANCE_NAME__" replaced for multiple-apply instances.
  std::vector<SchemaProperty> PrimDefinition(const std::string& type_name,
                                             const std::vector<std::string>& applied_api_schemas) const;

  /// Library version the data was taken from ("26.11").
  static const char* SourceVersion() noexcept { return "26.11"; }

 private:
  SchemaRegistry();
  std::vector<SchemaInfo> schemas_;
};

}  // namespace freeusd::compose

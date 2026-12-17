#pragma once
/* SPDX-License-Identifier: MIT */

// JSON snapshot of a composed stage: one stable text form that every language binding returns
// byte for byte (the cross-language contract), and that the OpenUSD differential script reads.
//
// {"errors": [...], "prims": [{"path", "specifier", "typeName", "active", "kind", "children",
//  "properties", "variants", "customData", "apiSchemas",
//  "attrs": {name: {"default", "samples", "at": [values at JsonOptions::times], "connections"}},
//  "rels": {name: [targets]}}]}
// Quaternions are written real part first; non-finite numbers as the strings "nan", "inf".

#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

struct JsonOptions {
  /// Stage times at which every attribute is also evaluated ("at").
  std::vector<double> times = {-5, 0, 0.5, 1, 2.5, 7, 10, 13, 24, 100};
  /// Also write per prim "isA" (typed schemas it is), "propertyNames" (authored and schema
  /// defined) and "schemaValues" (each schema attribute's default-time value, fallback if not
  /// authored). Off in the contract snapshots.
  bool schema = false;
  /// Write asset values with variable expressions evaluated (off in the contract snapshots).
  bool evaluate_assets = false;
  /// Also write per prim "loaded" and "hasPayload" (off in the contract snapshots).
  bool load_state = false;
};

FREEUSD_API std::string ToJson(const ComposedStage& stage, const JsonOptions& options = {});

/// One value as JSON (same encoding as ToJson).
FREEUSD_API std::string ValueToJson(const Value& value);

/// The schema registry as JSON: {"version", "schemas": [{"name", "library", "base", "kind",
/// "builtinApiSchemas", "properties": [{"name", "relationship"} or {"name", "typeName",
/// "uniform", "fallback", "allowedTokens"?}]}]}. Properties include inherited ones.
FREEUSD_API std::string SchemaRegistryToJson();

}  // namespace freeusd::compose

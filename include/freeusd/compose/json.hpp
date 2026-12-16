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
};

FREEUSD_API std::string ToJson(const ComposedStage& stage, const JsonOptions& options = {});

/// One value as JSON (same encoding as ToJson).
FREEUSD_API std::string ValueToJson(const Value& value);

}  // namespace freeusd::compose

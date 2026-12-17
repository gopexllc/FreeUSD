#pragma once
/* SPDX-License-Identifier: MIT */

// Variable expressions: backtick-quoted expressions such as `"${ASSET}/model.usda"` in asset
// paths and variant selections, evaluated against a layer stack's expressionVariables.
// Clean-room: behavior from OpenUSD's public user guide and black-box comparison
// (scripts/varexpr_openusd_conformance.py); see docs/variable-expressions.md.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "freeusd/export.hpp"

namespace freeusd::usdc {
struct Dictionary;
}

namespace freeusd::compose {

/// A value an expression variable holds or an expression produces.
struct ExprValue {
  enum class Kind : std::uint8_t { None, Bool, Int, String, BoolList, IntList, StringList, EmptyList };
  Kind kind = Kind::None;
  bool b = false;
  std::int64_t i = 0;
  std::string s;
  std::vector<bool> bools;
  std::vector<std::int64_t> ints;
  std::vector<std::string> strings;

  static ExprValue Bool(bool v);
  static ExprValue Int(std::int64_t v);
  static ExprValue String(std::string v);
  bool operator==(const ExprValue& o) const;
  bool operator!=(const ExprValue& o) const { return !(*this == o); }
  /// JSON form: null, true, 3, "s", [..].
  std::string ToJson() const;
};

using ExprVariables = std::map<std::string, ExprValue>;

struct ExprResult {
  ExprValue value;                  ///< None when there are errors.
  std::vector<std::string> errors;  ///< Empty on success.
  std::vector<std::string> used_variables;
};

/// True when \p s is written as an expression (starts and ends with a backtick).
FREEUSD_API bool IsVariableExpression(const std::string& s);

/// Parse and evaluate \p expression against \p variables. A string variable whose value is
/// itself an expression is evaluated recursively.
FREEUSD_API ExprResult EvaluateVariableExpression(const std::string& expression, const ExprVariables& variables);

/// Variables from an expressionVariables dictionary (string, int, int64, bool and their arrays;
/// other entries are ignored).
FREEUSD_API ExprVariables VariablesFromDictionary(const freeusd::usdc::Dictionary& dict);

/// Variables from USDA dictionary text such as `{ string A = "x"  int64 N = 2 }`.
FREEUSD_API bool VariablesFromUsda(const std::string& dictionary_text, ExprVariables* out, std::string* err = nullptr);

/// {"value": <json>, "errors": [...]} for an expression and USDA dictionary text of variables.
FREEUSD_API std::string EvaluateVariableExpressionJson(const std::string& expression, const std::string& dictionary_text);

}  // namespace freeusd::compose

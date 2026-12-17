# Variable expressions

FreeUSD evaluates variable expressions: backtick-quoted expressions such as
`` `"${ASSET}/model.usda"` `` in asset paths and variant selections, using the
`expressionVariables` layer metadata. The Core Specification 1.0 lists
`expressionVariables` as out of scope, so the behavior follows OpenUSD's public user guide
and black-box comparison with OpenUSD 26.11 (no OpenUSD source was read).

Code: `include/freeusd/compose/variableExpression.hpp`, `src/compose/variableExpression.cpp`,
and the composition engine in `src/compose/stage.cpp`.

## Language

- An expression is a string that starts and ends with a backtick. The body is one term with
  no surrounding spaces.
- Terms: string literals (`"..."` or `'...'`, with `\` escapes), integers (64-bit, optional
  `-`), `true`/`True`/`false`/`False`, `None`/`none`, lists (`[1, 2]`, one element type, no
  nesting, no `None`), variables `${NAME}` or `${NAME:fallback}` (the fallback is a literal),
  and function calls.
- Inside a string literal, `${NAME}` is replaced by a string variable. A variable that is not
  defined (and has no fallback) is left as written; a non-string variable is an error.
- A string variable whose value is itself an expression is evaluated, with cycle detection.
- Functions: `defined`, `if` (2 or 3 arguments; both branches must have the same type or be
  None), `and`, `or` (short-circuit), `not`, `eq`, `neq`, `lt`, `leq`, `gt`, `geq`,
  `contains`, `matches_regex` (POSIX extended, search anywhere), `at` (negative indexes
  allowed), `len`.
- Variables may be string, int, int64, bool, or arrays of those. Other types are an error only
  when used.

## Composition

- A layer stack's variables are its root layer's `expressionVariables`. Sublayers' variables
  are ignored.
- A referenced or payloaded layer stack gets its own root layer's variables, overridden by the
  variables of the stack that references it. The same layer opened with different variables is
  a different layer stack.
- Expressions are evaluated in sublayer paths, reference and payload asset paths, and variant
  selections. An expression that fails is reported in the stage errors and the arc is skipped.
- Asset-valued attributes keep their authored text; `ComposedStage::EvaluateAssetPaths` (C ABI
  `freeusd_composed_stage_evaluated_value_at_time_json_utf8`, and every binding) evaluates them
  with the variables of the layer stack that authored the value. A failed expression gives "".
- `freeusd_evaluate_variable_expression_json_utf8` (Python
  `freeusd.compose.evaluate_variable_expression`, Go `EvaluateVariableExpressionJSON`, Rust
  `evaluate_variable_expression_json`, D `evaluateVariableExpressionJson`) evaluates one
  expression against variables given as USDA dictionary text.

## Checks

`scripts/varexpr_openusd_conformance.py` compares against OpenUSD as a local black box:
20,000 of 20,000 random expressions give the same value (or both fail), and 200 of 200 random
scenes with expressions in sublayers, references, payloads, variant selections and asset
values compose the same. A few expressions make OpenUSD raise instead of reporting an error
(comparisons with typed empty lists); those are not compared.

Not yet: expressions in the session layer's variables (FreeUSD stages have no session layer),
and error message text, which differs from OpenUSD's.

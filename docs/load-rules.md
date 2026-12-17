# Payload load rules and population masks

`freeusd::compose::ComposedStage` can open a stage with only some payloads loaded, and with
only part of the namespace populated. Behavior follows OpenUSD v26.11, observed as a black box
(the Core Specification 1.0 does not cover stage loading), and is checked against it by
`scripts/load_openusd_conformance.py` (300 of 300 random scenes match: prims in order,
loaded state, has-payload state and attribute values).

## Load rules

`StageOptions::load_rules` is a list of (path, rule) pairs. Rules are `All` (load the prim's
payloads and everything below it), `Only` (load the prim's payloads, nothing below it) and
`None` (load nothing at or below it). A later rule at the same path replaces an earlier one.
With no rules, `StageOptions::load_payloads` decides (true loads everything).

The effective rule for a prim:

1. Take the rule at the nearest path at or above the prim. No such rule means `All`.
2. An `Only` rule applies to its own path. Below it, the effective rule is `None`.
3. A prim whose rule is `None` still becomes `Only` when one of the top-most rules below it is
   `All` or `Only` (a rule nested under another rule below the prim does not count).

`"/:none"` as the first rule starts from nothing loaded.

Payload inclusion is decided by the prim whose index is being built, and applies to payloads
it reaches through its references too. Payloads on the ancestors of a reference target in
another layer stack are always included.

## Load state

Each `ComposedPrim` carries:

- `has_payload`: the prim has a payload arc, directly or through a reference, loaded or not.
  A prim whose only payload is an ancestral one (it references a child of a prim with a
  payload) does not count.
- `loaded`: false when the prim or one of its ancestors has a payload that the rules leave
  unloaded.

## Population mask

`StageOptions::population_mask` lists paths. Only prims at, above or below one of them are
populated. An empty mask, or one holding `/`, populates everything. Prototypes are not
filtered.

## Text form and bindings

`ParseLoadRulesAndMask("/A:all,/A/B:none,/C:only", "/A,/B", &options)` fills both lists (comma
or newline separated). The same text is accepted by:

| Layer | Open | Load state |
| --- | --- | --- |
| C | `freeusd_composed_stage_open_ex_utf8(path, rules, mask)` | `freeusd_composed_stage_prim_load_state` (bit 1 loaded, bit 2 has payload, -1 missing) |
| Python | `ComposedStage.open_with_load_rules(path, [(path, rule)], [mask paths])` | `is_loaded`, `has_payload` |
| Go | `OpenComposedStageWithLoadRules(path, rules, mask)` | `LoadState` |
| Rust | `ComposedStage::open_with_load_rules(path, rules, mask)` | `load_state` |
| D | `ComposedStage.openWithLoadRules(path, rules, mask)` | `loadState` |

`freeusd_composedump --load-rules R --mask M --load-state` writes `loaded` and `hasPayload` per
prim into the JSON snapshot.

## Not covered yet

Changing rules on an open stage (`Load` / `Unload` in OpenUSD) means reopening it with new
options. Edit targets that write are tracked separately in the roadmap.

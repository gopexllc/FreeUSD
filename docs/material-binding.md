# Material binding resolution

`freeusd::compose::ComputeBoundMaterial` (`include/freeusd/compose/shade.hpp`) finds the
material bound to a prim on a composed stage, for a material purpose, with the rules of
OpenUSD 26.11. The rules were worked out from OpenUSD's public schema documentation and checked
as a black box by `scripts/shade_openusd_conformance.py`, which compares every prim and purpose
of random scenes (500 of 500 match). No OpenUSD output or source is stored in this repository.

## API

| Language | Bound material of one prim | Every prim as JSON |
| --- | --- | --- |
| C++ | `ComputeBoundMaterial(stage, path, purpose, &out)` | `MaterialBindingsToJson(stage, purposes)` |
| C | `freeusd_composed_stage_bound_material_utf8` | `freeusd_composed_stage_material_bindings_json_utf8` |
| Python | `ComposedStage.bound_material(path, purpose)` | `material_bindings_json(purposes)` |
| Go | `BoundMaterial(path, purpose)` | `MaterialBindingsJSON(purposes)` |
| Rust | `bound_material(path, purpose)` | `material_bindings_json(purposes)` |
| D | `boundMaterial(path, purpose, material, binding)` | `materialBindingsJson(purposes)` |

`freeusd_composedump --shade allPurpose,full,preview root.usda` prints the JSON.

The result is the material path and the winning binding relationship. When the winning binding
targets a prim that is not a Material (or does not exist), the material is empty but the binding
is still reported, as OpenUSD does.

## Rules

- Bindings are relationships on the prim or its ancestors:
  - `material:binding` (all purposes) and `material:binding:<purpose>`, with exactly one target;
  - `material:binding:collection:<name>` and `material:binding:collection:<purpose>:<name>`,
    with exactly two targets, a collection (`/P.collection:c`) and a material, in either order.
    They apply when the collection includes the prim being resolved.
- For a purpose other than all-purpose, the whole ancestor chain is searched for bindings of
  that purpose first; only when none applies is it searched again for all-purpose bindings.
- Walking from the prim up to the root, at each prim: its direct binding wins if nothing has won
  yet or if it is `bindMaterialAs = "strongerThanDescendants"`; then its collection bindings,
  in property name order, are tried and the first that includes the prim wins if nothing has won
  yet, if a binding of this same prim just won, or if it is stronger than descendants. So the
  closest binding wins, a collection binding beats the direct binding of the same prim, and the
  outermost "strongerThanDescendants" binding beats everything below it.
- Bindings count whether or not MaterialBindingAPI is applied to the prim (OpenUSD only warns).

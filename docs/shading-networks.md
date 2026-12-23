# Shading networks

`include/freeusd/compose/shade.hpp` follows UsdShade networks on a composed stage with the
rules of OpenUSD 26.11. The rules come from OpenUSD's public UsdShade documentation and were
checked as a black box by `scripts/shadenet_openusd_conformance.py`: random materials, node
graphs and coordinate system bindings are evaluated by both libraries and compared (500 of 500
match). No OpenUSD output or source is stored here.

## API

| Language | Value-producing attributes | Material terminal source | Coordinate system bindings | Whole stage as JSON |
| --- | --- | --- | --- | --- |
| C++ | `ComputeValueProducingAttributes` | `ComputeMaterialSource` | `ComputeCoordSysBindings` | `ShadeNetworkToJson` |
| C | `freeusd_composed_stage_value_producing_attributes_json_utf8` | `freeusd_composed_stage_material_source_utf8` | `freeusd_composed_stage_coord_sys_bindings_json_utf8` | `freeusd_composed_stage_shade_network_json_utf8` |
| Python | `ComposedStage.value_producing_attributes` | `material_source` | `coord_sys_bindings` | `shade_network_json` |
| Go | `ValueProducingAttributesJSON` | `MaterialSource` | `CoordSysBindingsJSON` | `ShadeNetworkJSON` |
| Rust | `value_producing_attributes_json` | `material_source` | `coord_sys_bindings_json` | `shade_network_json` |
| D | `valueProducingAttributesJson` | `materialSource` | `coordSysBindingsJson` | `shadeNetworkJson` |

`freeusd_composedump --shadenet ,ri,mtlx root.usda` prints the JSON (an empty context is the
universal one).

## Rules

Value-producing attributes of an input or output (`inputs:*` / `outputs:*` on a Shader,
NodeGraph or Material):

- Connections (`connectionPaths`) count when they point at an `inputs:` or `outputs:` attribute
  that exists on a Shader, NodeGraph or Material; others are ignored.
- A connected shader output produces the value (listed once per path that reaches it, so the
  same output can appear twice).
- A connected node graph or material attribute (an interface input, or a node graph output) is
  followed through its own connections. When nothing upstream produces a value, an interface
  input that holds a value produces it itself.
- A connected input of a shader is not a source of anything.
- Cycles stop at an attribute already on the current path (the starting one included).
- When nothing upstream produces a value, an input that holds a value produces it itself.
- With "shader outputs only", interface inputs and the input itself are never listed.

Material terminals (`surface`, `displacement`, `volume`) for a render context: the first shader
output that `outputs:<context>:<terminal>` leads to, else the one `outputs:<terminal>` leads to.
A context output that leads nowhere falls back to the universal one.

Coordinate system bindings: each applied `CoordSysAPI:<name>` instance, in `apiSchemas` order,
gives the `coordSys:<name>:binding` relationship. A prim's own come first, then each ancestor's
for names not seen yet. A binding without targets is skipped (it does not hide an ancestor's),
and a relationship without its applied API does not count. Names are reported as OpenUSD 26.11
does, `<name>:binding`.

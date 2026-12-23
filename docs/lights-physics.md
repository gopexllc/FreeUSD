# Light linking, light lists and collision groups

`include/freeusd/compose/lux.hpp` answers three questions on a composed stage with the rules of
OpenUSD 26.11: which prims a light reaches (UsdLux light linking), which lights a scene holds
(UsdLux LightListAPI), and which UsdPhysics collision groups may collide. The rules come from
OpenUSD's public UsdLux and UsdPhysics schema documentation and were checked as a black box by
`scripts/lux_openusd_conformance.py`: random light rigs, links, light list caches and collision
groups are evaluated by both libraries and compared (496 of 500 match; the other 4 differ only by
the merge-group quirk below). No OpenUSD output or source is stored here.

## API

| Language | Light and shadow links | Light list | Collision groups | Whole stage as JSON |
| --- | --- | --- | --- | --- |
| C++ | `LightIlluminates`, `LightShadows` | `ComputeLightList` | `ComputeCollisionGroupTable` | `LuxPhysicsToJson` |
| C | `freeusd_composed_stage_light_link_utf8` | `freeusd_composed_stage_light_list_json_utf8` | `freeusd_composed_stage_collision_enabled_utf8` | `freeusd_composed_stage_lux_physics_json_utf8` |
| Python | `ComposedStage.light_illuminates`, `light_shadows` | `light_list` | `collision_group_table`, `is_collision_enabled` | `lux_physics_json` |
| Go | `LightLink` | `LightListJSON` | `IsCollisionEnabled` | `LuxPhysicsJSON` |
| Rust | `light_link` | `light_list_json` | `is_collision_enabled` | `lux_physics_json` |
| D | `lightLink` | `lightListJson` | `isCollisionEnabled` | `luxPhysicsJson` |

`freeusd_composedump --lux root.usda` prints the JSON.

## Rules

Light linking. A light is any prim with LightAPI applied (concrete lights apply it through their
schema) or a LightFilter. Its `lightLink` and `shadowLink` collections are ordinary collections
(see [collections.md](collections.md)) with one difference: `includeRoot` falls back to `true`,
so a light with nothing authored reaches every prim. The collection reader now uses each
schema's fallback for `includeRoot`; plain `CollectionAPI` instances still fall back to `false`.

Light lists. In the ignore-cache mode the list is every active, defined light and light filter at
or below the prim. In the model-hierarchy-cache mode the walk only enters model children (kind
`group`, `assembly`, `component` and their subkinds). A prim with LightListAPI whose
`lightList:cacheBehavior` is `consumeAndHalt` adds its `lightList` targets as authored and stops;
`consumeAndContinue` adds them and keeps walking; `ignore` or no value walks on. Targets are
not checked, so a stale cache returns paths that no longer exist, as in OpenUSD. Both modes
return the paths sorted.

Collision groups. Every `PhysicsCollisionGroup` prim on the stage is a group, in stage order.
Groups with the same `physics:mergeGroup` name form one set. A set filters another group when
any member filters it: a member's `physics:filteredGroups` targets are mapped to their sets, and
with `physics:invertFilteredGroups` the member filters every group not in its list (so an
inverted empty list filters everything, the group itself included). Two groups may collide when
neither filters the other. Paths that are not groups always collide.

## Known differences from OpenUSD

- OpenUSD 26.11 counts a `filteredGroups` target that is not a collision group as the first
  group on the stage. FreeUSD does the same so that tables match.
- When a group joins a merge set started by an earlier group, OpenUSD 26.11 sometimes reports
  extra disabled pairs that its merge rule does not explain (for example, with groups G0 to G3,
  G0 and G3 merged and only G1 filtering itself, OpenUSD also disables G2 with G3). This looks
  like an indexing problem in OpenUSD, so FreeUSD keeps the documented rule above. The
  conformance script reports such seeds separately when every difference involves a group that
  joined an earlier merge set.

## Not covered yet

UsdRender settings (render products, vars and the resolved render spec), ShadowAPI and
ShapingAPI value queries, and UsdPhysics joints, drives and articulations beyond reading
attributes.

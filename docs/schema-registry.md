# Schema registry

`freeusd::compose::SchemaRegistry` knows every typed and API schema of OpenUSD v26.11: its
library, base schema, kind (abstract, concrete, non-applied, single-apply, multiple-apply),
built-in API schemas, and every property with its type, variability, fallback value and
allowed tokens. The composition engine uses it to answer schema questions about composed prims.

## Where the data comes from

Core Spec 1.0 does not define schemas, so schema parity targets OpenUSD v26.11 (see
[parity-roadmap.md](parity-roadmap.md)). The clean-room policy allows generated token and schema
data sourced from the published `generatedSchema.usda` inputs.

- `scripts/gen_schema_registry.py` downloads the published `generatedSchema.usda` and
  `schema.usda` of each library at tag `v26.11` into a temporary directory and runs
  `tools/schemagen` (target `freeusd_schemagen`).
- `freeusd_schemagen` keeps only the data: documentation strings, comments and `userDoc` fields
  are removed and empty `customData` is dropped. It records each class's base schema
  (`baseSchema`, from `schema.usda`) and API schema type (`apiSchemaType`). Output goes to
  `schemas/openusd-v26.11/<library>.usda` (15 libraries, about 116 KB).
- `cmake/EmbedSchemas.cmake` embeds those files into the library at build time, so nothing is
  read from disk at run time.

Bumping the OpenUSD version is a deliberate change: rerun the script with the new tag into a new
`schemas/openusd-<version>` folder, update `SchemaRegistry::SourceVersion()`, the roadmap table
and any test expectations that change.

## API

C++ (`include/freeusd/compose/schemaRegistry.hpp`, `stage.hpp`, `json.hpp`):

- `SchemaRegistry::Get()`, `Find(name)`, `IsA(schema, base)`, `PrimDefinition(type, applied)`
  (properties from a prim type plus applied API schemas, built-ins included, instance names
  substituted for multiple-apply schemas).
- `ComposedStage::IsA`, `HasAPI`, `AppliedApiSchemas`, `PropertyNames` (authored plus schema
  defined, dictionary-sorted), `ResolveAtTimeOrFallback`.
- `ToJson(stage, {.schema = true})` adds per prim `isA`, `propertyNames` and `schemaValues`;
  `SchemaRegistryToJson()` dumps the registry.

C ABI: `freeusd_composed_stage_to_json_ex_utf8(stage, FREEUSD_COMPOSE_JSON_SCHEMA)`,
`freeusd_composed_stage_is_a`, `freeusd_composed_stage_has_api`,
`freeusd_composed_stage_value_or_fallback_json_utf8`, `freeusd_schema_registry_version`,
`freeusd_schema_registry_json_utf8`. Python, Go, Rust and D mirror these (see
[bindings/README.md](../bindings/README.md)).

## How it is checked

- `tests/schema_registry_test.cpp` (ctest `freeusd_schema_registry_test`) covers inheritance,
  kinds, fallbacks, allowed tokens, multiple-apply instance names and the stage queries on
  `tests/fixtures/compose/schema_root.usda`.
- Every binding compares `schema_root.usda`'s schema snapshot with
  `schema_root.expected.json` byte for byte.
- `scripts/schema_openusd_conformance.py` builds a scene with one prim of every concrete typed
  schema and one with each applied API schema, and compares IsA, property names in order and
  every fallback value with a local OpenUSD build run as a black box. Current result: 109 of 109
  prims match (MaterialXConfigAPI is skipped because the PyPI build does not register it).
  Nothing OpenUSD produces is checked in.

## Not yet covered

- Schema-specific behavior (for example computing extents, xform op evaluation, material
  binding resolution) lives in the existing `usdGeom`, `usdShade` and other modules on the
  legacy stage; moving them onto the composition engine is step 2f of the roadmap.
- Plugin-registered schemas from outside the 15 OpenUSD libraries.

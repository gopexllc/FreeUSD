# USDA import

`freeusd::usdc::ImportUsda` parses USDA text into the same layer document model the crate
reader produces (`CrateDocument`: specs, fields, typed values). That makes the three file
formats lossless with each other:

- USDA to USDC: `ImportUsda` then `WriteCrate` (`freeusd_usdcdump --from-usda in.usda out.usdc`)
- USDC to USDA: `ReadCrate` then `ExportToUsda` (`freeusd_usdcdump --usda in.usdc`)
- Compare any two layers: `DocumentsEquivalent` (`freeusd_usdcdump --compare a b`)

Code: `include/freeusd/usdc/usdaImport.hpp`, `src/usdc/usdaImport.cpp`.
Test: `tests/usda_import_test.cpp` (ctest `freeusd_usda_import_test`) with
`tests/fixtures/parity_usda_grammar.usda`.

## Sources

Written from the USDA grammar (AOUSD Core Specification 1.0, section 16.2) and the spec field
tables (section 7.6), plus field types observed in files. No other implementation's source was
consulted (see [clean-room-policy.md](clean-room-policy.md)).

## Conventions the importer follows

These match what production files contain, checked with the optional OpenUSD comparison:

| USDA | Fields written |
| --- | --- |
| Attribute declaration | `custom` (bool), `typeName` (token, with `[]` for arrays), `variability` (always) |
| Relationship declaration | `variability = uniform`; `custom` only when declared custom |
| `field = None` on a list-op field | Explicit list op with no items |
| `field = [...]` on a list-op field | Explicit list op with items |
| `subLayers` | `subLayers` (string vector) and `subLayerOffsets` (one per sublayer) |
| `doc = "..."` / bare string | `documentation` / `comment` |
| `inherits`, `variantSets`, `relocates` | `inheritPaths`, `variantSetNames`, `layerRelocates` (layer) or `relocates` (prim) |
| `reorder rootPrims` / `nameChildren` / `properties` | `primOrder` / `primOrder` / `propertyOrder` |
| Relative paths (`<.x>`, `<../B>`, `<C>`) | Made absolute against the owning prim |
| `float`, `half` values | Rounded to the declared precision |
| Quaternions `(r, i, j, k)` | Stored imaginary first |

Metadata names the spec does not define are kept as unregistered values (an error with
`UsdaImportOptions::allow_unknown_metadata = false`).

## Interop check (local, optional)

`scripts/usdc_openusd_conformance.py` converts every repo `.usda` fixture with OpenUSD and
compares it with FreeUSD's import, then has OpenUSD read FreeUSD's own `.usdc` conversion.
Current result: 40 of 40 fixtures match; 18 fixtures use FreeUSD-only shorthand that both
OpenUSD and the importer reject.

## Not yet done

- Spline bodies (`.spline = {...}`) are parsed into spline values (see [splines.md](splines.md)).
- `sdf::Layer` and `usd::Stage` still load text through the older subset parser.

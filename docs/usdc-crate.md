# USDC (Crate) Reader And Writer

`freeusd::usdc` (`include/freeusd/usdc/`, `src/usdc/`) is a clean-room implementation of the binary Crate format described in AOUSD Core Specification 1.0, section 16.3. It replaces the synthetic `parity_tables.usdc` layout and the `FUSDZC` / `FUSDZL` fixture wrappers as the parity anchor for `.usdc` support. The older `freeusd::usd::crate` helpers stay in place for existing callers.

## What Is Supported

- Reading crate versions 0.4.0 through 0.15.0, the same range OpenUSD 26.11 opens (it refuses anything older than 0.4.0). Before 0.7.0 array sizes are 32 bit, before 0.5.0 a 32 bit rank of 1 precedes each array size, compressed integer arrays start at 0.5.0, compressed floating point arrays at 0.6.0, and before 0.8.0 a payload is a plain value with no layer offset.
- Writing the lowest version that can hold the document: 0.8.0 by default (what OpenUSD writes), raised to 0.9.0 for `timecode`, 0.10.0 for `pathExpression`, 0.11.0 for relocates, 0.12.0 for splines, 0.13.0 for splines with tangent algorithms and 0.15.0 for `timecode` splines.
- Writing older versions for older readers: `WriteOptions::version` (from 0.4.0 up; `freeusd_usdcdump --write-version 0.4.0`, `freeusd_layer_convert_file_with_crate_version_utf8` and the bindings below) is the starting point, raised to 0.8.0 for payload layer offsets or payload list ops that are more than one explicit payload, and further as listed above. This plays the part of OpenUSD's `USD_WRITE_NEW_USDC_FILES_AS_VERSION` setting.
- All sections: `TOKENS`, `STRINGS`, `FIELDS`, `FIELDSETS`, `PATHS`, `SPECS`.
- LZ4 block compression and the crate integer compression scheme, both written from public descriptions.
- Every value type in the specification's type table, including inlined values, compressed integer arrays, integral and lookup-table floating point arrays, dictionaries, all list op types, references and payloads, time samples, value blocks, unregistered values, relocates and path expressions.
- Splines are kept as their byte blob plus per-time custom data and decoded into knots by `freeusd::usdc::DecodeSpline` (see [splines.md](splines.md)).

## Public API

```cpp
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/writer.hpp"

freeusd::usdc::CrateDocument doc;
std::string err;
if (!freeusd::usdc::ReadCrateFile("scene.usdc", &doc, &err)) { /* err explains why */ }
for (const auto& spec : doc.specs) { /* spec.path, spec.form, spec.fields */ }
freeusd::usdc::WriteCrateFile(doc, "copy.usdc", &err);
```

`freeusd_usdcdump` prints a document (`--json` for machine-readable output, `--rewrite in out` to decode and re-encode, `--usda file` to convert to USDA text, `--from-usda in out` to write a crate from text, `--write-version X` before either write option to pick the crate version).

From other languages, layers convert between `.usda`, `.usdc` and `.usdz` input and `.usda` or `.usdc` output, and the version of a crate file can be read:

| Language | Convert (optionally at a crate version) | Crate version of a file |
| --- | --- | --- |
| C | `freeusd_layer_convert_file_utf8`, `freeusd_layer_convert_file_with_crate_version_utf8` | `freeusd_usdc_file_version_utf8` |
| Python | `freeusd.compose.convert_layer_file(in, out, crate_version="")` | `freeusd.compose.usdc_file_version` |
| Go | `ConvertLayerFile`, `ConvertLayerFileAtCrateVersion` | `UsdcFileVersion` |
| Rust | `convert_layer_file`, `convert_layer_file_at_crate_version` | `usdc_file_version` |
| D | `convertLayerFile(in, out, crateVersion = "")` | `usdcFileVersion` |

## Opening `.usdc` Scenes

`io::usda::LoadFromFile`, and therefore `usd::Stage::OpenFromRootFile` and sublayer loading, detect the `PXR-USDC` header, decode the file with `freeusd::usdc`, render it as USDA with `freeusd::usdc::ExportToUsda` (`include/freeusd/usdc/usdaExport.hpp`), and load that text. `.usdc` and `.usda` layers therefore share one layer-building and composition path, and can be mixed in one layer stack. Older repo fixtures that use the synthetic layout with an embedded `USDA` section still open through the previous bridge.

## Observed Details

The specification text leaves some details open, and in a few places files written by existing tools differ from it. FreeUSD follows the observed behavior below, determined only by inspecting independently authored files (see [clean-room-policy.md](clean-room-policy.md)):

| Topic | Specification text | Observed and implemented |
| --- | --- | --- |
| Compressed buffer prefix (16.3.7.1) | 8-byte chunk count | 1-byte chunk count; 0 means one LZ4 block follows. Multi-chunk buffers (8-byte chunk sizes per the text) have not been observed and are unverified. |
| Bootstrap | 8-byte TOC offset and 8 reserved bytes after the version | Writers pad the bootstrap to 88 bytes with zeros; the reader only needs the TOC offset. |
| `PATHS` section | Path count, then three arrays | Path count, then the number of encoded entries, then the three arrays. |
| Dictionary entries (16.3.10.19) | Key, then an offset to the value | Keys are indices into `STRINGS`. The offset is relative to the offset field, points at the value representation, and the next entry starts right after that representation. |
| Integer codepoints | 2 bits per value | Packed least significant bits first within each byte. |
| Non-inlined `asset` | Index into `STRINGS` | Same; inlined assets index `TOKENS`. |
| `pathExpression` | Same as asset | Not inlined; stored at an offset as a `STRINGS` index. |
| Token 0 | Must exist and stay unreferenced | Writers store `";-)"`; FreeUSD does the same. |
| Empty path | Not described | References without a prim path use a path index that has no entry in the path tree, so the PATHS path count can exceed the encoded entry count. Unvisited indices read as the empty path. |

## Validation

- `tests/usdc_crate_test.cpp` (ctest `freeusd_usdc_crate_test`): LZ4 and integer codec round trips (including the specification's integer example), a document covering every value type written and read back, byte-stable output against `tests/fixtures/parity_crate_all_types.usdc`, and truncation and corruption robustness. Regenerate the fixture with `FREEUSD_REGENERATE_FIXTURES=1` after an intended writer change.
- `tests/usdc_stage_test.cpp` (ctest `freeusd_usdc_stage_test`): opens `parity_crate_scene.usdc` (with the crate sublayer `parity_crate_scene_sub.usdc`) through `usd::Stage` and checks default prim, sublayer stacking and strength, time-sample interpolation, relationships and `usdGeom::Mesh` points.
- `tests/usdc_crate_test.cpp` also writes the all-types document (without the values that need newer versions) at 0.4.0 to 0.8.0 and reads it back.
- `scripts/usdc_random_openusd_conformance.py` (optional, not run in CI): random layers covering every value type, short and long arrays (so every compression path is used), time samples, dictionaries, list ops, references and payloads, variants and metadata, at a crate version picked from 0.4.0 to 0.13.0. OpenUSD writes the file and FreeUSD must read it exactly; FreeUSD rewrites OpenUSD's file and writes the text at that version, and OpenUSD must read both back exactly. Last run: 560 of 560 seeds match OpenUSD 26.11. For 34 of them OpenUSD could not read back the file it had written itself (asked for an old version, it raises the version part way through writing, and arrays written before the raise keep the older layout), so only FreeUSD's own write was compared there. FreeUSD picks the version before writing anything, so its files do not have this problem.
- `scripts/usdc_openusd_conformance.py` (optional, not run in CI): uses the `usd-core` package as an external program to author files that FreeUSD must decode field for field, to read FreeUSD-written files back, and to parse FreeUSD's USDA conversion. Last run: OpenUSD 26.11, all cases pass all three checks.
- The reader was fuzzed with mutated files under AddressSanitizer and UndefinedBehaviorSanitizer without findings. Untrusted counts are bounded by `ReadLimits` and by the bytes actually present.

## Not Yet Done

- A direct crate-to-layer path for `sdf::Layer` / `usd::Stage` without the USDA text step (the composition engine already reads crate documents directly).
- Big-endian hosts (the reader assumes a little-endian host, like all common targets today).
- Compressed buffers larger than one LZ4 block (over about 2 GB of one table or array); none have been observed.

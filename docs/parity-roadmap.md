# OpenUSD Parity Roadmap

This is the long-running plan for taking FreeUSD from today's validated subset to full OpenUSD feature parity, implemented clean-room under FreeUSD's own license. It complements, and does not replace, [openusd-parity-matrix.md](openusd-parity-matrix.md): the matrix records what is proven today, and this file records the target and the order of work.

## Parity Target

| Layer | Normative reference | Why |
| --- | --- | --- |
| Formats, data model, composition, value resolution | **AOUSD Core Specification 1.0** (December 2025) | Published specification covering grammar and data types, the document data model, the composition algorithm, stage population and value resolution, the USDA / USDC / USDZ file formats, and a compliance framework. It is an allowed input under [clean-room-policy.md](clean-room-policy.md). |
| Items the Core Specification describes only loosely or not at all (variable expressions, spline details such as tangent algorithms) | **AOUSD Core Specification 1.1**, when published; until then OpenUSD v26.11 behavior, observed as a black box | Each such item documents where it follows OpenUSD. |
| Schema domains (`usdGeom`, `usdShade`, `usdLux`, `usdSkel`, `usdPhysics`, `usdVol`, `usdRender`, `usdMedia`, `usdProc`, `usdUI`, `usdSemantics`, and others) | Published schema definitions and documentation for **OpenUSD v26.11** | Core Spec 1.0 does not define schemas. Schema surfaces follow the published `generatedSchema.usda` inputs already allowed by policy. |

Bump the OpenUSD schema reference deliberately (one PR that updates this table, regenerates tokens, and records any new gaps), not implicitly.

Clean-room rules are unchanged: implement from the published specs and repo-owned fixtures only. Never consult or transliterate Pixar / AOUSD source code, including the Core Spec's sample implementations; the normative prose and any published compliance test *descriptions* are the inputs.

## Definition Of Parity

A feature is at parity when all of these hold:

1. The behavior is described by a row below with a spec section reference.
2. A named fixture under `tests/fixtures/` exercises it, per [fixture-policy.md](fixture-policy.md).
3. C++ tests pass, and the C ABI plus every binding that claims the feature has a test on the same fixture.
4. The row in [openusd-parity-matrix.md](openusd-parity-matrix.md) says `implemented`.

## Work Order

Lower layers block higher ones. Work proceeds in four tracks; tracks 2 and 3 may run in parallel once track 1 is in place.

1. **Measure.** This roadmap, the per-module checklist below, and one GitHub tracking issue per checklist area.
2. **Core.** Real USDC read and write per the spec's crate chapter (replacing the synthetic `parity_tables.usdc` layout and the `FUSDZC` / `FUSDZL` fixture wrappers as the parity anchor), full composition (prim indexing with correct arc strength ordering, list-op semantics, value resolution), and USDZ packages.
3. **Breadth.** Schema classes generated from published schema definitions; every new surface exposed through the C ABI and mirrored in Python, Go, Rust and D, with a cross-language contract test that fails when a binding falls behind.
4. **Loop.** A recurring job that picks the next open checklist item, lands a fixture-backed PR, updates the matrix, and posts a short parity report.

## Per-Module Checklist

Status vocabulary matches the matrix: `implemented`, `partial`, `token-only`, `planned`, `missing`, `intentionally deferred`.

### Track 2: Core

| Area | Item | Status |
| --- | --- | --- |
| Data types | Full scalar / vector / matrix / quaternion / half / array value set per the spec's data type tables | partial |
| Data types | Dictionaries, list ops of every element type, `timecode`, `opaque`, `pathExpression` | missing |
| USDA | Full grammar import into the layer document model (all metadata, list ops, references with parameters, variants, relocates, reorder statements, relative paths) and export back, lossless with USDC | implemented (see [usda-import.md](usda-import.md)), including splines ([splines.md](splines.md)) |
| USDA | `sdf::Layer` / `usd::Stage` load through the new importer instead of the legacy subset parser | done (older reader kept as fallback for FreeUSD-only syntax) |
| USDA | Legacy subset parser gaps (reference parameters, variant-path targets, `quath` tuples, prims nested in variants) | done (resolved by the importer) |
| USDA | Reject what OpenUSD rejects: several statements on one line, duplicate prims in one scope, empty lists on list-op statements | missing (the importer accepts these) |
| USDC | Bootstrap and TOC as specified (version handling, section table) | implemented; reads crate 0.4.0 to 0.15.0 like OpenUSD and writes 0.4.0 to 0.15.0 on request ([usdc-crate.md](usdc-crate.md)) |
| USDC | Spec-conformant `TOKENS` / `STRINGS` / `FIELDS` / `FIELDSETS` / `PATHS` / `SPECS` encodings, including integer and LZ4 compression | implemented |
| USDC | Value representation: inlined values, arrays, compressed arrays, dictionaries, list ops, time samples | implemented, including spline blobs (see [splines.md](splines.md)) |
| USDC | Crate writer with byte-stable output | implemented |
| USDC | Open `.usdc` through `sdf::Layer` / `usd::Stage` | implemented |
| USDC | USDA to USDC and back, lossless (`freeusd_usdcdump --from-usda` / `--usda`), checked against OpenUSD on 40 fixtures and 560 random layers at every crate version from 0.4.0 to 0.13.0 | implemented |
| USDC | Save `sdf::Layer` edits as `.usdc` | implemented for standard USDA layers (see [usdz-package.md](usdz-package.md)) |
| USDZ | Package read (zip layout, alignment, first-layer rule) and write; open `.usdz` through `usd::Stage` | implemented (see [usdz-package.md](usdz-package.md)) |
| USDZ | Package-relative asset paths (`pkg.usdz[inner/file]`), nested packages, through the resolver and composition | implemented (see [usdz-package.md](usdz-package.md)) |
| Asset resolution | Resolver contexts, anchored paths, package-relative paths | partial |
| Composition | Prim index with correct strength ordering across local, inherits, variants, relocates, references, payloads, specializes | partial: new engine `freeusd::compose` matches OpenUSD on 242 of 249 random scenes (see [composition-engine.md](composition-engine.md)); `usd::Stage` specifier and value reads on file-opened stages now come from the engine |
| Composition | List-op composition for every list-valued field | implemented in `freeusd::compose` |
| Composition | Relocates per spec, including ancestral arcs | partial |
| Composition | Instancing (instanceable prims, prototypes) | implemented in `freeusd::compose`: 56 of 60 random instancing scenes match OpenUSD; instance proxies resolve through prototypes |
| Composition | Value clips | implemented in `freeusd::compose` (see [value-clips.md](value-clips.md)): 200 of 200 random scenes match OpenUSD; manifests and interpolateMissingClipValues not yet |
| Value resolution | Defaults, time samples, layer offsets, interpolation rules, clips, fallbacks | implemented in `freeusd::compose`, including splines |
| Stage | Load / unload payloads, population masks, edit targets that write | partial: load rules and population masks implemented (see [load-rules.md](load-rules.md)), 300 of 300 random scenes match OpenUSD; edit targets that write implemented (see [authoring.md](authoring.md)), 979 of 979 random edit scripts save layers identical to OpenUSD's |
| Stage | Collections and path expressions | implemented in `freeusd::compose` (see [collections.md](collections.md)): 191 of 200 random scenes match OpenUSD, all prim membership matches |
| Spec 1.1 | Variable expressions in asset paths, sublayers, references, payloads, variant selections | implemented (see [variable-expressions.md](variable-expressions.md)) |
| Spec 1.1 | Animation splines | implemented (see [splines.md](splines.md)): values, text and crate match OpenUSD on 300 of 300 random layers; inner loops follow the spec |
| Compliance | Run the spec's compliance framework against FreeUSD and publish the score | missing |

### Track 3: Schemas

All 15 libraries now have a complete data registry (every typed and API schema with inheritance, kinds, built-in API schemas and property fallbacks), matching OpenUSD v26.11 on 109 of 109 checked prims; see [schema-registry.md](schema-registry.md). The table below tracks schema-specific behavior on top of that data.

| Package | Status today | Target |
| --- | --- | --- |
| `usdGeom` | partial: on the composed stage, transforms (every xform op) and bounds (extents of every intrinsic shape and point based prim, purpose, visibility) match OpenUSD on 500 of 500 random scenes ([geom-bounds.md](geom-bounds.md)); legacy helpers for Mesh | Every concrete and API schema: Points, BasisCurves, NurbsCurves, NurbsPatch, primitives, PointInstancer, Camera, Subset, PrimvarsAPI, ModelAPI, MotionAPI, VisibilityAPI |
| `usdShade` | partial (Material, Shader, PreviewSurface); material binding resolution (direct and collection bindings, purposes, bindMaterialAs) on the composed stage matches OpenUSD on 500 of 500 random scenes ([material-binding.md](material-binding.md)); shading networks (value-producing attributes through node graphs, material terminal sources per render context, CoordSysAPI bindings) match on 500 of 500 ([shading-networks.md](shading-networks.md)) | Connection authoring rules (CanConnect), Sdr shader node registry |
| `usdLux` | partial (six light families); light and shadow linking and light lists (both modes) on the composed stage match OpenUSD on 500 of 500 random scenes ([lights-physics.md](lights-physics.md)) | All lights, LightAPI, ShadowAPI, ShapingAPI, LightFilter, LightListAPI, MeshLightAPI, VolumeLightAPI, PortalLight |
| `usdSkel` | partial: on the composed stage, skeleton poses, blend shapes with inbetweens, linear blend and dual quaternion skinning, inherited joint influences, skinned normals, extents and rigid transforms match OpenUSD on 500 of 500 random rigs ([skel-evaluation.md](skel-evaluation.md)) | Dual quaternion normals on scaled joints are close but not exact; `normalOffsets` on blend shapes |
| `usdPhysics` | partial; collision group tables (filtered groups, invert, merge groups) match OpenUSD on 496 of 500 random scenes, the rest an OpenUSD merge-group quirk ([lights-physics.md](lights-physics.md)) | All joints, ArticulationRootAPI, DriveAPI, LimitAPI, MaterialAPI, MeshCollisionAPI, FilteredPairsAPI, CollisionGroup |
| `usdVol` | partial | Field3DAsset, FieldBase, VolumeFieldAsset family |
| `usdSemantics` | partial | Full labels API |
| `usdRender` | partial; render specs (settings, products, vars, extra settings, aperture conform policies) on the composed stage match OpenUSD-built specs on 500 of 500 random scenes ([render-settings.md](render-settings.md)) | RenderPass helpers |
| `usdMedia` | token-only | SpatialAudio, AssetPreviewsAPI |
| `usdProc` | token-only | GenerativeProcedural |
| `usdUI` | token-only | NodeGraphNodeAPI, Backdrop, SceneGraphPrimAPI, accessibility API |
| `usdHydra`, `usdRi`, `usdMtlx` | token-only | Schema reads only; renderer integration stays deferred |
| Imaging (Hydra), Ndr / Sdr | intentionally deferred | Revisit after core parity |

### Track 3: Bindings

| Surface | Status | Target |
| --- | --- | --- |
| C ABI | broadest stable FFI | Every public C++ query and authoring entry point, with ownership rules documented in `freeusd.h` |
| Python | broadest wrapper | Mirrors C++ API |
| Go, Rust | follow validated C slices | Mirror the full C ABI |
| D (`bindings/d`, `native/d`) | smoke slice / separate track | Mirror the full C ABI |
| Contract test | partial: the composition engine's JSON snapshot of `tests/fixtures/compose/*_root.usda` must equal `*_root.expected.json` byte for byte in C, Python, Go, Rust and D | One fixture-driven test matrix run by every binding; CI fails when a binding lacks a C ABI entry point |

## Tracking

Each checklist area has a GitHub issue labelled `parity`. Close an item when its matrix row reaches `implemented`; keep the issue open while any item in the area is open.

### Parity report

`scripts/parity_report.py` writes one Markdown page with every measurement: the test suite,
core roadmap status counts, the legacy-stage-vs-engine differential, and (with
`--oracle <python with usd-core>`) the OpenUSD black-box checks for USDC, the USDA corpus,
composition fixtures, random composition scenes and the schema registry. The random-scene
window moves each ISO week, so successive reports cover new scenes on top of a fixed baseline.
The recurring loop (work order step 4) runs this report weekly and posts it.

```bash
python3 -m venv /tmp/oracle && /tmp/oracle/bin/pip install usd-core
python3 scripts/parity_report.py --oracle /tmp/oracle/bin/python --seeds 100 --out report.md
```

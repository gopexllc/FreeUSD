# FreeUSD language bindings

Beyond **C++** and the stable **C ABI** ([`include/freeusd/c/freeusd.h`](../include/freeusd/c/freeusd.h)), this directory holds thin wrappers for other languages. They all rely on the same static archives produced by the main CMake build (`build/src/libfreeusd_*.a`).

## Prerequisites

From the repository root:

```bash
cmake -S . -B build -DFREEUSD_BUILD_C_ABI=ON -DFREEUSD_BUILD_TESTS=ON
cmake --build build -j
```

## Python (reference)

The supported first-class binding is the **pybind11** module built by CMake (`_native`). See the root [README](../README.md#python-package-recommended-for-development).

## Go (`bindings/go`)

Requires **Go 1.21+** and **CGO** with a C++ toolchain.

Default `cgo` flags assume the repo layout `../../include` and `../../build/src` relative to this package (i.e. build directory is `freeusd/build`). Override if needed:

```bash
export CGO_CFLAGS="-I/path/to/freeusd/include"
export CGO_LDFLAGS="-L/path/to/freeusd/build/src -lfreeusd_c -lfreeusd_base -lfreeusd_usdUtils -lfreeusd_usdGeom -lfreeusd_usd -lfreeusd_ar -lfreeusd_io -lfreeusd_pcp -lfreeusd_sdf -lfreeusd_vt -lfreeusd_tf -lfreeusd_gf -lfreeusd_plug -lstdc++ -lm"
cd bindings/go && go test -v ./...
```

The embedded `#cgo` lines in `freeusd.go` cover **linux** (`-lstdc++`) and **darwin** (`-lc++`). Other platforms may need a local `CGO_LDFLAGS` override. **`UsdcCrateIdentifier`** mirrors **`freeusd_usdc_crate_identifier_utf8`** (the **`PXR-USDC`** prefix). **`DetectUsdFileKindFromPath`** wraps **`freeusd_detect_usd_file_kind_from_path_utf8`** (USDA vs crate magic sniff by path). **`ReadUsdcBootstrapFromPath`** wraps **`freeusd_read_usdc_bootstrap_from_path_utf8`** (88-byte bootstrap: version + LE TOC offset). **`ReadUsdcTocFromPath`** wraps **`freeusd_read_usdc_toc_from_path_utf8`** (TOC section names + byte ranges; **`freeusd_usdc_toc_sections_free`** is called internally after copying). **`ReadUsdcSectionBytesFromPath`** wraps **`freeusd_read_usdc_section_bytes_from_path_utf8`** (raw payload bytes for one named TOC section; **`freeusd_bytes_free`** is called internally after copying). The validated scene-open path is still **USDA-first**; the C ABI also exposes a narrow embedded-`USDA` crate fallback through **`freeusd_stage_open_from_root_file_utf8`**, but not general `.usdc` scene decode. **`ReadFieldFloat`**, **`ReadFieldBool`**, **`ReadFieldInt64`**, **`ReadFieldString`**, **`ReadFieldVec3d`**, **`ReadFieldVec3f`**, **`ReadFieldMatrix4d`**, **`ReadFieldQuatd`**, **`ReadFieldQuatf`**, **`ReadFieldToken`**, and **`ReadFieldTokenArray`** wrap the matching **`freeusd_stage_read_field_*`** entry points. **`ResolvePrimKind`** / **`ResolvePrimActive`** mirror composed prim kind and active C ABI queries, and **`ReadMaterialSurfaceShaderPath`** plus **`ReadPreviewSurface*`** helpers mirror the validated `usdShade` PreviewSurface color, scalar, and PBR texture-path slice. On success they return the requested value with **`rc == 0`**. On failure they return a non-zero **`rc`** plus a Go zero value / `nil`; missing prims, missing attributes, and wrong-type reads all currently map to the same C ABI failure class.

## Rust (`bindings/rust`)

The `freeusd-sys` crate links the same static libraries as the C smoke test. It exposes **`usdc_crate_identifier`**, **`detect_usd_file_kind_from_path`**, **`read_usdc_bootstrap_from_path`**, **`read_usdc_toc_from_path`**, **`read_usdc_section_bytes_from_path`**, **`Stage::open_from_root_file`**, **`Stage::prim_path_in_use`**, **`resolve_prim_specifier_kind`**, composed **prim kind / active**, composed **layer hints** (time codes, `upAxis`, `primOrder`), **composed `relocates`**, **composed `prefixSubstitutions`**, **composed stage `customLayerData`** (string/token), and **composed prim `variantSelection` / `variantSets`** queries, plus layer attach / **`read_field_double`** / **`read_field_float`** / **`read_field_bool`** / **`read_field_int64`** / **`read_field_string`** / **`read_field_vec3d`** / **`read_field_vec3f`** / **`read_field_matrix4d`** / **`read_field_quatd`** / **`read_field_quatf`** / **`read_field_token`** / **`read_field_token_array`** / **`usdShade` preview-surface** smoke tests. `Stage::open_from_root_file` follows the same USDA-first policy as the C ABI, including the narrow embedded-`USDA` crate fallback but not arbitrary binary scene decode. Typed reads return **`Result<T, i32>`**: success is **`Ok(...)`**, while missing prims, missing attributes, and wrong-type reads are surfaced uniformly as **`Err(rc)`** from the C ABI. From the repo root:

```bash
cargo test --manifest-path bindings/rust/Cargo.toml
```

If the repository is not checked out at the expected path, set:

```bash
export FREEUSD_REPO_ROOT=/absolute/path/to/freeusd
cargo test --manifest-path bindings/rust/Cargo.toml
```

## D (`bindings/d`)

Requires **DUB** and a D compiler such as **LDC**. The package wraps the stable C ABI and currently exposes a narrow smoke-tested slice: version/crate identifier, `Stage.open`, `Stage.primIsValid`, composed prim kind/active metadata, `readFieldDouble`, `readFieldString`, `usdGeom` transform / visibility / purpose / bounds helpers, `usdShade` preview-surface diffuse/texture helpers, `usdLux` light-family sampling, `usdVol` OpenVDBAsset reads, and selected `usdPhysics` reads (`PhysicsScene`, `RigidBodyAPI`, `CollisionAPI`, `MassAPI`, and `FixedJoint`).

```bash
cd bindings/d && dub test --compiler=ldc2
```

## Native D (`native/d`)

`native/d` is the clean-room D implementation track. It does not link to the FreeUSD C ABI. The first slice is a native USDA reader and in-memory stage for root layer metadata, def hierarchy, prim specifier / `kind` / `active` metadata, basic authored values (`double`, `float`, `bool`, `int`, `string`, `asset`, `token`, `token[]`, `double3`, `matrix4d`, `quatd`, `quatf`, and `vector3f` / `color3f`-style triples), field and relationship name inspection, prim `customData`, exact `timeSamples`, relationship targets, simple transform / visibility / purpose / bounds helpers, simple `usdVol` and `usdPhysics` schema helpers, simple relocates and prefix substitutions, simple strongest-to-weakest sublayer reads with authored offsets, selected variants, and simple composed reads through `inherits`, `specializes`, default-prim `references`, and default-prim `payloads`.

```bash
cd native/d && dub test --compiler=ldc2
```

## Cross-language coverage (composition + reads)

Shared fixture: **`tests/fixtures/usd_cross_language.usda`**. Tests: **`tests/c_usd_cross_language.c`**, **`tests/python/test_usd_cross_language.py`**, **`bindings/go/freeusd_test.go`** (`TestCrossLanguageFieldReadContract`), **`bindings/rust`** (`cross_language_field_read_contract`).

Skel fixture: **`tests/fixtures/parity_skel_skinning.usda`**. Tests: **`tests/c_usd_skel.c`**, **`tests/usd_skel_smoke_test.cpp`**, **`bindings/go/freeusd_test.go`** (`TestSkelCrossLanguageContract`), **`bindings/rust`** (`skel_cross_language_contract`).

Spatial grounding fixture: **`tests/fixtures/parity_spatial_grounding.usda`**. Tests: **`tests/c_usdutils_spatial_grounding.c`**, **`tests/usdutils_spatial_grounding_test.cpp`**, **`tests/python/test_engine_integration.py`**, **`bindings/go/freeusd_test.go`**, and **`bindings/rust`**.

Semantic labels fixture: **`tests/fixtures/parity_semantics_labels.usda`**. Tests: **`tests/c_usd_semantics_labels.c`**, **`tests/usd_semantics_labels_test.cpp`**, **`tests/python/test_engine_integration.py`**, **`bindings/go/freeusd_test.go`**, and **`bindings/rust`**.

| Capability | C ABI | C++ / Python | Go | Rust | D |
|------------|:-----:|:------------:|:--:|:----:|:--:|
| Typed field reads (double/float/bool/int/string/vec/matrix/quat/token) | yes | yes | yes | yes | double/string |
| Composed field sample times | yes | yes | yes | yes | no |
| Field opinion / connection queries | yes | yes | yes | yes | no |
| Prim arc lists (references, payloads, inherits, specializes) | yes | yes | yes | yes | no |
| Composed prim customData (string/token + int64) | yes | yes (typed `Value`) | yes | yes | no |
| Composed prim customData key list / layer presence | yes | yes | yes | yes | no |
| Composed prim kind / active | yes | yes | yes | yes | yes |
| `usdGeom` imageable/boundable (C ABI) | yes | yes | yes | yes | yes |
| `usdShade` preview-surface diffuse / texture path (C ABI) | yes | yes | yes | yes | yes |
| `usdLux` light-family samples (C ABI) | yes | yes | yes | yes | yes |
| `usdVol` OpenVDBAsset file / field (C ABI) | yes | yes | yes | yes | yes |
| `usdPhysics` PhysicsScene gravity (C ABI) | yes | yes | yes | yes | yes |
| `usdPhysics` RigidBodyAPI mass / kinematic (C ABI) | yes | yes | yes | yes | yes |
| `usdPhysics` CollisionAPI enabled (C ABI) | yes | yes | yes | yes | yes |
| `usdPhysics` MassAPI density / center of mass (C ABI) | yes | yes | yes | yes | yes |
| `usdPhysics` FixedJoint bodies / enabled (C ABI) | yes | yes | yes | yes | yes |
| `usdSkel` joint names / skinning palette / CPU deform | yes | yes | yes | yes | no |
| `usdUtils` engine runtime assess (skel flags) | yes | yes | yes | yes | no |
| `usdUtils` spatial grounding context records | yes | yes | yes | yes | no |
| `usdSemantics` semantic label reads | yes | yes | yes | yes | no |
| `usdUtils` flatten | C++ only | yes | n/a | n/a | n/a |

## Composition engine contract

The spec-driven composition engine (`freeusd::compose`) is exposed as `freeusd_composed_stage_*`
in the C ABI, `freeusd.compose.ComposedStage` in Python, `OpenComposedStage` in Go,
`ComposedStage` in Rust and D. Every binding opens `tests/fixtures/compose/<name>_root.usda` and
checks that the JSON snapshot equals `<name>_root.expected.json` byte for byte (C:
`tests/c_compose_contract.c`, Python: `tests/python/test_compose_contract.py`, Go:
`bindings/go/compose_test.go`, Rust: `freeusd-sys` tests, D: `dub test`). After an intended
engine change, regenerate the expected files with `build/src/freeusd_composedump` and check them
against OpenUSD with `scripts/compose_openusd_conformance.py --fixtures tests/fixtures/compose`.

The schema registry is part of the same contract: `tests/fixtures/compose/schema_root.usda`
with the schema flag (`FREEUSD_COMPOSE_JSON_SCHEMA`; Python `to_json(schema=True)`, Go
`SchemaJSON`, Rust `to_schema_json`, D `toSchemaJson`) must equal `schema_root.expected.json`,
and every binding exposes `is_a`, `has_api`, value-or-fallback and the registry JSON. See
[docs/schema-registry.md](../docs/schema-registry.md).

The Go, Rust and D link lines need `-llz4`. If only `liblz4.so.1` is installed, point the linker
at a directory with a `liblz4.so` symlink (for example `CGO_LDFLAGS=-L<dir>`,
`RUSTFLAGS="-L <dir>"`, `LIBRARY_PATH=<dir>`).

## Adding more bindings

New wrappers should target the **C ABI** only (no C++ ABI stability guarantees). Keep surface area small and mirror existing tests (version string + one USDA round-trip or attribute read) before exposing larger APIs. The Go package also includes **`OpenStageFromRootFile`** / **`PrimPathInUse`**, relocate, **prefixSubstitution**, **`customLayerData`**, **raw USDC section bytes**, **prim variant** helpers, composition helpers (**`ListFieldSampleTimes`**, **`HasFieldOpinion`**, prim arc list/has, composed prim **`customData`** / **kind** / **active**), **`usdShade`** preview-surface helpers, **`usdLux`** light-family sampling, **`usdVol`** OpenVDBAsset reads, **`usdPhysics`** PhysicsScene / RigidBodyAPI / CollisionAPI / MassAPI / FixedJoint reads, and the validated **`usdGeom`** engine subset on **`Stage`**: **`ComputeLocalTransformMatrix4d`**, **`ComputeLocalToWorldTransformMatrix4d`**, **`ComputeImageableVisibility`**, **`ComputeImageablePurpose`**, **`ComputeBoundableLocalBounds`**, **`ComputeBoundableWorldBounds`** (mirroring the C ABI). Rust exposes the same surface on **`Stage`**. D starts with a deliberately smaller C ABI-backed surface for stage open, prim validity, composed prim kind/active metadata, scalar/string reads, the validated `usdGeom` C ABI subset, `usdShade` preview-surface helpers, `usdLux` light-family sampling, `usdVol` OpenVDBAsset reads, and selected `usdPhysics` sample reads. Cross-language checks use **`tests/fixtures/parity_imageable.usda`** (aligned with **`freeusd_c_engine_integration`**) and **`usd_cross_language.usda`** for composition parity.

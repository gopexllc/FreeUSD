# USDZ packages

FreeUSD reads and writes USDZ packages per the AOUSD Core Specification 1.0
package chapter. Code: `include/freeusd/usdz/package.hpp`, `src/usdz/package.cpp`.
Test: `tests/usdz_package_test.cpp` (ctest `freeusd_usdz_package_test`).

## What is supported

- Read: ZIP local headers plus central directory, stored (uncompressed) entries,
  CRC-32 check, 64-byte data alignment check, first-layer rule (the first
  `.usda` / `.usdc` / `.usd` entry is the root layer).
- Write: stored entries, data aligned to 64 bytes with a padding extra field
  (id 0x4655), fixed DOS timestamp, no archive comment, byte-stable output.
- `sdf::Layer` / `usd::Stage` open a `.usdz` by reading its root layer (text or crate).

## What is rejected

Compressed, encrypted, ZIP64 and multi-disk archives fail with an error, as the
spec requires stored entries. A misaligned entry or an archive comment loads
with a warning.

## Interop checks (local, optional)

- OpenUSD 26.11 opens `tests/fixtures/parity_package.usdz` and resolves the
  packaged texture path.
- FreeUSD reads a package written by OpenUSD (`UsdUtils` packaging) with no warnings.

## Package-relative asset paths

Code: `include/freeusd/ar/packageUtils.hpp`, `src/ar/packageUtils.cpp`.
Test: `tests/ar_package_test.cpp` (ctest `freeusd_ar_package_test`).

- `pkg.usdz[inner/file]` names a file inside a package. Packages nest:
  `a.usdz[b.usdz[c.usda]]` is `c.usda` inside `b.usdz`, which is inside `a.usdz`.
  `[` and `]` inside a packaged name are escaped with a backslash.
- `IsPackageRelativePath`, `SplitPackageRelativePathOuter` / `Inner` and
  `JoinPackageRelativePath` build and take apart these paths.
- `AnchorAssetPath(asset, anchor)` anchors a layer-relative asset path. When the
  anchor is inside a package, the result stays inside that (innermost) package,
  so `../t.png` from `a.usdz[b.usdz[sub/c.usda]]` is `a.usdz[b.usdz[t.png]]`.
- `ReadAsset` / `AssetExists` read a file or a packaged file at any depth, and
  `ar::DefaultResolver::Resolve` returns a package-relative path only when the
  packaged file exists.
- The composition engine opens a package's root layer as `pkg.usdz[root.usda]`
  so references, payloads and sublayers inside it resolve inside the package,
  and nested packages compose the same way as in OpenUSD.
- `io::usda::LoadFromFile` (and the C, Python, Go, Rust bindings) accept a
  package-relative layer path.
- C ABI: `freeusd_ar_is_package_relative_path_utf8`,
  `freeusd_ar_join_package_relative_path_utf8`,
  `freeusd_ar_split_package_relative_path_utf8`,
  `freeusd_ar_anchor_asset_path_utf8`, `freeusd_ar_asset_exists_utf8`, mirrored
  in Python (`freeusd.ar`), Go, Rust and D.

Behavior differences from OpenUSD, kept on purpose:

- For a path that is not package-relative, the innermost split returns the path
  unchanged. OpenUSD can return fragments of malformed input here.

## Saving layers as .usdc

`io::usda::SaveToFile` picks the format by extension: `.usdc` and `.usd` write a
binary crate (through the spec-driven USDA importer and the crate writer),
`.usda` writes text, and `.usdz` is refused (a package is assembled from files
with `usdz::WritePackage`). `SaveToCrate` returns the bytes. C ABI:
`freeusd_layer_save_file_utf8` and `freeusd_layer_load_file_utf8`; Python
`freeusd.io.save_to_file` / `save_to_crate`, Go `Layer.SaveFile`, Rust
`Layer::save_file`.

Crate arrays shorter than 16 elements are never written compressed, and are read
as uncompressed whatever their flag says; OpenUSD reads them that way.

## Interop check

`scripts/usdz_openusd_conformance.py` compares against OpenUSD (as a local black
box): random package-relative paths through split and join, random chains of
nested packages with references, sublayers and `..` paths, and every standard
`tests/fixtures/*.usda` layer saved as `.usdc`. Current result: 1000/1000 paths,
100/100 nested package scenes, 39/39 saved layers.

## Not yet done

Layers that use FreeUSD-only legacy USDA syntax (18 older fixtures that OpenUSD
rejects) cannot be saved as `.usdc`; that needs the legacy layer model replaced
by the spec-driven importer (roadmap row "USDA").

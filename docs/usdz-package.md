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

## Not yet done

Package-relative asset paths (`pkg.usdz[inner/file]`) through the resolver,
and nested packages. Tracked in [parity-roadmap.md](parity-roadmap.md).

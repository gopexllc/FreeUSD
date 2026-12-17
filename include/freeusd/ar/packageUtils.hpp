#pragma once
/* SPDX-License-Identifier: MIT */

// Package-relative asset paths: "pkg.usdz[inner/file.usda]", nested as
// "a.usdz[b.usdz[c.usda]]". Brackets inside a packaged path are escaped with a backslash.
// Clean-room; behavior checked against OpenUSD only as a black box (docs/usdz-package.md).

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "freeusd/export.hpp"

namespace freeusd::ar {

/// True for "outer[inner]" paths (the last character is an unescaped ']').
FREEUSD_API bool IsPackageRelativePath(std::string_view path);

/// Join path components into a package-relative path. Empty components are skipped. A
/// component that is itself package-relative is nested in place; brackets in later
/// components are escaped.
FREEUSD_API std::string JoinPackageRelativePath(const std::vector<std::string>& paths);
FREEUSD_API std::string JoinPackageRelativePath(std::string_view package_path, std::string_view packaged_path);

/// "a.usdz[b.usdz[c.usda]]" -> ("a.usdz", "b.usdz[c.usda]"). Not package-relative -> (path, "").
FREEUSD_API std::pair<std::string, std::string> SplitPackageRelativePathOuter(std::string_view path);

/// "a.usdz[b.usdz[c.usda]]" -> ("a.usdz[b.usdz]", "c.usda"). Not package-relative -> (path, "").
FREEUSD_API std::pair<std::string, std::string> SplitPackageRelativePathInner(std::string_view path);

/// Anchor \p asset_path to the layer or asset named \p anchor, the way layer-relative asset
/// paths are anchored. Absolute paths and URIs are returned normalized; relative paths are
/// resolved against the anchor's directory, inside the innermost package when the anchor is
/// package-relative. A package-relative \p asset_path is anchored through its outer path.
FREEUSD_API std::string AnchorAssetPath(std::string_view asset_path, std::string_view anchor);

/// Read the bytes of a file or of a (possibly nested) packaged file. Returns false with a
/// message in \p err when the file, a package, or an entry is missing or unreadable.
FREEUSD_API bool ReadAsset(const std::string& path, std::vector<std::uint8_t>* out, std::string* err = nullptr);

/// True when ReadAsset would succeed for \p path (the file or entry exists).
FREEUSD_API bool AssetExists(const std::string& path);

}  // namespace freeusd::ar

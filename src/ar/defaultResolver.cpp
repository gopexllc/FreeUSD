#include "freeusd/ar/defaultResolver.hpp"

#include "freeusd/ar/packageUtils.hpp"
#include "freeusd/ar/pathSecurity.hpp"

namespace freeusd::ar {

DefaultResolver::DefaultResolver(std::string anchor_directory)
    : anchor_(CanonicalizeFilesystemPath(std::move(anchor_directory))) {}

std::string DefaultResolver::Resolve(std::string_view asset_path) {
  if (asset_path.empty()) {
    return {};
  }
  if (IsPackageRelativePath(asset_path)) {
    // Resolve the outer package file, then require the packaged file to exist.
    const auto [outer, inner] = SplitPackageRelativePathOuter(asset_path);
    const std::string package = Resolve(outer);
    if (package.empty()) return {};
    std::string joined = JoinPackageRelativePath(package, inner);
    return AssetExists(joined) ? joined : std::string();
  }
  if (!anchor_.empty()) {
    return ResolvePathUnderAnchor(anchor_, std::string{asset_path});
  }
  return CanonicalizeFilesystemPath(std::string{asset_path});
}

}  // namespace freeusd::ar

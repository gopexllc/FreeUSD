#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>
#include <cstdint>
#include <string_view>

#include "freeusd/export.hpp"

namespace freeusd::sdf {
class Layer;
}  // namespace freeusd::sdf

namespace freeusd::io::usda {

struct FREEUSD_API ParseResult {
  bool ok{false};
  std::size_t line{0};
  std::string message;
};

/// Replace all opinions in `layer` with contents parsed from `text` (minimal USDA subset).
FREEUSD_API ParseResult LoadFromString(std::string_view text, const std::shared_ptr<freeusd::sdf::Layer>& layer);

/// Serialize `layer` to a USDA document (minimal subset; stable ordering).
FREEUSD_API std::string SaveToString(const freeusd::sdf::Layer& layer);

/// Load a layer file: .usda text, .usdc crate, a .usdz package (its root layer), or a
/// package-relative path such as "pkg.usdz[inner/layer.usda]" (packages may be nested).
FREEUSD_API ParseResult LoadFromFile(const std::string& path, const std::shared_ptr<freeusd::sdf::Layer>& layer);

/// Load a layer from in-memory file bytes in any of the formats LoadFromFile accepts.
FREEUSD_API ParseResult LoadFromBytes(std::string bytes, const std::shared_ptr<freeusd::sdf::Layer>& layer);

/// Save a layer, choosing the format by extension: ".usdc" and ".usd" write a binary crate,
/// anything else writes USDA text. ".usdz" is refused (packages are assembled from files).
FREEUSD_API ParseResult SaveToFile(const std::string& path, const freeusd::sdf::Layer& layer);

/// Encode a layer as USDC crate bytes.
FREEUSD_API ParseResult SaveToCrate(const freeusd::sdf::Layer& layer, std::vector<std::uint8_t>* out);

}  // namespace freeusd::io::usda

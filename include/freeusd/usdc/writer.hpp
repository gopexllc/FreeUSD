#pragma once
/* SPDX-License-Identifier: MIT */

// Spec-conformant USDC (Crate) writer.
//
// Clean-room implementation of AOUSD Core Specification 1.0, section 16.3. Writes the lowest
// crate version that can represent the document (0.8.0, raised to 0.9.0 for TimeCode values,
// 0.10.0 for path expressions, 0.11.0 for relocates and 0.12.0 for splines). WriteOptions can
// lower the starting point to 0.4.0 for readers that only know older versions; the version is
// still raised as far as the content needs.

#include <cstdint>
#include <string>
#include <vector>

#include "freeusd/export.hpp"
#include "freeusd/usdc/reader.hpp"

namespace freeusd::usdc {

/// Oldest crate version the writer can produce.
constexpr CrateVersion kMinWriteVersion{0, 4, 0};
/// Version written when nothing in the document needs a newer one (what OpenUSD writes too).
constexpr CrateVersion kDefaultWriteVersion{0, 8, 0};

struct WriteOptions {
  /// Compress integer and floating point arrays when the specification allows it.
  bool compress_arrays = true;
  /// Lowest version to write, from kMinWriteVersion up. The written version is raised when the
  /// document holds values that need a newer one (payload layer offsets and payload list ops
  /// need 0.8.0, and so on).
  CrateVersion version = kDefaultWriteVersion;
};

/// Encode \p doc as crate bytes. ``doc.version`` is ignored; the written version is chosen from
/// the value types present. Returns false and sets \p err_out if a value cannot be encoded.
FREEUSD_API bool WriteCrate(const CrateDocument& doc, std::vector<std::uint8_t>* out, std::string* err_out = nullptr,
                            const WriteOptions& options = {});

/// Encode \p doc and write it to \p path.
FREEUSD_API bool WriteCrateFile(const CrateDocument& doc, const std::string& path, std::string* err_out = nullptr,
                                const WriteOptions& options = {});

/// Crate version \p doc would be written with, starting from \p floor.
FREEUSD_API CrateVersion RequiredWriteVersion(const CrateDocument& doc, CrateVersion floor = kDefaultWriteVersion);

/// Parse "major.minor.patch" (or "major.minor"); false when it is not a version.
FREEUSD_API bool ParseCrateVersion(const std::string& text, CrateVersion* out);

}  // namespace freeusd::usdc

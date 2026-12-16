#pragma once
/* SPDX-License-Identifier: MIT */

// USDA text to a layer document (clean-room; follows the USDA grammar and the spec field
// tables in AOUSD Core Specification 1.0, sections 7.6 and 16.2).
//
// The result uses the same document model as the crate reader, so a USDA file can be written
// as `.usdc` with WriteCrate, and a `.usdc` file read with ReadCrate can be compared with one
// parsed from text.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "freeusd/export.hpp"
#include "freeusd/usdc/reader.hpp"

namespace freeusd::usdc {

struct UsdaImportError {
  std::size_t line = 0;    ///< 1-based; 0 when not tied to a position.
  std::size_t column = 0;  ///< 1-based byte column.
  std::string message;
};

struct UsdaImportOptions {
  /// Keep metadata fields the spec does not define (as UnregisteredValue). When false they
  /// are an error, as in the reference implementation without plugins.
  bool allow_unknown_metadata = true;
};

/// Parse USDA \p text into \p out (replacing its contents). Returns false with \p err set on
/// a syntax or type error. Constructs that are parsed but not represented (spline bodies)
/// are listed in \p warnings when it is non-null.
FREEUSD_API bool ImportUsda(std::string_view text, CrateDocument* out, UsdaImportError* err = nullptr,
                            std::vector<std::string>* warnings = nullptr, const UsdaImportOptions& options = {});

FREEUSD_API bool ImportUsdaFile(const std::string& path, CrateDocument* out, UsdaImportError* err = nullptr,
                                std::vector<std::string>* warnings = nullptr, const UsdaImportOptions& options = {});

/// Structural equality of two values (Value wrappers compared by their inner value, NaN equal
/// to NaN, dictionaries and variant selections compared as maps).
FREEUSD_API bool ValuesEqual(const Value& a, const Value& b);

/// True when both documents hold the same specs with the same fields and values, ignoring spec
/// and field order. On false, \p first_difference (when non-null) describes one difference.
FREEUSD_API bool DocumentsEquivalent(const CrateDocument& a, const CrateDocument& b,
                                     std::string* first_difference = nullptr);

}  // namespace freeusd::usdc

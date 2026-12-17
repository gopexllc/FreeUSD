#pragma once
/* SPDX-License-Identifier: MIT */

// Spec-conformant USDC (Crate) reader.
//
// Clean-room implementation of AOUSD Core Specification 1.0, section 16.3. Reads crate
// versions 0.7.0 through 0.12.0. See docs/usdc-crate.md for the observed details where real
// files differ from, or are more specific than, the specification text.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "freeusd/export.hpp"
#include "freeusd/usdc/value.hpp"

namespace freeusd::usdc {

struct CrateVersion {
  std::uint8_t major = 0;
  std::uint8_t minor = 0;
  std::uint8_t patch = 0;
};

/// Oldest and newest crate versions this reader accepts.
constexpr CrateVersion kMinReadVersion{0, 7, 0};
constexpr CrateVersion kMaxReadVersion{0, 12, 0};

struct Field {
  std::string name;
  Value value;
};

/// One spec: a path, its form, and its fields in on-disk order.
struct Spec {
  std::string path;
  SpecForm form = SpecForm::Unknown;
  std::vector<Field> fields;

  /// Field by name, or nullptr.
  FREEUSD_API const Value* FindField(const std::string& name) const noexcept;
};

/// A fully decoded crate document.
struct CrateDocument {
  CrateVersion version;
  std::vector<std::string> section_names;
  std::vector<std::string> tokens;
  std::vector<std::string> paths;
  std::vector<Spec> specs;

  /// Spec by path, or nullptr.
  FREEUSD_API const Spec* FindSpec(const std::string& path) const noexcept;
};

/// Limits that keep hostile files from exhausting memory or recursing without bound.
struct ReadLimits {
  std::uint64_t max_decompressed_bytes = 1ull << 32;  ///< Per compressed buffer.
  std::uint64_t max_elements = 1ull << 31;            ///< Per array, table or vector.
  int max_value_depth = 64;                           ///< Nesting of dictionaries, list ops and indirections.
};

/// Decode a crate document from memory. Returns false and sets \p err_out on any format error.
FREEUSD_API bool ReadCrate(const std::uint8_t* data, std::size_t size, CrateDocument* out,
                           std::string* err_out = nullptr, const ReadLimits& limits = {});

/// Decode a crate document from a file on disk.
FREEUSD_API bool ReadCrateFile(const std::string& path, CrateDocument* out, std::string* err_out = nullptr,
                               const ReadLimits& limits = {});

/// True when \p data starts with the ``PXR-USDC`` identifier.
FREEUSD_API bool LooksLikeCrate(const std::uint8_t* data, std::size_t size) noexcept;

/// Deterministic text dump of every spec and field, one field per line.
FREEUSD_API std::string DumpCrateDocument(const CrateDocument& doc);

}  // namespace freeusd::usdc

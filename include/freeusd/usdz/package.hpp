#pragma once
/* SPDX-License-Identifier: MIT */

// USDZ package reading and writing.
//
// Clean-room implementation of AOUSD Core Specification 1.0, section 16.4, over the public
// PKWARE ZIP application note: uncompressed, unencrypted, 32-bit ZIP archives whose first
// entry is the root layer and whose file data is aligned to 64 bytes.

#include <cstdint>
#include <string>
#include <vector>

#include "freeusd/export.hpp"

namespace freeusd::usdz {

/// One file inside a package.
struct Entry {
  std::string name;              ///< Path inside the package, '/' separated.
  std::uint64_t data_offset = 0; ///< Byte offset of the file data from the start of the package.
  std::uint64_t size = 0;        ///< Stored (= uncompressed) size in bytes.
  std::uint32_t crc32 = 0;
};

/// A package opened from memory. The bytes are copied and owned by the package.
class FREEUSD_API Package {
 public:
  /// Parse \p data. Returns false and sets \p err_out for archives that are not readable USDZ
  /// (compressed or encrypted entries, ZIP64, bounds errors). Out-of-spec layout details that
  /// do not prevent reading (alignment, comments) are reported through \p warnings_out.
  bool Open(const std::uint8_t* data, std::size_t size, std::string* err_out = nullptr,
            std::vector<std::string>* warnings_out = nullptr);
  bool OpenFile(const std::string& path, std::string* err_out = nullptr,
                std::vector<std::string>* warnings_out = nullptr);

  const std::vector<Entry>& Entries() const noexcept { return entries_; }

  /// First entry, which the specification makes the root layer. nullptr for an empty package.
  const Entry* RootLayer() const noexcept { return entries_.empty() ? nullptr : &entries_.front(); }

  /// Entry by name, or nullptr.
  const Entry* Find(const std::string& name) const noexcept;

  /// Copy of an entry's bytes.
  std::vector<std::uint8_t> Read(const Entry& entry) const;

  /// True when \p data starts with a ZIP local file header signature.
  static bool LooksLikePackage(const std::uint8_t* data, std::size_t size) noexcept;

 private:
  std::vector<std::uint8_t> bytes_;
  std::vector<Entry> entries_;
};

/// A file to put into a package.
struct FileToWrite {
  std::string name;
  std::vector<std::uint8_t> data;
};

/// Write a spec-conformant package. The first file becomes the root layer. Names must be
/// unique, relative, and use '/' separators; the package must fit in 32-bit ZIP limits.
FREEUSD_API bool WritePackage(const std::vector<FileToWrite>& files, std::vector<std::uint8_t>* out,
                              std::string* err_out = nullptr);
FREEUSD_API bool WritePackageFile(const std::vector<FileToWrite>& files, const std::string& path,
                                  std::string* err_out = nullptr);

/// CRC-32 (ISO-HDLC / ZIP polynomial 0xEDB88320).
FREEUSD_API std::uint32_t Crc32(const std::uint8_t* data, std::size_t size) noexcept;

}  // namespace freeusd::usdz

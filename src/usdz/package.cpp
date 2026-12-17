/* SPDX-License-Identifier: MIT */
// Clean-room USDZ package reader/writer (AOUSD Core Specification 1.0 section 16.4; ZIP
// structures from the public PKWARE APPNOTE).

#include "freeusd/usdz/package.hpp"

#include <array>
#include <cstring>
#include <fstream>
#include <set>

namespace freeusd::usdz {

namespace {

constexpr std::uint32_t kLocalSig = 0x04034b50;
constexpr std::uint32_t kCentralSig = 0x02014b50;
constexpr std::uint32_t kEndSig = 0x06054b50;
constexpr std::size_t kLocalHeaderSize = 30;
constexpr std::size_t kCentralHeaderSize = 46;
constexpr std::size_t kEndSize = 22;
constexpr std::size_t kAlignment = 64;
constexpr std::uint16_t kPaddingExtraId = 0x4655;  // FreeUSD padding field ("UF"); ignored by readers

std::uint16_t rd16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }
std::uint32_t rd32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}
void wr16(std::vector<std::uint8_t>* o, std::uint16_t v) {
  o->push_back(static_cast<std::uint8_t>(v));
  o->push_back(static_cast<std::uint8_t>(v >> 8));
}
void wr32(std::vector<std::uint8_t>* o, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) o->push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

bool fail(std::string* err, const std::string& msg) {
  if (err) *err = "usdz: " + msg;
  return false;
}

}  // namespace

std::uint32_t Crc32(const std::uint8_t* data, std::size_t size) noexcept {
  static const auto table = [] {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  std::uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

bool Package::LooksLikePackage(const std::uint8_t* data, std::size_t size) noexcept {
  return data && size >= 4 && rd32(data) == kLocalSig;
}

bool Package::Open(const std::uint8_t* data, std::size_t size, std::string* err,
                   std::vector<std::string>* warnings) {
  bytes_.assign(data, data + size);
  entries_.clear();
  const std::uint8_t* b = bytes_.data();
  const std::size_t n = bytes_.size();
  if (n < kEndSize) return fail(err, "file too small for a ZIP archive");
  // The specification puts the end record at the very end with no comment; tolerate a
  // trailing comment when reading.
  std::size_t end = SIZE_MAX;
  const std::size_t scan_floor = n > kEndSize + 0xFFFF ? n - kEndSize - 0xFFFF : 0;
  for (std::size_t p = n - kEndSize + 1; p-- > scan_floor;) {
    if (rd32(b + p) == kEndSig && p + kEndSize + rd16(b + p + 20) == n) {
      end = p;
      break;
    }
  }
  if (end == SIZE_MAX) return fail(err, "end of central directory record not found");
  if (end != n - kEndSize && warnings) warnings->push_back("archive comment present (not allowed by the specification)");
  if (rd16(b + end + 4) != 0 || rd16(b + end + 6) != 0) return fail(err, "multi-disk archives are not supported");
  const std::uint16_t count = rd16(b + end + 10);
  const std::uint32_t cd_size = rd32(b + end + 12);
  const std::uint32_t cd_off = rd32(b + end + 16);
  if (count == 0xFFFF || cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu) return fail(err, "ZIP64 archives are not supported");
  if (cd_off > end || cd_size > end - cd_off) return fail(err, "central directory out of range");
  std::size_t p = cd_off;
  std::set<std::string> names;
  for (std::uint16_t i = 0; i < count; ++i) {
    if (p + kCentralHeaderSize > cd_off + cd_size || rd32(b + p) != kCentralSig) {
      return fail(err, "bad central directory entry");
    }
    const std::uint16_t flags = rd16(b + p + 8);
    const std::uint16_t method = rd16(b + p + 10);
    const std::uint32_t crc = rd32(b + p + 16);
    const std::uint32_t csize = rd32(b + p + 20);
    const std::uint32_t usize = rd32(b + p + 24);
    const std::uint16_t name_len = rd16(b + p + 28);
    const std::uint16_t extra_len = rd16(b + p + 30);
    const std::uint16_t comment_len = rd16(b + p + 32);
    const std::uint32_t lho = rd32(b + p + 42);
    if (p + kCentralHeaderSize + name_len + extra_len + comment_len > cd_off + cd_size) {
      return fail(err, "central directory entry exceeds directory");
    }
    Entry e;
    e.name.assign(reinterpret_cast<const char*>(b + p + kCentralHeaderSize), name_len);
    if (flags & 0x1) return fail(err, "encrypted entry '" + e.name + "'");
    if (method != 0) return fail(err, "compressed entry '" + e.name + "' (USDZ entries must be stored)");
    if (csize != usize) return fail(err, "size mismatch for stored entry '" + e.name + "'");
    if (static_cast<std::size_t>(lho) + kLocalHeaderSize > n || rd32(b + lho) != kLocalSig) {
      return fail(err, "bad local header for '" + e.name + "'");
    }
    const std::size_t data = static_cast<std::size_t>(lho) + kLocalHeaderSize + rd16(b + lho + 26) + rd16(b + lho + 28);
    if (data > n || usize > n - data) return fail(err, "entry data out of range for '" + e.name + "'");
    e.data_offset = data;
    e.size = usize;
    e.crc32 = crc;
    if (warnings && data % kAlignment) warnings->push_back("entry '" + e.name + "' is not 64-byte aligned");
    if (!names.insert(e.name).second) return fail(err, "duplicate entry '" + e.name + "'");
    entries_.push_back(std::move(e));
    p += kCentralHeaderSize + name_len + extra_len + comment_len;
  }
  if (warnings) {
    for (const auto& e : entries_) {
      if (e.data_offset < entries_.front().data_offset) {
        warnings->push_back("root layer (first directory entry) is not the first file in the archive");
        break;
      }
    }
  }
  return true;
}

bool Package::OpenFile(const std::string& path, std::string* err, std::vector<std::string>* warnings) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return fail(err, "cannot open " + path);
  std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return Open(data.data(), data.size(), err, warnings);
}

const Entry* Package::Find(const std::string& name) const noexcept {
  for (const auto& e : entries_) {
    if (e.name == name) return &e;
  }
  return nullptr;
}

std::vector<std::uint8_t> Package::Read(const Entry& e) const {
  if (e.data_offset > bytes_.size() || e.size > bytes_.size() - e.data_offset) return {};
  return {bytes_.begin() + static_cast<std::ptrdiff_t>(e.data_offset),
          bytes_.begin() + static_cast<std::ptrdiff_t>(e.data_offset + e.size)};
}

bool WritePackage(const std::vector<FileToWrite>& files, std::vector<std::uint8_t>* out, std::string* err) {
  if (!out) return fail(err, "null output");
  if (files.size() >= 0xFFFF) return fail(err, "too many files for a 32-bit ZIP");
  std::set<std::string> names;
  for (const auto& f : files) {
    if (f.name.empty() || f.name[0] == '/' || f.name.find('\\') != std::string::npos ||
        f.name.find("..") != std::string::npos || f.name.size() > 0xFFFF) {
      return fail(err, "invalid entry name '" + f.name + "'");
    }
    if (!names.insert(f.name).second) return fail(err, "duplicate entry name '" + f.name + "'");
  }
  std::vector<std::uint8_t> o;
  struct Written {
    std::uint32_t offset;
    std::uint32_t crc;
    std::uint32_t size;
  };
  std::vector<Written> written;
  // Fixed DOS timestamp (1980-01-01 00:00) keeps output byte-stable.
  constexpr std::uint16_t kTime = 0;
  constexpr std::uint16_t kDate = (0 << 9) | (1 << 5) | 1;
  for (const auto& f : files) {
    if (f.data.size() > 0xFFFFFFFFull) return fail(err, "file too large for a 32-bit ZIP: " + f.name);
    const std::size_t header = o.size();
    // Pad with an extra field so that the data starts on a 64-byte boundary. An extra field
    // needs at least 4 bytes (id + length).
    std::size_t data_start = header + kLocalHeaderSize + f.name.size();
    std::size_t pad = (kAlignment - data_start % kAlignment) % kAlignment;
    if (pad != 0 && pad < 4) pad += kAlignment;
    const std::uint32_t crc = Crc32(f.data.data(), f.data.size());
    wr32(&o, kLocalSig);
    wr16(&o, 20);  // version needed: 2.0
    wr16(&o, 0);   // flags
    wr16(&o, 0);   // stored
    wr16(&o, kTime);
    wr16(&o, kDate);
    wr32(&o, crc);
    wr32(&o, static_cast<std::uint32_t>(f.data.size()));
    wr32(&o, static_cast<std::uint32_t>(f.data.size()));
    wr16(&o, static_cast<std::uint16_t>(f.name.size()));
    wr16(&o, static_cast<std::uint16_t>(pad));
    o.insert(o.end(), f.name.begin(), f.name.end());
    if (pad) {
      wr16(&o, kPaddingExtraId);
      wr16(&o, static_cast<std::uint16_t>(pad - 4));
      o.insert(o.end(), pad - 4, 0);
    }
    o.insert(o.end(), f.data.begin(), f.data.end());
    if (o.size() > 0xFFFFFFFFull) return fail(err, "package exceeds 32-bit ZIP limits");
    written.push_back({static_cast<std::uint32_t>(header), crc, static_cast<std::uint32_t>(f.data.size())});
  }
  const std::size_t cd_start = o.size();
  for (std::size_t i = 0; i < files.size(); ++i) {
    const auto& f = files[i];
    wr32(&o, kCentralSig);
    wr16(&o, 20);  // version made by
    wr16(&o, 20);  // version needed
    wr16(&o, 0);
    wr16(&o, 0);
    wr16(&o, kTime);
    wr16(&o, kDate);
    wr32(&o, written[i].crc);
    wr32(&o, written[i].size);
    wr32(&o, written[i].size);
    wr16(&o, static_cast<std::uint16_t>(f.name.size()));
    wr16(&o, 0);  // extra
    wr16(&o, 0);  // comment
    wr16(&o, 0);  // disk
    wr16(&o, 0);  // internal attributes
    wr32(&o, 0);  // external attributes
    wr32(&o, written[i].offset);
    o.insert(o.end(), f.name.begin(), f.name.end());
  }
  const std::size_t cd_size = o.size() - cd_start;
  if (o.size() > 0xFFFFFFFFull) return fail(err, "package exceeds 32-bit ZIP limits");
  wr32(&o, kEndSig);
  wr16(&o, 0);
  wr16(&o, 0);
  wr16(&o, static_cast<std::uint16_t>(files.size()));
  wr16(&o, static_cast<std::uint16_t>(files.size()));
  wr32(&o, static_cast<std::uint32_t>(cd_size));
  wr32(&o, static_cast<std::uint32_t>(cd_start));
  wr16(&o, 0);  // no comment
  *out = std::move(o);
  return true;
}

bool WritePackageFile(const std::vector<FileToWrite>& files, const std::string& path, std::string* err) {
  std::vector<std::uint8_t> bytes;
  if (!WritePackage(files, &bytes, err)) return false;
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return fail(err, "cannot open " + path);
  f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(f) || fail(err, "write failed for " + path);
}

}  // namespace freeusd::usdz

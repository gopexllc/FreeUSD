/* SPDX-License-Identifier: MIT */
// Clean-room LZ4 block codec and crate integer compression (AOUSD Core Specification 1.0, 16.3.7).

#include "compression.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

namespace freeusd::usdc::detail {

namespace {

bool fail(std::string* err, const char* msg) {
  if (err) *err = msg;
  return false;
}

std::uint64_t read_le(const std::uint8_t* p, std::size_t width) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < width; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
  return v;
}

void write_le(std::vector<std::uint8_t>* out, std::uint64_t v, std::size_t width) {
  for (std::size_t i = 0; i < width; ++i) out->push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

std::int64_t sign_extend(std::uint64_t v, std::size_t width) {
  if (width >= 8) return static_cast<std::int64_t>(v);
  const std::uint64_t sign = 1ull << (width * 8 - 1);
  const std::uint64_t mask = (1ull << (width * 8)) - 1;
  v &= mask;
  return static_cast<std::int64_t>((v ^ sign) - sign);
}

}  // namespace

bool Lz4DecodeBlock(const std::uint8_t* src, std::size_t src_size, std::size_t max_out, std::vector<std::uint8_t>* out,
                    std::string* err) {
  out->clear();
  std::size_t i = 0;
  while (i < src_size) {
    const std::uint8_t token = src[i++];
    std::size_t literal_len = token >> 4;
    if (literal_len == 15) {
      std::uint8_t b = 0;
      do {
        if (i >= src_size) return fail(err, "lz4: truncated literal length");
        b = src[i++];
        literal_len += b;
      } while (b == 255);
    }
    if (literal_len > src_size - i) return fail(err, "lz4: literal run exceeds input");
    if (literal_len > max_out - out->size()) return fail(err, "lz4: output exceeds limit");
    out->insert(out->end(), src + i, src + i + literal_len);
    i += literal_len;
    if (i == src_size) break;  // last sequence has literals only
    if (src_size - i < 2) return fail(err, "lz4: truncated match offset");
    const std::size_t offset = static_cast<std::size_t>(src[i]) | (static_cast<std::size_t>(src[i + 1]) << 8);
    i += 2;
    if (offset == 0 || offset > out->size()) return fail(err, "lz4: invalid match offset");
    std::size_t match_len = token & 0x0F;
    if (match_len == 15) {
      std::uint8_t b = 0;
      do {
        if (i >= src_size) return fail(err, "lz4: truncated match length");
        b = src[i++];
        match_len += b;
      } while (b == 255);
    }
    match_len += 4;
    if (match_len > max_out - out->size()) return fail(err, "lz4: output exceeds limit");
    const std::size_t start = out->size() - offset;
    for (std::size_t k = 0; k < match_len; ++k) out->push_back((*out)[start + k]);
  }
  return true;
}

std::vector<std::uint8_t> Lz4EncodeBlock(const std::uint8_t* src, std::size_t n) {
  std::vector<std::uint8_t> out;
  out.reserve(n + n / 255 + 16);
  constexpr std::size_t kMinMatch = 4;
  constexpr std::size_t kLastLiterals = 5;   // block format: last 5 bytes are literals
  constexpr std::size_t kMatchSafety = 12;   // no match may start in the last 12 bytes
  std::unordered_map<std::uint32_t, std::size_t> table;
  std::size_t anchor = 0;
  std::size_t i = 0;
  auto emit_len = [&](std::size_t len) {
    while (len >= 255) {
      out.push_back(255);
      len -= 255;
    }
    out.push_back(static_cast<std::uint8_t>(len));
  };
  auto emit_sequence = [&](std::size_t lit_start, std::size_t lit_len, std::size_t offset, std::size_t match_len,
                           bool has_match) {
    const std::size_t ml = has_match ? match_len - kMinMatch : 0;
    std::uint8_t token = static_cast<std::uint8_t>((std::min<std::size_t>(lit_len, 15) << 4) |
                                                   (has_match ? std::min<std::size_t>(ml, 15) : 0));
    out.push_back(token);
    if (lit_len >= 15) emit_len(lit_len - 15);
    out.insert(out.end(), src + lit_start, src + lit_start + lit_len);
    if (!has_match) return;
    out.push_back(static_cast<std::uint8_t>(offset & 0xFF));
    out.push_back(static_cast<std::uint8_t>(offset >> 8));
    if (ml >= 15) emit_len(ml - 15);
  };
  if (n > kMatchSafety) {
    const std::size_t match_limit = n - kLastLiterals;
    while (i + kMatchSafety <= n) {
      std::uint32_t seq;
      std::memcpy(&seq, src + i, 4);
      auto it = table.find(seq);
      std::size_t candidate = (it == table.end()) ? SIZE_MAX : it->second;
      table[seq] = i;
      if (candidate != SIZE_MAX && i - candidate <= 0xFFFF && std::memcmp(src + candidate, src + i, 4) == 0) {
        std::size_t len = kMinMatch;
        while (i + len < match_limit && src[candidate + len] == src[i + len]) ++len;
        emit_sequence(anchor, i - anchor, i - candidate, len, true);
        i += len;
        anchor = i;
        continue;
      }
      ++i;
    }
  }
  emit_sequence(anchor, n - anchor, 0, 0, false);
  return out;
}

bool DecodeCrateBuffer(const std::uint8_t* src, std::size_t src_size, std::size_t max_out,
                       std::vector<std::uint8_t>* out, std::string* err) {
  if (src_size < 1) return fail(err, "crate buffer: missing chunk count");
  // Observed in files written by existing tools: the chunk count is a single byte, although
  // the specification text describes an 8-byte count (docs/usdc-crate.md).
  const std::uint8_t chunks = src[0];
  if (chunks == 0) return Lz4DecodeBlock(src + 1, src_size - 1, max_out, out, err);
  out->clear();
  std::size_t pos = 1;
  std::vector<std::uint8_t> part;
  for (std::uint8_t c = 0; c < chunks; ++c) {
    // Multi-chunk buffers only occur for very large payloads and have not been observed in
    // test files; the chunk size width follows the specification text (8 bytes). Unverified.
    if (src_size - pos < 8) return fail(err, "crate buffer: truncated chunk size");
    const std::uint64_t chunk = read_le(src + pos, 8);
    pos += 8;
    if (chunk > src_size - pos) return fail(err, "crate buffer: chunk exceeds input");
    if (!Lz4DecodeBlock(src + pos, static_cast<std::size_t>(chunk), max_out - out->size(), &part, err)) return false;
    out->insert(out->end(), part.begin(), part.end());
    pos += static_cast<std::size_t>(chunk);
  }
  return true;
}

std::vector<std::uint8_t> EncodeCrateBuffer(const std::uint8_t* src, std::size_t src_size) {
  std::vector<std::uint8_t> out;
  out.push_back(0);
  const auto block = Lz4EncodeBlock(src, src_size);
  out.insert(out.end(), block.begin(), block.end());
  return out;
}

std::size_t IntEncodedBound(std::size_t count, std::size_t width) noexcept {
  return width + (count * 2 + 7) / 8 + count * width;
}

bool DecodeIntegers(const std::uint8_t* src, std::size_t src_size, std::size_t count, std::size_t width,
                    std::vector<std::int64_t>* out, std::string* err) {
  out->clear();
  if (count == 0) return true;
  const std::size_t code_bytes = (count * 2 + 7) / 8;
  if (src_size < width + code_bytes) return fail(err, "integer decode: truncated header");
  const std::int64_t common = sign_extend(read_le(src, width), width);
  const std::uint8_t* codes = src + width;
  std::size_t pos = width + code_bytes;
  out->reserve(count);
  std::uint64_t prev = 0;
  const std::uint64_t mask = width >= 8 ? ~0ull : ((1ull << (width * 8)) - 1);
  for (std::size_t k = 0; k < count; ++k) {
    const unsigned code = (codes[k / 4] >> (2 * (k % 4))) & 3u;
    std::int64_t delta = common;
    if (code != 0) {
      const std::size_t w = code == 1 ? width / 4 : code == 2 ? width / 2 : width;
      if (src_size - pos < w) return fail(err, "integer decode: truncated values");
      delta = sign_extend(read_le(src + pos, w), w);
      pos += w;
    }
    prev = (prev + static_cast<std::uint64_t>(delta)) & mask;
    out->push_back(sign_extend(prev, width));
  }
  return true;
}

std::vector<std::uint8_t> EncodeIntegers(const std::vector<std::int64_t>& values, std::size_t width) {
  std::vector<std::uint8_t> out;
  if (values.empty()) return out;
  const std::uint64_t mask = width >= 8 ? ~0ull : ((1ull << (width * 8)) - 1);
  std::vector<std::int64_t> deltas;
  deltas.reserve(values.size());
  std::uint64_t prev = 0;
  for (std::int64_t v : values) {
    const std::uint64_t cur = static_cast<std::uint64_t>(v) & mask;
    deltas.push_back(sign_extend((cur - prev) & mask, width));
    prev = cur;
  }
  // Most common delta; ties resolve to the smallest value for deterministic output.
  std::map<std::int64_t, std::size_t> counts;
  for (std::int64_t d : deltas) ++counts[d];
  std::int64_t common = deltas[0];
  std::size_t best = 0;
  for (const auto& [d, c] : counts) {
    if (c > best) {
      best = c;
      common = d;
    }
  }
  write_le(&out, static_cast<std::uint64_t>(common), width);
  const std::size_t code_pos = out.size();
  out.resize(out.size() + (deltas.size() * 2 + 7) / 8, 0);
  const std::int64_t q = width == 4 ? INT8_MAX : INT16_MAX;
  const std::int64_t qmin = width == 4 ? INT8_MIN : INT16_MIN;
  const std::int64_t h = width == 4 ? INT16_MAX : INT32_MAX;
  const std::int64_t hmin = width == 4 ? INT16_MIN : INT32_MIN;
  for (std::size_t k = 0; k < deltas.size(); ++k) {
    const std::int64_t d = deltas[k];
    unsigned code;
    if (d == common) {
      code = 0;
    } else if (d >= qmin && d <= q) {
      code = 1;
      write_le(&out, static_cast<std::uint64_t>(d), width / 4);
    } else if (d >= hmin && d <= h) {
      code = 2;
      write_le(&out, static_cast<std::uint64_t>(d), width / 2);
    } else {
      code = 3;
      write_le(&out, static_cast<std::uint64_t>(d), width);
    }
    out[code_pos + k / 4] |= static_cast<std::uint8_t>(code << (2 * (k % 4)));
  }
  return out;
}

}  // namespace freeusd::usdc::detail

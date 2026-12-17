#pragma once
/* SPDX-License-Identifier: MIT */

// Internal: LZ4 block decoding, crate chunked buffers, and crate integer compression.
// Clean-room, written from the public LZ4 block format description and AOUSD Core
// Specification 1.0 section 16.3.7.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace freeusd::usdc::detail {

/// Decode one raw LZ4 block (no frame). Output may not exceed \p max_out bytes.
bool Lz4DecodeBlock(const std::uint8_t* src, std::size_t src_size, std::size_t max_out, std::vector<std::uint8_t>* out,
                    std::string* err);

/// Encode one raw LZ4 block. Produces a valid block using a simple greedy matcher.
std::vector<std::uint8_t> Lz4EncodeBlock(const std::uint8_t* src, std::size_t src_size);

/// Decode a crate compressed buffer: a chunk-count prefix followed by one LZ4 block (count 0)
/// or size-prefixed chunks. See docs/usdc-crate.md for the observed prefix width.
bool DecodeCrateBuffer(const std::uint8_t* src, std::size_t src_size, std::size_t max_out,
                       std::vector<std::uint8_t>* out, std::string* err);

/// Encode a crate compressed buffer as a single chunk (count 0).
std::vector<std::uint8_t> EncodeCrateBuffer(const std::uint8_t* src, std::size_t src_size);

/// Upper bound of the integer-encoded byte size for \p count values of \p width bytes.
std::size_t IntEncodedBound(std::size_t count, std::size_t width) noexcept;

/// Decode the delta/codepoint integer encoding (already decompressed) into \p count values.
/// \p width is 4 or 8. Values are returned sign-extended to 64 bits (wrap-around arithmetic
/// at \p width).
bool DecodeIntegers(const std::uint8_t* src, std::size_t src_size, std::size_t count, std::size_t width,
                    std::vector<std::int64_t>* out, std::string* err);

/// Encode integers with the delta/codepoint scheme (not yet LZ4 compressed).
std::vector<std::uint8_t> EncodeIntegers(const std::vector<std::int64_t>& values, std::size_t width);

}  // namespace freeusd::usdc::detail

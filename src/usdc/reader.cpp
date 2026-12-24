/* SPDX-License-Identifier: MIT */
// Clean-room USDC (Crate) reader. Implements AOUSD Core Specification 1.0, section 16.3.
// Where the specification text is ambiguous or differs from files written by existing tools,
// the behavior chosen here is recorded in docs/usdc-crate.md.

#include "freeusd/usdc/reader.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <new>
#include <sstream>

#include "compression.hpp"

namespace freeusd::usdc {

namespace {

constexpr std::size_t kHeaderSize = 8 + 8 + 8 + 8;  // identifier, version, TOC offset, reserved
constexpr std::uint32_t kFieldSetTerminator = 0xFFFFFFFFu;

bool version_less(const CrateVersion& a, const CrateVersion& b) {
  if (a.major != b.major) return a.major < b.major;
  if (a.minor != b.minor) return a.minor < b.minor;
  return a.patch < b.patch;
}

double half_to_double(std::uint16_t h) {
  const int sign = (h >> 15) & 1;
  const int exp = (h >> 10) & 0x1F;
  const int mant = h & 0x3FF;
  double v;
  if (exp == 0) {
    v = std::ldexp(static_cast<double>(mant), -24);
  } else if (exp == 31) {
    v = mant ? std::nan("") : INFINITY;
  } else {
    v = std::ldexp(static_cast<double>(mant | 0x400), exp - 25);
  }
  return sign ? -v : v;
}

class Reader {
 public:
  Reader(const std::uint8_t* data, std::size_t size, const ReadLimits& limits, CrateDocument* doc)
      : data_(data), size_(size), limits_(limits), doc_(doc) {}

  bool Run(std::string* err) {
    err_ = err;
    if (!LooksLikeCrate(data_, size_) || size_ < kHeaderSize) return Fail("not a crate file (missing PXR-USDC header)");
    doc_->version = {data_[8], data_[9], data_[10]};
    if (version_less(doc_->version, kMinReadVersion) || version_less(kMaxReadVersion, doc_->version)) {
      return Fail("unsupported crate version " + std::to_string(doc_->version.major) + "." +
                  std::to_string(doc_->version.minor) + "." + std::to_string(doc_->version.patch));
    }
    std::uint64_t toc = 0;
    if (!U64(16, &toc)) return false;
    std::uint64_t nsections = 0;
    if (!U64(toc, &nsections)) return false;
    if (nsections > (size_ - toc - 8) / 32) return Fail("table of contents exceeds file");
    for (std::uint64_t i = 0; i < nsections; ++i) {
      const std::size_t rec = static_cast<std::size_t>(toc + 8 + 32 * i);
      char name[17] = {};
      std::memcpy(name, data_ + rec, 16);
      std::uint64_t start = 0, sz = 0;
      U64(rec + 16, &start);
      U64(rec + 24, &sz);
      if (start > size_ || sz > size_ - start) return Fail(std::string("section ") + name + " exceeds file");
      sections_[name] = {start, sz};
      doc_->section_names.emplace_back(name);
    }
    return ReadTokens() && ReadStrings() && ReadFields() && ReadFieldSets() && ReadPaths() && ReadSpecs();
  }

 private:
  struct Section {
    std::uint64_t start = 0;
    std::uint64_t size = 0;
  };

  bool Fail(const std::string& msg) {
    if (err_) *err_ = "usdc: " + msg;
    return false;
  }

  bool Check(std::uint64_t pos, std::uint64_t n) {
    if (pos > size_ || n > size_ - pos) return Fail("read past end of file at offset " + std::to_string(pos));
    return true;
  }

  template <typename T>
  bool Read(std::uint64_t pos, T* out) {
    if (!Check(pos, sizeof(T))) return false;
    std::memcpy(out, data_ + pos, sizeof(T));  // little-endian hosts; see docs/usdc-crate.md
    return true;
  }

  bool U64(std::uint64_t pos, std::uint64_t* out) { return Read(pos, out); }

  bool Count(std::uint64_t pos, std::uint64_t* out) {
    if (!U64(pos, out)) return false;
    if (*out > limits_.max_elements) return Fail("element count exceeds limit");
    return true;
  }

  // Compressed buffer at pos of exactly csize bytes.
  bool Decompress(std::uint64_t pos, std::uint64_t csize, std::size_t max_out, std::vector<std::uint8_t>* out) {
    if (!Check(pos, csize)) return false;
    if (max_out > limits_.max_decompressed_bytes) max_out = static_cast<std::size_t>(limits_.max_decompressed_bytes);
    std::string e;
    if (!detail::DecodeCrateBuffer(data_ + pos, static_cast<std::size_t>(csize), max_out, out, &e)) return Fail(e);
    return true;
  }

  // Compressed integer array: u64 compressed size + crate buffer. Advances *pos.
  bool CompressedInts(std::uint64_t* pos, std::size_t count, std::size_t width, std::vector<std::int64_t>* out) {
    std::uint64_t csize = 0;
    if (!U64(*pos, &csize)) return false;
    std::vector<std::uint8_t> raw;
    if (!Decompress(*pos + 8, csize, detail::IntEncodedBound(count, width), &raw)) return false;
    std::string e;
    if (!detail::DecodeIntegers(raw.data(), raw.size(), count, width, out, &e)) return Fail(e);
    *pos += 8 + csize;
    return true;
  }

  const Section* Find(const char* name) {
    auto it = sections_.find(name);
    return it == sections_.end() ? nullptr : &it->second;
  }

  bool ReadTokens() {
    const Section* s = Find("TOKENS");
    if (!s) return true;
    std::uint64_t count = 0, usize = 0, csize = 0;
    if (!Count(s->start, &count) || !U64(s->start + 8, &usize) || !U64(s->start + 16, &csize)) return false;
    std::vector<std::uint8_t> raw;
    if (!Decompress(s->start + 24, csize, static_cast<std::size_t>(usize), &raw)) return false;
    if (raw.size() != usize) return Fail("TOKENS uncompressed size mismatch");
    if (count > raw.size()) return Fail("TOKENS count exceeds data");  // each token ends in a NUL
    doc_->tokens.reserve(static_cast<std::size_t>(count));
    std::size_t begin = 0;
    for (std::size_t i = 0; i < raw.size() && doc_->tokens.size() < count; ++i) {
      if (raw[i] == 0) {
        doc_->tokens.emplace_back(reinterpret_cast<const char*>(raw.data() + begin), i - begin);
        begin = i + 1;
      }
    }
    if (doc_->tokens.size() != count) return Fail("TOKENS count mismatch");
    return true;
  }

  bool ReadStrings() {
    const Section* s = Find("STRINGS");
    if (!s) return true;
    std::uint64_t count = 0;
    if (!Count(s->start, &count) || !Check(s->start + 8, count * 4)) return false;
    strings_.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < strings_.size(); ++i) {
      std::uint32_t idx = 0;
      Read(s->start + 8 + 4 * i, &idx);
      if (idx >= doc_->tokens.size()) return Fail("STRINGS index out of range");
      strings_[i] = idx;
    }
    return true;
  }

  bool ReadFields() {
    const Section* s = Find("FIELDS");
    if (!s) return true;
    std::uint64_t count = 0;
    if (!Count(s->start, &count)) return false;
    std::uint64_t pos = s->start + 8;
    std::vector<std::int64_t> names;
    if (!CompressedInts(&pos, static_cast<std::size_t>(count), 4, &names)) return false;
    std::uint64_t vsize = 0;
    if (!U64(pos, &vsize)) return false;
    std::vector<std::uint8_t> raw;
    if (!Decompress(pos + 8, vsize, static_cast<std::size_t>(count) * 8, &raw)) return false;
    if (raw.size() != count * 8) return Fail("FIELDS value representation size mismatch");
    field_names_.resize(static_cast<std::size_t>(count));
    field_reps_.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < field_names_.size(); ++i) {
      const auto t = static_cast<std::uint32_t>(names[i]);
      if (t >= doc_->tokens.size()) return Fail("FIELDS token index out of range");
      field_names_[i] = t;
      std::memcpy(&field_reps_[i], raw.data() + 8 * i, 8);
    }
    return true;
  }

  bool ReadFieldSets() {
    const Section* s = Find("FIELDSETS");
    if (!s) return true;
    std::uint64_t count = 0;
    if (!Count(s->start, &count)) return false;
    std::uint64_t pos = s->start + 8;
    std::vector<std::int64_t> v;
    if (!CompressedInts(&pos, static_cast<std::size_t>(count), 4, &v)) return false;
    field_sets_.resize(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
      field_sets_[i] = static_cast<std::uint32_t>(v[i]);
      if (field_sets_[i] != kFieldSetTerminator && field_sets_[i] >= field_reps_.size()) {
        return Fail("FIELDSETS field index out of range");
      }
    }
    return true;
  }

  bool ReadPaths() {
    const Section* s = Find("PATHS");
    if (!s) return true;
    std::uint64_t npaths = 0, nencoded = 0;
    // Observed: the section stores the path count and then the encoded entry count before the
    // three arrays (docs/usdc-crate.md).
    if (!Count(s->start, &npaths) || !Count(s->start + 8, &nencoded)) return false;
    std::uint64_t pos = s->start + 16;
    std::vector<std::int64_t> path_idx, elem, jumps;
    const auto n = static_cast<std::size_t>(nencoded);
    if (!CompressedInts(&pos, n, 4, &path_idx) || !CompressedInts(&pos, n, 4, &elem) ||
        !CompressedInts(&pos, n, 4, &jumps)) {
      return false;
    }
    // npaths may exceed nencoded: the empty path (used by references without a prim path)
    // has an index but no tree entry, so unvisited indices stay empty.
    if (npaths > limits_.max_elements || npaths > nencoded + 1024) return Fail("PATHS count too large");
    doc_->paths.assign(static_cast<std::size_t>(npaths), std::string());
    if (n == 0) return true;
    struct Work {
      std::size_t index;
      std::string parent;
    };
    std::vector<Work> stack{{0, std::string()}};
    std::size_t visited = 0;
    while (!stack.empty()) {
      Work w = std::move(stack.back());
      stack.pop_back();
      std::size_t i = w.index;
      std::string parent = std::move(w.parent);
      for (;;) {
        if (i >= n) return Fail("PATHS jump out of range");
        if (++visited > n) return Fail("PATHS jump table loops");
        std::string path;
        if (parent.empty()) {
          path = "/";
        } else {
          const std::int64_t e = elem[i];
          const std::uint64_t t = static_cast<std::uint64_t>(e < 0 ? -e : e);
          if (e == 0 || t >= doc_->tokens.size()) return Fail("PATHS element token index invalid");
          const std::string& tok = doc_->tokens[static_cast<std::size_t>(t)];
          if (e < 0) {
            path = parent + "." + tok;
          } else if (!tok.empty() && (tok[0] == '{' || tok[0] == '[')) {
            path = parent + tok;  // variant selection or target element
          } else {
            // Prim children: no separator after the root or after a variant selection.
            const bool bare = parent == "/" || parent.back() == '}';
            path = (bare ? parent : parent + "/") + tok;
          }
        }
        const auto pi = static_cast<std::uint64_t>(path_idx[i]);
        if (pi >= npaths) return Fail("PATHS path index out of range");
        doc_->paths[static_cast<std::size_t>(pi)] = path;
        const std::int64_t j = jumps[i];
        const bool has_child = j > 0 || j == -1;
        const bool has_sibling = j >= 0;
        if (has_child) {
          if (has_sibling) stack.push_back({i + static_cast<std::size_t>(j), parent});
          parent = path;
          ++i;
        } else if (has_sibling) {
          ++i;
        } else {
          break;
        }
      }
    }
    return true;
  }

  bool ReadSpecs() {
    const Section* s = Find("SPECS");
    if (!s) return true;
    std::uint64_t count = 0;
    if (!Count(s->start, &count)) return false;
    std::uint64_t pos = s->start + 8;
    const auto n = static_cast<std::size_t>(count);
    std::vector<std::int64_t> paths, fsets, forms;
    if (!CompressedInts(&pos, n, 4, &paths) || !CompressedInts(&pos, n, 4, &fsets) ||
        !CompressedInts(&pos, n, 4, &forms)) {
      return false;
    }
    doc_->specs.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
      Spec& spec = doc_->specs[i];
      const auto p = static_cast<std::uint32_t>(paths[i]);
      if (p >= doc_->paths.size()) return Fail("SPECS path index out of range");
      spec.path = doc_->paths[p];
      spec.form = static_cast<SpecForm>(static_cast<std::uint32_t>(forms[i]));
      for (std::size_t f = static_cast<std::uint32_t>(fsets[i]);; ++f) {
        if (f >= field_sets_.size()) return Fail("SPECS field set index out of range");
        const std::uint32_t field = field_sets_[f];
        if (field == kFieldSetTerminator) break;
        Field out;
        out.name = doc_->tokens[field_names_[field]];
        if (!DecodeRep(field_reps_[field], &out.value, 0)) {
          return Fail("field '" + out.name + "' on " + spec.path + ": " + (err_ ? *err_ : std::string()));
        }
        spec.fields.push_back(std::move(out));
      }
    }
    return true;
  }

  // ---- values --------------------------------------------------------------------------

  bool Token(std::uint64_t idx, std::string* out) {
    if (idx >= doc_->tokens.size()) return Fail("token index out of range");
    *out = doc_->tokens[static_cast<std::size_t>(idx)];
    return true;
  }

  bool String(std::uint64_t idx, std::string* out) {
    if (idx >= strings_.size()) return Fail("string index out of range");
    *out = doc_->tokens[strings_[static_cast<std::size_t>(idx)]];
    return true;
  }

  bool PathAt(std::uint64_t idx, std::string* out) {
    if (idx >= doc_->paths.size()) return Fail("path index out of range");
    *out = doc_->paths[static_cast<std::size_t>(idx)];
    return true;
  }

  bool DecodeRep(std::uint64_t rep, Value* out, int depth) {
    if (depth > limits_.max_value_depth) return Fail("value nesting exceeds limit");
    const std::uint64_t payload = rep & ((1ull << 48) - 1);
    const auto type_id = static_cast<std::uint8_t>((rep >> 48) & 0xFF);
    const auto flags = static_cast<std::uint8_t>(rep >> 56);
    const bool is_array = (flags & 0x80) != 0;
    const bool inlined = (flags & 0x40) != 0;
    const bool compressed = (flags & 0x20) != 0;
    if (type_id == 0 || type_id > kMaxValueTypeId) return Fail("unknown value type id " + std::to_string(type_id));
    *out = Value();
    out->type = static_cast<ValueType>(type_id);
    out->is_array = is_array;
    if (inlined) return DecodeInlined(static_cast<std::uint32_t>(payload), out);
    if (is_array) return DecodeArray(payload, compressed, out);
    return DecodeAt(payload, out, depth);
  }

  bool DecodeInlined(std::uint32_t bits, Value* out) {
    const ValueType t = out->type;
    const StorageKind storage = ValueTypeStorage(t);
    const std::size_t comps = ValueTypeComponentCount(t);
    auto int8_at = [&](std::size_t k) { return static_cast<std::int8_t>((bits >> (8 * k)) & 0xFF); };
    float f;
    switch (t) {
      case ValueType::Bool: out->ints = {bits != 0 ? 1 : 0}; return true;
      case ValueType::UChar: out->ints = {static_cast<std::int64_t>(bits & 0xFF)}; return true;
      case ValueType::Int:
      case ValueType::Int64:
      case ValueType::Specifier:
      case ValueType::Permission:
      case ValueType::Variability: out->ints = {static_cast<std::int32_t>(bits)}; return true;
      case ValueType::UInt: out->ints = {static_cast<std::int64_t>(bits)}; return true;
      case ValueType::UInt64: out->uints = {bits}; return true;
      case ValueType::Half: out->reals = {half_to_double(static_cast<std::uint16_t>(bits))}; return true;
      case ValueType::Float:
      case ValueType::Double:
      case ValueType::TimeCode:
        std::memcpy(&f, &bits, 4);
        out->reals = {static_cast<double>(f)};
        return true;
      case ValueType::String: out->strings.resize(1); return String(bits, &out->strings[0]);
      case ValueType::Token:
      case ValueType::Asset:
      case ValueType::PathExpression: out->strings.resize(1); return Token(bits, &out->strings[0]);
      case ValueType::ValueBlock: return true;
      case ValueType::Dictionary: out->dictionary = std::make_shared<Dictionary>(); return true;
      case ValueType::Vec2h:
        out->reals = {half_to_double(static_cast<std::uint16_t>(bits & 0xFFFF)),
                      half_to_double(static_cast<std::uint16_t>(bits >> 16))};
        return true;
      case ValueType::Matrix2d:
      case ValueType::Matrix3d:
      case ValueType::Matrix4d: {
        const std::size_t n = t == ValueType::Matrix2d ? 2 : t == ValueType::Matrix3d ? 3 : 4;
        out->reals.assign(n * n, 0.0);
        for (std::size_t k = 0; k < n; ++k) out->reals[k * n + k] = int8_at(k);
        return true;
      }
      default:
        break;
    }
    if ((storage == StorageKind::Real || storage == StorageKind::Int) && comps >= 2 && comps <= 4) {
      for (std::size_t k = 0; k < comps; ++k) {
        if (storage == StorageKind::Real) out->reals.push_back(int8_at(k));
        else out->ints.push_back(int8_at(k));
      }
      return true;
    }
    return Fail(std::string("value type ") + ValueTypeName(t) + " cannot be inlined");
  }

  // Read `count` plain elements of a fixed-size type at pos into out.
  bool ReadElements(std::uint64_t pos, std::size_t count, Value* out, std::uint64_t* end = nullptr) {
    const ValueType t = out->type;
    const StorageKind storage = ValueTypeStorage(t);
    const std::size_t comps = ValueTypeComponentCount(t) ? ValueTypeComponentCount(t) : 1;
    const std::size_t total = count * comps;
    std::size_t width = 0;
    switch (t) {
      case ValueType::Bool:
      case ValueType::UChar: width = 1; break;
      case ValueType::Half:
      case ValueType::Quath:
      case ValueType::Vec2h:
      case ValueType::Vec3h:
      case ValueType::Vec4h: width = 2; break;
      case ValueType::Int:
      case ValueType::UInt:
      case ValueType::Float:
      case ValueType::Quatf:
      case ValueType::Vec2f:
      case ValueType::Vec3f:
      case ValueType::Vec4f:
      case ValueType::Vec2i:
      case ValueType::Vec3i:
      case ValueType::Vec4i:
      case ValueType::String:
      case ValueType::Token:
      case ValueType::Asset:
      case ValueType::PathExpression:
      case ValueType::Specifier:
      case ValueType::Permission:
      case ValueType::Variability: width = 4; break;
      default: width = 8; break;
    }
    if (count > limits_.max_elements || !Check(pos, static_cast<std::uint64_t>(total) * width)) {
      return Fail("array exceeds file");
    }
    const std::uint8_t* p = data_ + pos;
    for (std::size_t k = 0; k < total; ++k, p += width) {
      std::uint64_t raw = 0;
      std::memcpy(&raw, p, width);
      switch (storage) {
        case StorageKind::Int:
          if (t == ValueType::UInt) out->ints.push_back(static_cast<std::uint32_t>(raw));
          else if (width == 1) out->ints.push_back(t == ValueType::Bool ? (raw != 0) : static_cast<std::int64_t>(raw));
          else if (width == 4) out->ints.push_back(static_cast<std::int32_t>(raw));
          else out->ints.push_back(static_cast<std::int64_t>(raw));
          break;
        case StorageKind::UInt64: out->uints.push_back(raw); break;
        case StorageKind::Real:
          if (width == 2) {
            out->reals.push_back(half_to_double(static_cast<std::uint16_t>(raw)));
          } else if (width == 4) {
            float f;
            std::memcpy(&f, p, 4);
            out->reals.push_back(f);
          } else {
            double d;
            std::memcpy(&d, p, 8);
            out->reals.push_back(d);
          }
          break;
        case StorageKind::String: {
          std::string s;
          // Non-inlined strings, assets and path expressions index the STRINGS table; tokens
          // index the TOKENS table (16.3.10.11 - 16.3.10.14).
          const bool ok = t == ValueType::Token ? Token(raw, &s) : String(raw, &s);
          if (!ok) return false;
          out->strings.push_back(std::move(s));
          break;
        }
        default:
          return Fail(std::string("value type ") + ValueTypeName(t) + " has no element layout");
      }
    }
    if (end) *end = pos + static_cast<std::uint64_t>(total) * width;
    return true;
  }

  bool DecodeArray(std::uint64_t pos, bool compressed, Value* out) {
    if (pos == 0) return true;  // empty array
    const StorageKind storage = ValueTypeStorage(out->type);
    if (storage == StorageKind::Composite || storage == StorageKind::None) {
      return Fail(std::string("value type ") + ValueTypeName(out->type) + " cannot be an array");
    }
    std::uint64_t count = 0;
    if (version_less(doc_->version, CrateVersion{0, 7, 0})) {
      // Before 0.7.0 array sizes are 32 bit, and before 0.5.0 a 32 bit rank (always 1) precedes
      // the size.
      if (version_less(doc_->version, CrateVersion{0, 5, 0})) pos += 4;
      std::uint32_t c32 = 0;
      if (!Read(pos, &c32)) return false;
      if (c32 > limits_.max_elements) return Fail("element count exceeds limit");
      count = c32;
      pos += 4;
    } else {
      if (!Count(pos, &count)) return false;
      pos += 8;
    }
    const auto n = static_cast<std::size_t>(count);
    // Arrays shorter than 16 elements are stored uncompressed even when flagged compressed
    // (OpenUSD writes and reads them that way).
    if (!compressed || n < 16) return ReadElements(pos, n, out);
    std::vector<std::int64_t> ints;
    switch (out->type) {
      case ValueType::Int:
      case ValueType::UInt:
        if (!CompressedInts(&pos, n, 4, &ints)) return false;
        for (auto v : ints) out->ints.push_back(out->type == ValueType::UInt ? static_cast<std::uint32_t>(v) : v);
        return true;
      case ValueType::Int64:
        return CompressedInts(&pos, n, 8, &out->ints);
      case ValueType::UInt64:
        if (!CompressedInts(&pos, n, 8, &ints)) return false;
        for (auto v : ints) out->uints.push_back(static_cast<std::uint64_t>(v));
        return true;
      case ValueType::Half:
      case ValueType::Float:
      case ValueType::Double: {
        std::uint8_t code = 0;
        if (!Read(pos, &code)) return false;
        ++pos;
        if (code == 'i') {
          if (!CompressedInts(&pos, n, 4, &ints)) return false;
          for (auto v : ints) out->reals.push_back(static_cast<double>(v));
          return true;
        }
        if (code == 't') {
          std::uint32_t lut_count = 0;
          if (!Read(pos, &lut_count)) return false;
          pos += 4;
          Value lut;
          lut.type = out->type;
          std::uint64_t end = 0;
          if (!ReadElements(pos, lut_count, &lut, &end)) return false;
          pos = end;
          if (!CompressedInts(&pos, n, 4, &ints)) return false;
          for (auto idx : ints) {
            if (idx < 0 || static_cast<std::uint64_t>(idx) >= lut.reals.size()) return Fail("array lookup index out of range");
            out->reals.push_back(lut.reals[static_cast<std::size_t>(idx)]);
          }
          return true;
        }
        return Fail("unknown floating point array encoding");
      }
      default:
        return Fail(std::string("value type ") + ValueTypeName(out->type) + " cannot be compressed");
    }
  }

  bool DecodeDictionary(std::uint64_t* pos, Dictionary* d, int depth) {
    std::uint64_t count = 0;
    if (!Count(*pos, &count)) return false;
    std::uint64_t p = *pos + 8;
    for (std::uint64_t i = 0; i < count; ++i) {
      std::uint32_t key = 0;
      std::int64_t off = 0;
      if (!Read(p, &key) || !Read(p + 4, &off)) return false;
      const std::uint64_t at = p + 4 + static_cast<std::uint64_t>(off);
      std::uint64_t rep = 0;
      if (!U64(at, &rep)) return false;
      std::string k;
      if (!String(key, &k)) return false;
      Value v;
      if (!DecodeRep(rep, &v, depth + 1)) return false;
      d->keys.push_back(std::move(k));
      d->values.push_back(std::move(v));
      // Observed layout: the next entry follows the value representation (docs/usdc-crate.md).
      p = at + 8;
    }
    *pos = p;
    return true;
  }

  bool DecodeReference(std::uint64_t* pos, bool with_custom_data, Reference* r, int depth) {
    std::uint32_t asset = 0, prim = 0;
    // Payloads gained a layer offset in 0.8.0; before that a payload is only asset and prim path.
    const bool offset = with_custom_data || !version_less(doc_->version, CrateVersion{0, 8, 0});
    if (!Read(*pos, &asset) || !Read(*pos + 4, &prim)) return false;
    if (offset && (!Read(*pos + 8, &r->layer_offset.offset) || !Read(*pos + 16, &r->layer_offset.scale))) {
      return false;
    }
    if (!String(asset, &r->asset_path)) return false;
    if (prim < doc_->paths.size()) {
      r->prim_path = doc_->paths[prim];
    } else {
      return Fail("reference prim path index out of range");
    }
    *pos += offset ? 24 : 8;
    if (with_custom_data) {
      r->custom_data = std::make_shared<Dictionary>();
      if (!DecodeDictionary(pos, r->custom_data.get(), depth)) return false;
    }
    return true;
  }

  // Read one list of `count` items of the list op's core type.
  bool DecodeListItems(ValueType op_type, std::uint64_t* pos, Value* items, int depth) {
    std::uint64_t count = 0;
    if (!Count(*pos, &count)) return false;
    *pos += 8;
    const auto n = static_cast<std::size_t>(count);
    auto fixed = [&](ValueType elem) {
      items->type = elem;
      items->is_array = true;
      std::uint64_t end = 0;
      if (!ReadElements(*pos, n, items, &end)) return false;
      *pos = end;
      return true;
    };
    switch (op_type) {
      case ValueType::TokenListOp: return fixed(ValueType::Token);
      case ValueType::StringListOp: return fixed(ValueType::String);
      case ValueType::IntListOp: return fixed(ValueType::Int);
      case ValueType::UIntListOp: return fixed(ValueType::UInt);
      case ValueType::Int64ListOp: return fixed(ValueType::Int64);
      case ValueType::UInt64ListOp: return fixed(ValueType::UInt64);
      case ValueType::PathListOp: {
        items->type = ValueType::PathVector;
        if (!Check(*pos, count * 4)) return false;
        for (std::size_t i = 0; i < n; ++i) {
          std::uint32_t idx = 0;
          Read(*pos + 4 * i, &idx);
          std::string s;
          if (!PathAt(idx, &s)) return false;
          items->strings.push_back(std::move(s));
        }
        *pos += count * 4;
        return true;
      }
      case ValueType::ReferenceListOp:
      case ValueType::PayloadListOp: {
        items->type = op_type == ValueType::ReferenceListOp ? ValueType::ReferenceListOp : ValueType::Payload;
        for (std::size_t i = 0; i < n; ++i) {
          Reference r;
          if (!DecodeReference(pos, op_type == ValueType::ReferenceListOp, &r, depth)) return false;
          items->references.push_back(std::move(r));
        }
        return true;
      }
      case ValueType::UnregisteredValueListOp: {
        // Items are unregistered values; kept as a dictionary of values with empty keys.
        items->type = ValueType::UnregisteredValue;
        items->dictionary = std::make_shared<Dictionary>();
        for (std::size_t i = 0; i < n; ++i) {
          std::int64_t off = 0;
          if (!Read(*pos, &off)) return false;
          std::uint64_t rep = 0;
          if (!U64(*pos + static_cast<std::uint64_t>(off), &rep)) return false;
          Value v;
          if (!DecodeRep(rep, &v, depth + 1)) return false;
          items->dictionary->keys.emplace_back();
          items->dictionary->values.push_back(std::move(v));
          *pos += 8;
        }
        return true;
      }
      default:
        return Fail("not a list op type");
    }
  }

  bool DecodeListOp(std::uint64_t pos, Value* out, int depth) {
    auto op = std::make_shared<ListOp>();
    if (!Read(pos, &op->header)) return false;
    ++pos;
    struct Entry {
      std::uint8_t bit;
      Value* items;
    };
    // Order of lists on disk (16.3.10.25).
    const Entry order[] = {{ListOp::kHasExplicitItems, &op->explicit_items},
                           {ListOp::kHasAddedItems, &op->added_items},
                           {ListOp::kHasPrependedItems, &op->prepended_items},
                           {ListOp::kHasAppendedItems, &op->appended_items},
                           {ListOp::kHasDeletedItems, &op->deleted_items},
                           {ListOp::kHasOrderedItems, &op->ordered_items}};
    for (const Entry& e : order) {
      if (!(op->header & e.bit)) continue;
      if (!DecodeListItems(out->type, &pos, e.items, depth)) return false;
    }
    out->list_op = std::move(op);
    return true;
  }

  bool DecodeIndexVector(std::uint64_t pos, Value* out, int kind) {
    std::uint64_t count = 0;
    if (!Count(pos, &count) || !Check(pos + 8, count * (kind == 3 ? 8 : 4))) return false;
    for (std::uint64_t i = 0; i < count; ++i) {
      if (kind == 3) {
        double d;
        Read(pos + 8 + 8 * i, &d);
        out->reals.push_back(d);
        continue;
      }
      std::uint32_t idx = 0;
      Read(pos + 8 + 4 * i, &idx);
      std::string s;
      const bool ok = kind == 0 ? PathAt(idx, &s) : kind == 1 ? Token(idx, &s) : String(idx, &s);
      if (!ok) return false;
      out->strings.push_back(std::move(s));
    }
    return true;
  }

  bool DecodeAt(std::uint64_t pos, Value* out, int depth) {
    switch (out->type) {
      case ValueType::Dictionary:
        out->dictionary = std::make_shared<Dictionary>();
        return DecodeDictionary(&pos, out->dictionary.get(), depth);
      case ValueType::TokenListOp:
      case ValueType::StringListOp:
      case ValueType::PathListOp:
      case ValueType::ReferenceListOp:
      case ValueType::IntListOp:
      case ValueType::Int64ListOp:
      case ValueType::UIntListOp:
      case ValueType::UInt64ListOp:
      case ValueType::PayloadListOp:
      case ValueType::UnregisteredValueListOp:
        return DecodeListOp(pos, out, depth);
      case ValueType::PathVector: return DecodeIndexVector(pos, out, 0);
      case ValueType::TokenVector: return DecodeIndexVector(pos, out, 1);
      case ValueType::StringVector: return DecodeIndexVector(pos, out, 2);
      case ValueType::DoubleVector: return DecodeIndexVector(pos, out, 3);
      case ValueType::LayerOffsetVector: {
        std::uint64_t count = 0;
        if (!Count(pos, &count) || !Check(pos + 8, count * 16)) return false;
        for (std::uint64_t i = 0; i < count; ++i) {
          LayerOffset lo;
          Read(pos + 8 + 16 * i, &lo.offset);
          Read(pos + 16 + 16 * i, &lo.scale);
          out->layer_offsets.push_back(lo);
        }
        return true;
      }
      case ValueType::VariantSelectionMap:
      case ValueType::Relocates: {
        std::uint64_t count = 0;
        if (!Count(pos, &count) || !Check(pos + 8, count * 8)) return false;
        for (std::uint64_t i = 0; i < 2 * count; ++i) {
          std::uint32_t idx = 0;
          Read(pos + 8 + 4 * i, &idx);
          std::string s;
          const bool ok = out->type == ValueType::Relocates ? PathAt(idx, &s) : String(idx, &s);
          if (!ok) return false;
          out->strings.push_back(std::move(s));
        }
        return true;
      }
      case ValueType::Payload: {
        Reference r;
        if (!DecodeReference(&pos, false, &r, depth)) return false;
        out->references.push_back(std::move(r));
        return true;
      }
      case ValueType::TimeSamples: {
        // pos holds a relative offset to the times representation; a second relative offset
        // after that representation leads to the value representations (16.3.10.31).
        std::int64_t off = 0;
        if (!Read(pos, &off)) return false;
        std::uint64_t p = pos + static_cast<std::uint64_t>(off);
        std::uint64_t times_rep = 0;
        if (!U64(p, &times_rep)) return false;
        Value times;
        if (!DecodeRep(times_rep, &times, depth + 1)) return false;
        p += 8;
        std::int64_t off2 = 0;
        if (!Read(p, &off2)) return false;
        p += static_cast<std::uint64_t>(off2);
        std::uint64_t count = 0;
        if (!Count(p, &count) || !Check(p + 8, count * 8)) return false;
        if (count != times.reals.size()) return Fail("time sample count mismatch");
        auto ts = std::make_shared<TimeSamples>();
        ts->times = times.reals;
        for (std::uint64_t i = 0; i < count; ++i) {
          std::uint64_t rep = 0;
          U64(p + 8 + 8 * i, &rep);
          Value v;
          if (!DecodeRep(rep, &v, depth + 1)) return false;
          ts->values.push_back(std::move(v));
        }
        out->time_samples = std::move(ts);
        return true;
      }
      case ValueType::Value:
      case ValueType::UnregisteredValue: {
        std::uint64_t target = pos;
        if (out->type == ValueType::UnregisteredValue) {
          std::int64_t off = 0;
          if (!Read(pos, &off)) return false;
          target = pos + static_cast<std::uint64_t>(off);
        }
        std::uint64_t rep = 0;
        if (!U64(target, &rep)) return false;
        auto inner = std::make_shared<Value>();
        if (!DecodeRep(rep, inner.get(), depth + 1)) return false;
        out->inner = std::move(inner);
        return true;
      }
      case ValueType::Splines: {
        std::uint64_t nbytes = 0;
        if (!Count(pos, &nbytes) || !Check(pos + 8, nbytes)) return false;
        out->bytes.assign(data_ + pos + 8, data_ + pos + 8 + nbytes);
        std::uint64_t p = pos + 8 + nbytes;
        std::uint64_t ncustom = 0;
        if (!Count(p, &ncustom)) return false;
        p += 8;
        out->dictionary = std::make_shared<Dictionary>();
        for (std::uint64_t i = 0; i < ncustom; ++i) {
          double t = 0;
          if (!Read(p, &t)) return false;
          p += 8;
          Value d;
          d.type = ValueType::Dictionary;
          d.dictionary = std::make_shared<Dictionary>();
          if (!DecodeDictionary(&p, d.dictionary.get(), depth + 1)) return false;
          std::ostringstream key;
          key.precision(17);
          key << t;
          out->dictionary->keys.push_back(key.str());
          out->dictionary->values.push_back(std::move(d));
        }
        return true;
      }
      case ValueType::ValueBlock:
        return true;
      default:
        return ReadElements(pos, 1, out);
    }
  }

  const std::uint8_t* data_;
  std::size_t size_;
  ReadLimits limits_;
  CrateDocument* doc_;
  std::string* err_ = nullptr;
  std::map<std::string, Section> sections_;
  std::vector<std::uint32_t> strings_;
  std::vector<std::uint32_t> field_names_;
  std::vector<std::uint64_t> field_reps_;
  std::vector<std::uint32_t> field_sets_;
};

}  // namespace

const Value* Spec::FindField(const std::string& name) const noexcept {
  for (const auto& f : fields) {
    if (f.name == name) return &f.value;
  }
  return nullptr;
}

const Spec* CrateDocument::FindSpec(const std::string& path) const noexcept {
  for (const auto& s : specs) {
    if (s.path == path) return &s;
  }
  return nullptr;
}

bool LooksLikeCrate(const std::uint8_t* data, std::size_t size) noexcept {
  return data && size >= 8 && std::memcmp(data, "PXR-USDC", 8) == 0;
}

bool ReadCrate(const std::uint8_t* data, std::size_t size, CrateDocument* out, std::string* err_out,
               const ReadLimits& limits) {
  if (!out) {
    if (err_out) *err_out = "usdc: null output";
    return false;
  }
  *out = CrateDocument();
  std::string err;
  Reader reader(data, size, limits, out);
  bool ok = false;
  try {
    ok = reader.Run(&err);
  } catch (const std::bad_alloc&) {
    err = "usdc: out of memory while decoding";
  }
  if (!ok) {
    *out = CrateDocument();
    if (err_out) *err_out = err;
    return false;
  }
  return true;
}

bool ReadCrateFile(const std::string& path, CrateDocument* out, std::string* err_out, const ReadLimits& limits) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (err_out) *err_out = "usdc: cannot open " + path;
    return false;
  }
  std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return ReadCrate(bytes.data(), bytes.size(), out, err_out, limits);
}

std::string DumpCrateDocument(const CrateDocument& doc) {
  std::ostringstream os;
  os << "#usdc " << int(doc.version.major) << '.' << int(doc.version.minor) << '.' << int(doc.version.patch) << '\n';
  for (const auto& spec : doc.specs) {
    os << spec.path << " (" << SpecFormName(spec.form) << ")\n";
    for (const auto& f : spec.fields) os << "  " << f.name << " = " << FormatValue(f.value) << '\n';
  }
  return os.str();
}

}  // namespace freeusd::usdc

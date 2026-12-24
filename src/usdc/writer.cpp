/* SPDX-License-Identifier: MIT */
// Clean-room USDC (Crate) writer. Implements AOUSD Core Specification 1.0, section 16.3.

#include "freeusd/usdc/writer.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <unordered_map>
#include <unordered_set>

#include "compression.hpp"

namespace freeusd::usdc {

namespace {
constexpr std::size_t kMinCompressedArraySize = 16;
}  // namespace

namespace {

constexpr std::size_t kBootstrapSize = 88;  // identifier, version, TOC offset, zero padding

bool version_less(const CrateVersion& a, const CrateVersion& b) {
  if (a.major != b.major) return a.major < b.major;
  if (a.minor != b.minor) return a.minor < b.minor;
  return a.patch < b.patch;
}

void raise(CrateVersion* v, std::uint8_t minor) {
  if (version_less(*v, CrateVersion{0, minor, 0})) *v = CrateVersion{0, minor, 0};
}

void scan_version(const Value& v, CrateVersion* out);
bool PlainPayloadListOp(const Value& v);

void scan_dict(const Dictionary* d, CrateVersion* out) {
  if (!d) return;
  for (const auto& x : d->values) scan_version(x, out);
}

// An explicit payload list op of one payload without a layer offset: before 0.8.0 it is written
// as a plain payload value, which readers turn back into that list op.
bool PlainPayloadListOp(const Value& v) {
  if (v.type != ValueType::PayloadListOp || !v.list_op) return false;
  const ListOp& op = *v.list_op;
  if (op.header != (ListOp::kMakeExplicit | ListOp::kHasExplicitItems) || op.explicit_items.references.size() != 1) {
    return false;
  }
  // Old payload values always name a layer: an internal payload (no asset path) needs 0.8.0.
  const auto& r = op.explicit_items.references[0];
  return !r.asset_path.empty() && r.layer_offset.offset == 0 && r.layer_offset.scale == 1;
}

void scan_version(const Value& v, CrateVersion* out) {
  switch (v.type) {
    case ValueType::PayloadListOp:
      if (!PlainPayloadListOp(v)) raise(out, 8);
      break;
    case ValueType::Payload:
      for (const auto& r : v.references) {
        if (r.asset_path.empty() || r.layer_offset.offset != 0 || r.layer_offset.scale != 1) raise(out, 8);
      }
      break;
    case ValueType::TimeCode: raise(out, 9); break;
    case ValueType::PathExpression: raise(out, 10); break;
    case ValueType::Relocates: raise(out, 11); break;
    case ValueType::Splines: {
      const int sv = v.bytes.empty() ? 1 : (v.bytes[0] & 0x0F);
      raise(out, sv >= 3 ? 15 : sv == 2 ? 13 : 12);
      break;
    }
    default: break;
  }
  scan_dict(v.dictionary.get(), out);
  for (const auto& r : v.references) scan_dict(r.custom_data.get(), out);
  if (v.time_samples) {
    for (const auto& x : v.time_samples->values) scan_version(x, out);
  }
  if (v.inner) scan_version(*v.inner, out);
  if (v.list_op) {
    for (const Value* items : {&v.list_op->explicit_items, &v.list_op->added_items, &v.list_op->prepended_items,
                               &v.list_op->appended_items, &v.list_op->deleted_items, &v.list_op->ordered_items}) {
      scan_version(*items, out);
    }
  }
}

std::uint16_t double_to_half(double d) {
  // Round-to-nearest-even conversion to IEEE 754 binary16.
  float f = static_cast<float>(d);
  std::uint32_t x;
  std::memcpy(&x, &f, 4);
  const std::uint32_t sign = (x >> 16) & 0x8000;
  const int exp = static_cast<int>((x >> 23) & 0xFF) - 127 + 15;
  std::uint32_t mant = x & 0x7FFFFF;
  if (((x >> 23) & 0xFF) == 0xFF) return static_cast<std::uint16_t>(sign | 0x7C00 | (mant ? 0x200 : 0));
  if (exp >= 31) return static_cast<std::uint16_t>(sign | 0x7C00);
  if (exp <= 0) {
    if (exp < -10) return static_cast<std::uint16_t>(sign);
    mant |= 0x800000;
    const int shift = 14 - exp;
    std::uint32_t h = mant >> shift;
    const std::uint32_t rem = mant & ((1u << shift) - 1);
    const std::uint32_t half = 1u << (shift - 1);
    if (rem > half || (rem == half && (h & 1))) ++h;
    return static_cast<std::uint16_t>(sign | h);
  }
  std::uint32_t h = (static_cast<std::uint32_t>(exp) << 10) | (mant >> 13);
  const std::uint32_t rem = mant & 0x1FFF;
  if (rem > 0x1000 || (rem == 0x1000 && (h & 1))) ++h;
  return static_cast<std::uint16_t>(sign | h);
}

bool is_int8(double d) { return d >= -128 && d <= 127 && std::floor(d) == d && !(d == 0 && std::signbit(d)); }

// ---- path element parsing ---------------------------------------------------------------

struct Element {
  std::string token;
  bool property = false;
};

// Split an absolute path into elements: prim names, variant selections ("{set=sel}"),
// properties (".name"), and targets ("[path]").
bool split_path(const std::string& path, std::vector<Element>* out) {
  out->clear();
  if (path.empty() || path[0] != '/') return false;
  std::size_t i = 1;
  bool in_property = false;
  while (i < path.size()) {
    const char c = path[i];
    if (c == '/') {
      ++i;
      continue;
    }
    if (c == '{') {
      const std::size_t end = path.find('}', i);
      if (end == std::string::npos) return false;
      out->push_back({path.substr(i, end - i + 1), false});
      i = end + 1;
      continue;
    }
    if (c == '[') {
      int depth = 0;
      std::size_t j = i;
      for (; j < path.size(); ++j) {
        if (path[j] == '[') ++depth;
        if (path[j] == ']' && --depth == 0) break;
      }
      if (j == path.size()) return false;
      out->push_back({path.substr(i, j - i + 1), false});
      i = j + 1;
      continue;
    }
    if (c == '.') {
      in_property = true;
      ++i;
      continue;
    }
    std::size_t j = i;
    while (j < path.size() && path[j] != '/' && path[j] != '{' && path[j] != '[' && (in_property || path[j] != '.')) {
      ++j;
    }
    if (in_property) {
      // Property names may contain '.' only as the start of a relational attribute after a
      // target; stop at '[' handled above.
      out->push_back({path.substr(i, j - i), true});
      in_property = false;
    } else {
      out->push_back({path.substr(i, j - i), false});
    }
    i = j;
  }
  return true;
}

std::string join_child(const std::string& parent, const Element& e) {
  if (e.property) return parent + "." + e.token;
  if (!e.token.empty() && (e.token[0] == '{' || e.token[0] == '[')) return parent + e.token;
  if (parent == "/" || parent.back() == '}') return parent + e.token;
  return parent + "/" + e.token;
}

class Writer {
 public:
  Writer(const CrateDocument& doc, const WriteOptions& opts) : doc_(doc), opts_(opts) {}

  bool Run(std::vector<std::uint8_t>* out, std::string* err) {
    err_ = err;
    if (version_less(opts_.version, kMinWriteVersion) || version_less(CrateVersion{0, 15, 0}, opts_.version)) {
      return Bad("crate version " + std::to_string(opts_.version.major) + "." + std::to_string(opts_.version.minor) + "." +
                 std::to_string(opts_.version.patch) + " cannot be written (0.4.0 to 0.15.0)");
    }
    version_ = RequiredWriteVersion(doc_, opts_.version);
    Token(";-)");  // index 0 is reserved (element token indices must be non-zero)
    out_.assign(kBootstrapSize, 0);
    std::memcpy(out_.data(), "PXR-USDC", 8);
    out_[8] = version_.major;
    out_[9] = version_.minor;
    out_[10] = version_.patch;

    // Paths first so that values can reference them, then encode all field values.
    PathIndex("/");
    for (const auto& spec : doc_.specs) {
      if (PathIndex(spec.path) < 0) return Fail("invalid spec path '" + spec.path + "'");
    }
    for (const auto& spec : doc_.specs) {
      std::vector<std::uint32_t> set;
      for (const auto& f : spec.fields) {
        std::uint64_t rep = 0;
        if (!Encode(f.value, &rep)) return Fail("field '" + f.name + "' on " + spec.path + ": " + last_);
        set.push_back(FieldIndex(Token(f.name), rep));
      }
      spec_sets_.push_back(FieldSetIndex(set));
    }

    std::vector<std::pair<std::string, std::pair<std::uint64_t, std::uint64_t>>> toc;
    auto section = [&](const char* name, auto&& body) {
      Align(8);
      const std::uint64_t start = out_.size();
      body();
      toc.push_back({name, {start, out_.size() - start}});
    };
    // PATHS must be encoded before TOKENS is written (path elements add tokens).
    std::vector<std::uint8_t> paths_section = EncodePaths();
    section("TOKENS", [&] { WriteTokens(); });
    section("STRINGS", [&] {
      U64(strings_.size());
      for (auto t : strings_) U32(t);
    });
    section("FIELDS", [&] {
      U64(fields_.size());
      std::vector<std::int64_t> names;
      for (const auto& f : fields_) names.push_back(f.first);
      CompressedInts(names, 4);
      std::vector<std::uint8_t> reps(fields_.size() * 8);
      for (std::size_t i = 0; i < fields_.size(); ++i) std::memcpy(reps.data() + 8 * i, &fields_[i].second, 8);
      const auto c = detail::EncodeCrateBuffer(reps.data(), reps.size());
      U64(c.size());
      Bytes(c.data(), c.size());
    });
    section("FIELDSETS", [&] {
      U64(field_sets_flat_.size());
      std::vector<std::int64_t> v(field_sets_flat_.begin(), field_sets_flat_.end());
      CompressedInts(v, 4);
    });
    section("PATHS", [&] { Bytes(paths_section.data(), paths_section.size()); });
    section("SPECS", [&] {
      U64(doc_.specs.size());
      std::vector<std::int64_t> p, s, f;
      for (std::size_t i = 0; i < doc_.specs.size(); ++i) {
        p.push_back(PathIndex(doc_.specs[i].path));
        s.push_back(spec_sets_[i]);
        f.push_back(static_cast<std::int64_t>(doc_.specs[i].form));
      }
      CompressedInts(p, 4);
      CompressedInts(s, 4);
      CompressedInts(f, 4);
    });
    Align(8);
    const std::uint64_t toc_pos = out_.size();
    U64(toc.size());
    for (const auto& [name, range] : toc) {
      char buf[16] = {};
      std::memcpy(buf, name.data(), std::min<std::size_t>(name.size(), 15));
      Bytes(reinterpret_cast<const std::uint8_t*>(buf), 16);
      U64(range.first);
      U64(range.second);
    }
    std::memcpy(out_.data() + 16, &toc_pos, 8);
    *out = std::move(out_);
    return true;
  }

 private:
  bool Fail(const std::string& msg) {
    if (err_) *err_ = "usdc write: " + msg;
    return false;
  }
  bool Bad(const std::string& msg) {
    last_ = msg;
    return false;
  }

  // ---- raw output ----
  void Bytes(const void* p, std::size_t n) {
    const auto* b = static_cast<const std::uint8_t*>(p);
    out_.insert(out_.end(), b, b + n);
  }
  void U8(std::uint8_t v) { out_.push_back(v); }
  void U32(std::uint32_t v) { Bytes(&v, 4); }
  void U64(std::uint64_t v) { Bytes(&v, 8); }
  void I64(std::int64_t v) { Bytes(&v, 8); }
  void F64(double v) { Bytes(&v, 8); }
  void Align(std::size_t a) {
    while (out_.size() % a) out_.push_back(0);
  }
  void Patch64(std::uint64_t pos, std::uint64_t v) { std::memcpy(out_.data() + pos, &v, 8); }

  void CompressedInts(const std::vector<std::int64_t>& v, std::size_t width) {
    const auto enc = detail::EncodeIntegers(v, width);
    const auto c = detail::EncodeCrateBuffer(enc.data(), enc.size());
    U64(c.size());
    Bytes(c.data(), c.size());
  }

  // ---- tables ----
  std::uint32_t Token(const std::string& s) {
    auto it = token_index_.find(s);
    if (it != token_index_.end()) return it->second;
    const auto idx = static_cast<std::uint32_t>(tokens_.size());
    tokens_.push_back(s);
    token_index_.emplace(s, idx);
    return idx;
  }

  std::uint32_t StringIdx(const std::string& s) {
    const std::uint32_t t = Token(s);
    auto it = string_index_.find(t);
    if (it != string_index_.end()) return it->second;
    const auto idx = static_cast<std::uint32_t>(strings_.size());
    strings_.push_back(t);
    string_index_.emplace(t, idx);
    return idx;
  }

  // Index of a path, adding it and all its ancestors. Returns -1 for unparsable paths.
  std::int64_t PathIndex(const std::string& path) {
    auto it = path_index_.find(path);
    if (it != path_index_.end()) return it->second;
    if (path.empty()) {
      // The empty path gets an index but no entry in the path tree (as in production files).
      const auto idx = static_cast<std::int64_t>(path_order_.size());
      path_index_.emplace("", idx);
      path_order_.push_back("");
      return idx;
    }
    if (path == "/") {
      path_index_.emplace("/", 0);
      path_order_.push_back("/");
      children_["/"];
      return 0;
    }
    std::vector<Element> elems;
    if (!split_path(path, &elems) || elems.empty()) return -1;
    std::string cur = "/";
    for (const auto& e : elems) {
      const std::string next = join_child(cur, e);
      if (!path_index_.count(next)) {
        path_index_.emplace(next, static_cast<std::int64_t>(path_order_.size()));
        path_order_.push_back(next);
        children_[cur].push_back({next, e});
        children_[next];
      }
      cur = next;
    }
    // A path that only splits after normalization (e.g. "/A//B") is not canonical: refuse it.
    auto done = path_index_.find(path);
    return done == path_index_.end() ? -1 : done->second;
  }

  std::uint32_t FieldIndex(std::uint32_t name, std::uint64_t rep) {
    const auto key = std::make_pair(name, rep);
    auto it = field_index_.find(key);
    if (it != field_index_.end()) return it->second;
    const auto idx = static_cast<std::uint32_t>(fields_.size());
    fields_.push_back(key);
    field_index_.emplace(key, idx);
    return idx;
  }

  std::uint32_t FieldSetIndex(const std::vector<std::uint32_t>& set) {
    auto it = field_set_index_.find(set);
    if (it != field_set_index_.end()) return it->second;
    const auto idx = static_cast<std::uint32_t>(field_sets_flat_.size());
    field_sets_flat_.insert(field_sets_flat_.end(), set.begin(), set.end());
    field_sets_flat_.push_back(0xFFFFFFFFu);
    field_set_index_.emplace(set, idx);
    return idx;
  }

  void WriteTokens() {
    std::vector<std::uint8_t> raw;
    for (const auto& t : tokens_) {
      raw.insert(raw.end(), t.begin(), t.end());
      raw.push_back(0);
    }
    const auto c = detail::EncodeCrateBuffer(raw.data(), raw.size());
    U64(tokens_.size());
    U64(raw.size());
    U64(c.size());
    Bytes(c.data(), c.size());
  }

  std::vector<std::uint8_t> EncodePaths() {
    // Depth-first order: node, its subtree, then its next sibling.
    std::vector<std::int64_t> pidx, elem, jump;
    struct Frame {
      const std::vector<std::pair<std::string, Element>>* siblings;
      std::size_t next;
    };
    // Root first.
    pidx.push_back(0);
    elem.push_back(0);
    jump.push_back(children_["/"].empty() ? -2 : -1);
    std::vector<Frame> stack;
    if (!children_["/"].empty()) stack.push_back({&children_["/"], 0});
    std::vector<std::size_t> pending;  // entry index awaiting its sibling offset, per stack level
    pending.push_back(SIZE_MAX);
    while (!stack.empty()) {
      Frame& fr = stack.back();
      if (fr.next >= fr.siblings->size()) {
        stack.pop_back();
        pending.pop_back();
        continue;
      }
      const auto& [path, e] = (*fr.siblings)[fr.next++];
      const bool has_sibling = fr.next < fr.siblings->size();
      const std::size_t me = pidx.size();
      if (pending.back() != SIZE_MAX) {
        jump[pending.back()] = static_cast<std::int64_t>(me - pending.back());
        pending.back() = SIZE_MAX;
      }
      pidx.push_back(path_index_.at(path));
      const std::uint32_t t = Token(e.token);
      elem.push_back(e.property ? -static_cast<std::int64_t>(t) : static_cast<std::int64_t>(t));
      const auto& kids = children_.at(path);
      if (!kids.empty() && has_sibling) {
        jump.push_back(0);  // patched with the sibling offset once the subtree is emitted
        pending.back() = me;
      } else if (!kids.empty()) {
        jump.push_back(-1);
      } else if (has_sibling) {
        jump.push_back(0);
      } else {
        jump.push_back(-2);
      }
      if (!kids.empty()) {
        stack.push_back({&kids, 0});
        pending.push_back(SIZE_MAX);
      }
    }
    std::vector<std::uint8_t> sec;
    std::swap(sec, out_);
    U64(path_order_.size());
    U64(pidx.size());
    CompressedInts(pidx, 4);
    CompressedInts(elem, 4);
    CompressedInts(jump, 4);
    std::swap(sec, out_);
    return sec;
  }

  // ---- values ----
  static std::uint64_t Rep(ValueType t, std::uint64_t payload, bool array, bool inlined, bool compressed) {
    std::uint64_t r = payload & ((1ull << 48) - 1);
    r |= static_cast<std::uint64_t>(t) << 48;
    if (array) r |= 1ull << 63;
    if (inlined) r |= 1ull << 62;
    if (compressed) r |= 1ull << 61;
    return r;
  }

  std::size_t ElementWidth(ValueType t) const {
    switch (t) {
      case ValueType::Bool:
      case ValueType::UChar: return 1;
      case ValueType::Half:
      case ValueType::Quath:
      case ValueType::Vec2h:
      case ValueType::Vec3h:
      case ValueType::Vec4h: return 2;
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
      case ValueType::Variability: return 4;
      default: return 8;
    }
  }

  bool CheckCounts(const Value& v) {
    const StorageKind sk = ValueTypeStorage(v.type);
    const std::size_t comps = ValueTypeComponentCount(v.type) ? ValueTypeComponentCount(v.type) : 1;
    const std::size_t n = sk == StorageKind::Int      ? v.ints.size()
                          : sk == StorageKind::UInt64 ? v.uints.size()
                          : sk == StorageKind::Real   ? v.reals.size()
                                                      : v.strings.size();
    if (n % comps) return Bad("component count is not a multiple of the type's dimension");
    if (!v.is_array && n != comps) return Bad("scalar value has the wrong number of components");
    return true;
  }

  // Write `count` elements of fixed-size type t starting at element `first`.
  bool WriteElements(const Value& v, std::size_t first, std::size_t count) {
    const ValueType t = v.type;
    const StorageKind sk = ValueTypeStorage(t);
    const std::size_t comps = ValueTypeComponentCount(t) ? ValueTypeComponentCount(t) : 1;
    const std::size_t w = ElementWidth(t);
    for (std::size_t k = first * comps; k < (first + count) * comps; ++k) {
      switch (sk) {
        case StorageKind::Int: {
          const std::int64_t x = v.ints[k];
          if (w == 1) U8(static_cast<std::uint8_t>(x));
          else if (w == 4) U32(static_cast<std::uint32_t>(x));
          else I64(x);
          break;
        }
        case StorageKind::UInt64: U64(v.uints[k]); break;
        case StorageKind::Real:
          if (w == 2) {
            const std::uint16_t h = double_to_half(v.reals[k]);
            Bytes(&h, 2);
          } else if (w == 4) {
            const float f = static_cast<float>(v.reals[k]);
            Bytes(&f, 4);
          } else {
            F64(v.reals[k]);
          }
          break;
        case StorageKind::String:
          U32(t == ValueType::Token ? Token(v.strings[k]) : StringIdx(v.strings[k]));
          break;
        default:
          return Bad(std::string("type ") + ValueTypeName(t) + " has no element layout");
      }
    }
    return true;
  }

  bool TryInline(const Value& v, std::uint32_t* bits) {
    const ValueType t = v.type;
    switch (t) {
      case ValueType::Bool: *bits = v.ints[0] ? 1 : 0; return true;
      case ValueType::UChar: *bits = static_cast<std::uint8_t>(v.ints[0]); return true;
      case ValueType::Int:
      case ValueType::UInt:
      case ValueType::Specifier:
      case ValueType::Permission:
      case ValueType::Variability: *bits = static_cast<std::uint32_t>(v.ints[0]); return true;
      case ValueType::Int64:
        if (v.ints[0] < INT32_MIN || v.ints[0] > INT32_MAX) return false;
        *bits = static_cast<std::uint32_t>(static_cast<std::int32_t>(v.ints[0]));
        return true;
      case ValueType::UInt64:
        if (v.uints[0] > UINT32_MAX) return false;
        *bits = static_cast<std::uint32_t>(v.uints[0]);
        return true;
      case ValueType::Half: *bits = double_to_half(v.reals[0]); return true;
      case ValueType::Float: {
        const float f = static_cast<float>(v.reals[0]);
        std::memcpy(bits, &f, 4);
        return true;
      }
      case ValueType::Double: {
        const float f = static_cast<float>(v.reals[0]);
        if (static_cast<double>(f) != v.reals[0] && !std::isnan(v.reals[0])) return false;
        std::memcpy(bits, &f, 4);
        return true;
      }
      case ValueType::String: *bits = StringIdx(v.strings[0]); return true;
      case ValueType::Token:
      case ValueType::Asset: *bits = Token(v.strings[0]); return true;
      case ValueType::PathExpression: return false;  // observed: stored at an offset as a string index
      case ValueType::Vec2h:
        *bits = static_cast<std::uint32_t>(double_to_half(v.reals[0])) |
                (static_cast<std::uint32_t>(double_to_half(v.reals[1])) << 16);
        return true;
      case ValueType::Matrix2d:
      case ValueType::Matrix3d:
      case ValueType::Matrix4d: {
        const std::size_t n = t == ValueType::Matrix2d ? 2 : t == ValueType::Matrix3d ? 3 : 4;
        *bits = 0;
        for (std::size_t r = 0; r < n; ++r) {
          for (std::size_t c = 0; c < n; ++c) {
            const double x = v.reals[r * n + c];
            if (r != c && x != 0) return false;
            if (r == c) {
              if (!is_int8(x)) return false;
              *bits |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(static_cast<std::int8_t>(x))) << (8 * r);
            }
          }
        }
        return true;
      }
      default:
        break;
    }
    const StorageKind sk = ValueTypeStorage(t);
    const std::size_t comps = ValueTypeComponentCount(t);
    const bool is_vec = t >= ValueType::Vec2d && t <= ValueType::Vec4i;
    if (!is_vec) return false;
    *bits = 0;
    for (std::size_t k = 0; k < comps; ++k) {
      const double x = sk == StorageKind::Real ? v.reals[k] : static_cast<double>(v.ints[k]);
      if (!is_int8(x)) return false;
      *bits |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(static_cast<std::int8_t>(x))) << (8 * k);
    }
    return true;
  }

  bool EncodeArray(const Value& v, std::uint64_t* rep) {
    const ValueType t = v.type;
    const StorageKind sk = ValueTypeStorage(t);
    if (sk == StorageKind::Composite || sk == StorageKind::None) {
      return Bad(std::string("type ") + ValueTypeName(t) + " cannot be an array");
    }
    const std::size_t n = v.ElementCount();
    if (n == 0) {
      *rep = Rep(t, 0, true, false, false);
      return true;
    }
    Align(8);
    const std::uint64_t pos = out_.size();
    if (version_less(version_, CrateVersion{0, 7, 0})) {
      // Before 0.7.0 sizes are 32 bit; before 0.5.0 a rank of 1 precedes them.
      if (n > UINT32_MAX) return Bad("array too large for crate versions before 0.7.0");
      if (version_less(version_, CrateVersion{0, 5, 0})) U32(1);
      U32(static_cast<std::uint32_t>(n));
    } else {
      U64(n);
    }
    const std::size_t w = ElementWidth(t);
    // Readers treat arrays of fewer than 16 elements as uncompressed whatever the flag says
    // (OpenUSD does), so only larger arrays are compressed.
    (void)w;
    const bool big = n >= kMinCompressedArraySize;
    const bool ints_ok = !version_less(version_, CrateVersion{0, 5, 0});
    const bool reals_ok = !version_less(version_, CrateVersion{0, 6, 0});
    if (opts_.compress_arrays && big && ints_ok) {
      if (t == ValueType::Int || t == ValueType::UInt) {
        CompressedInts(v.ints, 4);
        *rep = Rep(t, pos, true, false, true);
        return true;
      }
      if (t == ValueType::Int64) {
        CompressedInts(v.ints, 8);
        *rep = Rep(t, pos, true, false, true);
        return true;
      }
      if (t == ValueType::UInt64) {
        std::vector<std::int64_t> x(v.uints.begin(), v.uints.end());
        CompressedInts(x, 8);
        *rep = Rep(t, pos, true, false, true);
        return true;
      }
      if (reals_ok && (t == ValueType::Half || t == ValueType::Float || t == ValueType::Double)) {
        bool integral = true;
        for (double d : v.reals) {
          if (!(std::floor(d) == d && d >= INT32_MIN && d <= INT32_MAX) || (d == 0 && std::signbit(d))) {
            integral = false;
            break;
          }
        }
        if (integral) {
          U8('i');
          std::vector<std::int64_t> x;
          for (double d : v.reals) x.push_back(static_cast<std::int64_t>(d));
          CompressedInts(x, 4);
          *rep = Rep(t, pos, true, false, true);
          return true;
        }
        // Lookup table when there are few distinct values.
        std::vector<double> lut;
        std::unordered_map<std::uint64_t, std::int64_t> where;
        std::vector<std::int64_t> idx;
        for (double d : v.reals) {
          std::uint64_t key;
          std::memcpy(&key, &d, 8);
          auto it = where.find(key);
          if (it == where.end()) {
            it = where.emplace(key, static_cast<std::int64_t>(lut.size())).first;
            lut.push_back(d);
            if (lut.size() > n / 4) break;
          }
          idx.push_back(it->second);
        }
        if (lut.size() <= n / 4) {
          U8('t');
          U32(static_cast<std::uint32_t>(lut.size()));
          Value lv;
          lv.type = t;
          lv.is_array = true;
          lv.reals = lut;
          if (!WriteElements(lv, 0, lut.size())) return false;
          CompressedInts(idx, 4);
          *rep = Rep(t, pos, true, false, true);
          return true;
        }
      }
    }
    if (!WriteElements(v, 0, n)) return false;
    *rep = Rep(t, pos, true, false, false);
    return true;
  }

  bool WriteDictionary(const Dictionary* d) {
    const std::size_t n = d ? d->keys.size() : 0;
    U64(n);
    for (std::size_t i = 0; i < n; ++i) {
      U32(StringIdx(d->keys[i]));
      const std::uint64_t off_pos = out_.size();
      I64(0);
      std::uint64_t rep = 0;
      if (!Encode(d->values[i], &rep)) return false;
      const std::uint64_t rep_pos = out_.size();
      U64(rep);
      Patch64(off_pos, rep_pos - off_pos);
    }
    return true;
  }

  bool WriteReference(const Reference& r, bool with_custom_data) {
    U32(StringIdx(r.asset_path));
    const std::int64_t p = PathIndex(r.prim_path);
    if (p < 0) return Bad("invalid reference prim path '" + r.prim_path + "'");
    U32(static_cast<std::uint32_t>(p));
    // Payloads only carry a layer offset from 0.8.0 on.
    if (!with_custom_data && version_less(version_, CrateVersion{0, 8, 0})) return true;
    F64(r.layer_offset.offset);
    F64(r.layer_offset.scale);
    if (with_custom_data) return WriteDictionary(r.custom_data.get());
    return true;
  }

  bool WriteListItems(ValueType op, const Value& items, const std::vector<std::uint64_t>* unreg_reps) {
    switch (op) {
      case ValueType::TokenListOp:
      case ValueType::StringListOp:
      case ValueType::PathListOp:
        U64(items.strings.size());
        for (const auto& s : items.strings) {
          if (op == ValueType::TokenListOp) {
            U32(Token(s));
          } else if (op == ValueType::StringListOp) {
            U32(StringIdx(s));
          } else {
            const std::int64_t p = PathIndex(s);
            if (p < 0) return Bad("invalid path '" + s + "'");
            U32(static_cast<std::uint32_t>(p));
          }
        }
        return true;
      case ValueType::IntListOp:
      case ValueType::UIntListOp:
        U64(items.ints.size());
        for (auto x : items.ints) U32(static_cast<std::uint32_t>(x));
        return true;
      case ValueType::Int64ListOp:
        U64(items.ints.size());
        for (auto x : items.ints) I64(x);
        return true;
      case ValueType::UInt64ListOp:
        U64(items.uints.size());
        for (auto x : items.uints) U64(x);
        return true;
      case ValueType::ReferenceListOp:
      case ValueType::PayloadListOp:
        U64(items.references.size());
        for (const auto& r : items.references) {
          if (!WriteReference(r, op == ValueType::ReferenceListOp)) return false;
        }
        return true;
      case ValueType::UnregisteredValueListOp: {
        U64(unreg_reps->size());
        for (std::uint64_t rep_pos : *unreg_reps) {
          const std::uint64_t here = out_.size();
          I64(static_cast<std::int64_t>(rep_pos) - static_cast<std::int64_t>(here));
        }
        return true;
      }
      default:
        return Bad("not a list op");
    }
  }

  bool EncodeListOp(const Value& v, std::uint64_t* rep) {
    if (!v.list_op) return Bad("list op value without list");
    const ListOp& op = *v.list_op;
    const std::pair<std::uint8_t, const Value*> lists[] = {{ListOp::kHasExplicitItems, &op.explicit_items},
                                                           {ListOp::kHasAddedItems, &op.added_items},
                                                           {ListOp::kHasPrependedItems, &op.prepended_items},
                                                           {ListOp::kHasAppendedItems, &op.appended_items},
                                                           {ListOp::kHasDeletedItems, &op.deleted_items},
                                                           {ListOp::kHasOrderedItems, &op.ordered_items}};
    // Unregistered value items are stored as offsets to representations written beforehand.
    std::vector<std::vector<std::uint64_t>> unreg(6);
    if (v.type == ValueType::UnregisteredValueListOp) {
      for (std::size_t i = 0; i < 6; ++i) {
        if (!(op.header & lists[i].first) || !lists[i].second->dictionary) continue;
        for (const auto& item : lists[i].second->dictionary->values) {
          std::uint64_t r = 0;
          if (!Encode(item, &r)) return false;
          Align(8);
          unreg[i].push_back(out_.size());
          U64(r);
        }
      }
    }
    Align(8);
    const std::uint64_t pos = out_.size();
    U8(op.header);
    for (std::size_t i = 0; i < 6; ++i) {
      if (!(op.header & lists[i].first)) continue;
      if (!WriteListItems(v.type, *lists[i].second, &unreg[i])) return false;
    }
    *rep = Rep(v.type, pos, false, false, false);
    return true;
  }

  bool Encode(const Value& v, std::uint64_t* rep) {
    if (v.type == ValueType::Invalid || static_cast<std::uint8_t>(v.type) > kMaxValueTypeId) {
      return Bad("invalid value type");
    }
    const StorageKind sk = ValueTypeStorage(v.type);
    if (sk != StorageKind::Composite && sk != StorageKind::None) {
      if (!CheckCounts(v)) return false;
      if (v.is_array) return EncodeArray(v, rep);
      std::uint32_t bits = 0;
      if (TryInline(v, &bits)) {
        *rep = Rep(v.type, bits, false, true, false);
        return true;
      }
      Align(8);
      const std::uint64_t pos = out_.size();
      if (!WriteElements(v, 0, 1)) return false;
      *rep = Rep(v.type, pos, false, false, false);
      return true;
    }
    if (version_less(version_, CrateVersion{0, 8, 0}) && PlainPayloadListOp(v)) {
      Value p;
      p.type = ValueType::Payload;
      p.references = v.list_op->explicit_items.references;
      return Encode(p, rep);
    }
    switch (v.type) {
      case ValueType::ValueBlock:
        *rep = Rep(v.type, 0, false, true, false);
        return true;
      case ValueType::Dictionary: {
        if (!v.dictionary || v.dictionary->keys.empty()) {
          *rep = Rep(v.type, 0, false, true, false);
          return true;
        }
        Align(8);
        const std::uint64_t pos = out_.size();
        if (!WriteDictionary(v.dictionary.get())) return false;
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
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
        return EncodeListOp(v, rep);
      case ValueType::PathVector:
      case ValueType::TokenVector:
      case ValueType::StringVector: {
        Align(8);
        const std::uint64_t pos = out_.size();
        U64(v.strings.size());
        for (const auto& s : v.strings) {
          if (v.type == ValueType::PathVector) {
            const std::int64_t p = PathIndex(s);
            if (p < 0) return Bad("invalid path '" + s + "'");
            U32(static_cast<std::uint32_t>(p));
          } else {
            U32(v.type == ValueType::TokenVector ? Token(s) : StringIdx(s));
          }
        }
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::DoubleVector: {
        Align(8);
        const std::uint64_t pos = out_.size();
        U64(v.reals.size());
        for (double d : v.reals) F64(d);
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::LayerOffsetVector: {
        Align(8);
        const std::uint64_t pos = out_.size();
        U64(v.layer_offsets.size());
        for (const auto& lo : v.layer_offsets) {
          F64(lo.offset);
          F64(lo.scale);
        }
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::VariantSelectionMap:
      case ValueType::Relocates: {
        if (v.strings.size() % 2) return Bad("map value needs key/value pairs");
        Align(8);
        const std::uint64_t pos = out_.size();
        U64(v.strings.size() / 2);
        for (const auto& s : v.strings) {
          if (v.type == ValueType::Relocates) {
            const std::int64_t p = PathIndex(s);
            if (p < 0) return Bad("invalid path '" + s + "'");
            U32(static_cast<std::uint32_t>(p));
          } else {
            U32(StringIdx(s));
          }
        }
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::Payload: {
        if (v.references.size() != 1) return Bad("payload value needs exactly one reference");
        Align(8);
        const std::uint64_t pos = out_.size();
        if (!WriteReference(v.references[0], false)) return false;
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::TimeSamples: {
        if (!v.time_samples || v.time_samples->times.size() != v.time_samples->values.size()) {
          return Bad("time samples need matching times and values");
        }
        Value times;
        times.type = ValueType::DoubleVector;
        times.reals = v.time_samples->times;
        std::uint64_t times_rep = 0;
        if (!Encode(times, &times_rep)) return false;
        std::vector<std::uint64_t> reps;
        for (const auto& x : v.time_samples->values) {
          std::uint64_t r = 0;
          if (!Encode(x, &r)) return false;
          reps.push_back(r);
        }
        Align(8);
        const std::uint64_t pos = out_.size();
        I64(8);  // times representation follows
        U64(times_rep);
        I64(8);  // values follow
        U64(reps.size());
        for (auto r : reps) U64(r);
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::Value:
      case ValueType::UnregisteredValue: {
        if (!v.inner) return Bad("indirect value without target");
        std::uint64_t inner = 0;
        if (!Encode(*v.inner, &inner)) return false;
        Align(8);
        const std::uint64_t pos = out_.size();
        if (v.type == ValueType::UnregisteredValue) I64(8);
        U64(inner);
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      case ValueType::Splines: {
        Align(8);
        const std::uint64_t pos = out_.size();
        U64(v.bytes.size());
        Bytes(v.bytes.data(), v.bytes.size());
        const std::size_t n = v.dictionary ? v.dictionary->keys.size() : 0;
        U64(n);
        for (std::size_t i = 0; i < n; ++i) {
          F64(std::stod(v.dictionary->keys[i]));
          const Value& d = v.dictionary->values[i];
          if (!WriteDictionary(d.dictionary.get())) return false;
        }
        *rep = Rep(v.type, pos, false, false, false);
        return true;
      }
      default:
        return Bad(std::string("cannot encode ") + ValueTypeName(v.type));
    }
  }

  const CrateDocument& doc_;
  WriteOptions opts_;
  std::string* err_ = nullptr;
  std::string last_;
  CrateVersion version_;
  std::vector<std::uint8_t> out_;
  std::vector<std::string> tokens_;
  std::unordered_map<std::string, std::uint32_t> token_index_;
  std::vector<std::uint32_t> strings_;
  std::unordered_map<std::uint32_t, std::uint32_t> string_index_;
  std::unordered_map<std::string, std::int64_t> path_index_;
  std::vector<std::string> path_order_;
  std::unordered_map<std::string, std::vector<std::pair<std::string, Element>>> children_;
  std::vector<std::pair<std::uint32_t, std::uint64_t>> fields_;
  std::map<std::pair<std::uint32_t, std::uint64_t>, std::uint32_t> field_index_;
  std::vector<std::uint32_t> field_sets_flat_;
  std::map<std::vector<std::uint32_t>, std::uint32_t> field_set_index_;
  std::vector<std::uint32_t> spec_sets_;
};

}  // namespace

CrateVersion RequiredWriteVersion(const CrateDocument& doc, CrateVersion floor) {
  CrateVersion v = version_less(floor, kMinWriteVersion) ? kMinWriteVersion : floor;
  for (const auto& spec : doc.specs) {
    for (const auto& f : spec.fields) scan_version(f.value, &v);
  }
  return v;
}

bool ParseCrateVersion(const std::string& text, CrateVersion* out) {
  unsigned v[3] = {0, 0, 0};
  int part = 0;
  bool digit = false;
  for (char c : text) {
    if (c >= '0' && c <= '9') {
      v[part] = v[part] * 10 + static_cast<unsigned>(c - '0');
      if (v[part] > 255) return false;
      digit = true;
    } else if (c == '.' && digit && part < 2) {
      ++part;
      digit = false;
    } else {
      return false;
    }
  }
  if (!digit || part < 1) return false;
  *out = CrateVersion{static_cast<std::uint8_t>(v[0]), static_cast<std::uint8_t>(v[1]), static_cast<std::uint8_t>(v[2])};
  return true;
}

bool WriteCrate(const CrateDocument& doc, std::vector<std::uint8_t>* out, std::string* err_out,
                const WriteOptions& options) {
  if (!out) {
    if (err_out) *err_out = "usdc write: null output";
    return false;
  }
  Writer w(doc, options);
  return w.Run(out, err_out);
}

bool WriteCrateFile(const CrateDocument& doc, const std::string& path, std::string* err_out,
                    const WriteOptions& options) {
  std::vector<std::uint8_t> bytes;
  if (!WriteCrate(doc, &bytes, err_out, options)) return false;
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) {
    if (err_out) *err_out = "usdc write: cannot open " + path;
    return false;
  }
  f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  if (!f) {
    if (err_out) *err_out = "usdc write: write failed for " + path;
    return false;
  }
  return true;
}

}  // namespace freeusd::usdc

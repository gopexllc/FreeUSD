/* SPDX-License-Identifier: MIT */
// USDA text to a layer document (clean-room; written from the USDA grammar in AOUSD Core
// Specification 1.0 section 16.2, the field tables in section 7.6, and observed behavior of
// files, never from another implementation's source).

#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/spline.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

namespace freeusd::usdc {

namespace {

// ---- untyped literal tree --------------------------------------------------------------------

struct Raw {
  enum Kind { Number, Ident, String, Asset, Path, Tuple, List } kind = Number;
  std::string text;
  std::vector<Raw> items;
  std::size_t pos = 0;
};

// ---- type names ----------------------------------------------------------------------------

struct TypeInfo {
  ValueType type = ValueType::Invalid;
  bool opaque = false;
};

const std::unordered_map<std::string, TypeInfo>& TypeTable() {
  static const std::unordered_map<std::string, TypeInfo> table = [] {
    std::unordered_map<std::string, TypeInfo> t;
    auto add = [&](const char* n, ValueType v) { t[n] = TypeInfo{v, false}; };
    add("bool", ValueType::Bool);
    add("uchar", ValueType::UChar);
    add("int", ValueType::Int);
    add("uint", ValueType::UInt);
    add("int64", ValueType::Int64);
    add("uint64", ValueType::UInt64);
    add("half", ValueType::Half);
    add("float", ValueType::Float);
    add("double", ValueType::Double);
    add("timecode", ValueType::TimeCode);
    add("string", ValueType::String);
    add("token", ValueType::Token);
    add("asset", ValueType::Asset);
    add("pathExpression", ValueType::PathExpression);
    add("matrix2d", ValueType::Matrix2d);
    add("matrix3d", ValueType::Matrix3d);
    add("matrix4d", ValueType::Matrix4d);
    add("frame4d", ValueType::Matrix4d);
    add("quatd", ValueType::Quatd);
    add("quatf", ValueType::Quatf);
    add("quath", ValueType::Quath);
    const char* sfx[] = {"d", "f", "h"};
    const ValueType v2[] = {ValueType::Vec2d, ValueType::Vec2f, ValueType::Vec2h};
    const ValueType v3[] = {ValueType::Vec3d, ValueType::Vec3f, ValueType::Vec3h};
    const ValueType v4[] = {ValueType::Vec4d, ValueType::Vec4f, ValueType::Vec4h};
    const char* base[] = {"double", "float", "half"};
    for (int i = 0; i < 3; ++i) {
      t[std::string(base[i]) + "2"] = {v2[i], false};
      t[std::string(base[i]) + "3"] = {v3[i], false};
      t[std::string(base[i]) + "4"] = {v4[i], false};
      for (const char* role : {"point3", "normal3", "vector3", "color3", "texCoord3"}) {
        t[std::string(role) + sfx[i]] = {v3[i], false};
      }
      t[std::string("color4") + sfx[i]] = {v4[i], false};
      t[std::string("texCoord2") + sfx[i]] = {v2[i], false};
    }
    add("int2", ValueType::Vec2i);
    add("int3", ValueType::Vec3i);
    add("int4", ValueType::Vec4i);
    t["dictionary"] = {ValueType::Dictionary, false};
    t["opaque"] = {ValueType::Invalid, true};
    t["group"] = {ValueType::Invalid, true};
    return t;
  }();
  return table;
}

// ---- metadata field table (spec 7.6 plus fields observed in production files) --------------

enum class Owner { Layer, Prim, Attribute, Relationship, Any };

struct FieldInfo {
  ValueType type;
  bool is_array = false;
};

const std::unordered_map<std::string, FieldInfo>& FieldTable() {
  static const std::unordered_map<std::string, FieldInfo> table = {
      // layer
      {"defaultPrim", {ValueType::Token}},
      {"startTimeCode", {ValueType::Double}},
      {"endTimeCode", {ValueType::Double}},
      {"startFrame", {ValueType::Double}},
      {"endFrame", {ValueType::Double}},
      {"timeCodesPerSecond", {ValueType::Double}},
      {"framesPerSecond", {ValueType::Double}},
      {"framePrecision", {ValueType::Int}},
      {"metersPerUnit", {ValueType::Double}},
      {"kilogramsPerUnit", {ValueType::Double}},
      {"upAxis", {ValueType::Token}},
      {"customLayerData", {ValueType::Dictionary}},
      {"expressionVariables", {ValueType::Dictionary}},
      {"fallbackPrimTypes", {ValueType::Dictionary}},
      {"colorConfiguration", {ValueType::Asset}},
      {"colorManagementSystem", {ValueType::Token}},
      {"owner", {ValueType::String}},
      {"sessionOwner", {ValueType::String}},
      {"renderSettingsPrimPath", {ValueType::String}},
      {"hasOwnedSubLayers", {ValueType::Bool}},
      // shared
      {"documentation", {ValueType::String}},
      {"comment", {ValueType::String}},
      {"customData", {ValueType::Dictionary}},
      {"assetInfo", {ValueType::Dictionary}},
      {"displayName", {ValueType::String}},
      {"displayGroup", {ValueType::String}},
      {"hidden", {ValueType::Bool}},
      {"prefix", {ValueType::String}},
      {"suffix", {ValueType::String}},
      {"symmetricPeer", {ValueType::String}},
      {"symmetryFunction", {ValueType::Token}},
      {"symmetryArguments", {ValueType::Dictionary}},
      {"uiHints", {ValueType::Dictionary}},
      {"sdrMetadata", {ValueType::Dictionary}},
      {"permission", {ValueType::Permission}},
      // prim
      {"active", {ValueType::Bool}},
      {"instanceable", {ValueType::Bool}},
      {"kind", {ValueType::Token}},
      {"apiSchemas", {ValueType::TokenListOp}},
      {"clipSets", {ValueType::StringListOp}},
      {"clips", {ValueType::Dictionary}},
      {"inactiveIds", {ValueType::Int64ListOp}},
      {"displayGroupOrder", {ValueType::String, true}},
      {"payloadAssetDependencies", {ValueType::Asset, true}},
      {"prefixSubstitutions", {ValueType::Dictionary}},
      {"suffixSubstitutions", {ValueType::Dictionary}},
      // attribute
      {"allowedTokens", {ValueType::Token, true}},
      {"colorSpace", {ValueType::Token}},
      {"connectability", {ValueType::Token}},
      {"interpolation", {ValueType::Token}},
      {"elementSize", {ValueType::Int}},
      {"renderType", {ValueType::Token}},
      {"arraySizeConstraint", {ValueType::Int64}},
      {"unauthoredValuesIndex", {ValueType::Int}},
      {"weight", {ValueType::Float}},
      {"limits", {ValueType::Dictionary}},
      {"constraintTargetIdentifier", {ValueType::Token}},
      {"outputName", {ValueType::Token}},
      // relationship
      {"bindMaterialAs", {ValueType::Token}},
      {"noLoadHint", {ValueType::Bool}},
  };
  return table;
}

bool IsListOpType(ValueType t) {
  switch (t) {
    case ValueType::TokenListOp:
    case ValueType::StringListOp:
    case ValueType::PathListOp:
    case ValueType::ReferenceListOp:
    case ValueType::IntListOp:
    case ValueType::Int64ListOp:
    case ValueType::UIntListOp:
    case ValueType::UInt64ListOp:
    case ValueType::PayloadListOp:
      return true;
    default:
      return false;
  }
}

// ---- precision -----------------------------------------------------------------------------

// Round to the nearest IEEE half value (ties to even), returned as a double.
double RoundHalf(double d) {
  if (std::isnan(d) || std::isinf(d) || d == 0) return d;
  const double a = std::fabs(d);
  if (a >= 65520.0) return std::copysign(std::numeric_limits<double>::infinity(), d);
  int e = 0;
  std::frexp(a, &e);  // a = m * 2^e, m in [0.5, 1)
  const int exp = e - 1 < -14 ? -24 : e - 11;
  const double step = std::ldexp(1.0, exp);
  return std::copysign(std::nearbyint(a / step) * step, d);
}

enum class Precision { Double, Float, Half };

Precision PrecisionOf(ValueType t) {
  switch (t) {
    case ValueType::Float:
    case ValueType::Quatf:
    case ValueType::Vec2f:
    case ValueType::Vec3f:
    case ValueType::Vec4f: return Precision::Float;
    case ValueType::Half:
    case ValueType::Quath:
    case ValueType::Vec2h:
    case ValueType::Vec3h:
    case ValueType::Vec4h: return Precision::Half;
    default: return Precision::Double;
  }
}

void RoundToType(Value* v) {
  const Precision p = PrecisionOf(v->type);
  if (p == Precision::Double) return;
  for (double& d : v->reals) d = p == Precision::Float ? static_cast<double>(static_cast<float>(d)) : RoundHalf(d);
}

// ---- path helpers ----------------------------------------------------------------------------

// Make \p p absolute against \p anchor (a prim or property path). Handles "..", "." and
// property-relative forms such as ".attr".
bool AnchorPath(const std::string& anchor, std::string p, std::string* out) {
  if (p.empty()) return false;
  if (p[0] == '/') {
    *out = p;
    return true;
  }
  std::string base = anchor;
  // Relative paths are anchored at the owning prim.
  const std::size_t dot = base.find('.', base.rfind('/') == std::string::npos ? 0 : base.rfind('/'));
  if (dot != std::string::npos && base.find('}', dot) == std::string::npos) base = base.substr(0, dot);
  while (!p.empty()) {
    if (p.compare(0, 3, "../") == 0 || p == "..") {
      const std::size_t slash = base.rfind('/');
      const std::size_t brace = base.rfind('}');
      if (base == "/") return false;
      if (brace != std::string::npos && (slash == std::string::npos || brace > slash)) {
        const std::size_t open = base.rfind('{', brace);
        base = base.substr(0, open);
      } else {
        base = slash == 0 ? "/" : base.substr(0, slash);
      }
      p = p.size() > 2 ? p.substr(3) : std::string();
      continue;
    }
    if (p.compare(0, 2, "./") == 0) {
      p = p.substr(2);
      continue;
    }
    break;
  }
  if (p.empty()) {
    *out = base;
  } else if (p[0] == '.' || p[0] == '{') {
    *out = base + p;
  } else if (base == "/" || base.back() == '}') {
    *out = base + p;
  } else {
    *out = base + "/" + p;
  }
  return true;
}

// Absolute path check: "/" or "/A/B{set=sel}C.prop:ns" (prim names are identifiers, variant
// selections may be empty or contain identifier characters, a property part comes last).
bool ValidAbsPath(const std::string& p) {
  if (p.empty() || p[0] != '/') return false;
  if (p == "/") return true;
  auto id_start = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
  auto id_cont = [&](char c) { return id_start(c) || std::isdigit(static_cast<unsigned char>(c)); };
  std::size_t i = 1;
  bool need_name = true;
  while (i < p.size()) {
    const char c = p[i];
    if (need_name) {
      if (!id_start(c)) return false;
      while (i < p.size() && id_cont(p[i])) ++i;
      need_name = false;
      continue;
    }
    if (c == '/') {
      ++i;
      need_name = true;
      if (i >= p.size()) return false;
      continue;
    }
    if (c == '{') {
      const std::size_t eq = p.find('=', i);
      const std::size_t close = p.find('}', i);
      if (eq == std::string::npos || close == std::string::npos || eq > close || eq == i + 1) return false;
      for (std::size_t k = i + 1; k < close; ++k) {
        if (k != eq && !id_cont(p[k]) && p[k] != '-' && p[k] != '|' && p[k] != '.') return false;
      }
      i = close + 1;
      if (i < p.size() && id_start(p[i])) need_name = true;
      continue;
    }
    if (c == '.') {
      ++i;
      if (i >= p.size() || !id_start(p[i])) return false;
      while (i < p.size() && (id_cont(p[i]) || (p[i] == ':' && i + 1 < p.size() && id_start(p[i + 1])))) ++i;
      if (i == p.size()) return true;
      if (p[i] == '[' && p.back() == ']') return ValidAbsPath(p.substr(i + 1, p.size() - i - 2));
      return false;
    }
    return false;
  }
  return !need_name;
}

std::string StripSelections(const std::string& p) {
  std::string out;
  bool in_brace = false;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const char c = p[i];
    if (c == '{') {
      in_brace = true;
      continue;
    }
    if (c == '}') {
      in_brace = false;
      if (i + 1 < p.size() && p[i + 1] != '/' && p[i + 1] != '.' && p[i + 1] != '{') out += '/';
      continue;
    }
    if (!in_brace) out += c;
  }
  return out.empty() ? "/" : out;
}

// ---- the parser --------------------------------------------------------------------------------

class Parser {
 public:
  Parser(std::string_view text, CrateDocument* doc, std::vector<std::string>* warnings, const UsdaImportOptions& opt)
      : s_(text), doc_(doc), warnings_(warnings), opt_(opt) {}

  bool Run(UsdaImportError* err) {
    const bool ok = Document();
    if (!ok && err) {
      err->message = error_;
      std::size_t line = 1, col = 1;
      for (std::size_t i = 0; i < error_pos_ && i < s_.size(); ++i) {
        if (s_[i] == '\n') {
          ++line;
          col = 1;
        } else {
          ++col;
        }
      }
      err->line = line;
      err->column = col;
    }
    return ok;
  }

 private:
  // ---- errors and low-level scanning ----

  bool Fail(const std::string& msg) {
    if (error_.empty()) {
      error_ = msg;
      error_pos_ = p_;
    }
    return false;
  }
  bool FailAt(std::size_t pos, const std::string& msg) {
    if (error_.empty()) {
      error_ = msg;
      error_pos_ = pos;
    }
    return false;
  }

  bool AtEnd() const { return p_ >= s_.size(); }
  char Peek(std::size_t k = 0) const { return p_ + k < s_.size() ? s_[p_ + k] : '\0'; }

  // Skip spaces, newlines and comments.
  void Ws() {
    while (p_ < s_.size()) {
      const char c = s_[p_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++p_;
      } else if (c == '#') {
        while (p_ < s_.size() && s_[p_] != '\n' && s_[p_] != '\r') ++p_;
      } else if (c == '/' && Peek(1) == '/') {
        while (p_ < s_.size() && s_[p_] != '\n' && s_[p_] != '\r') ++p_;
      } else if (c == '/' && Peek(1) == '*') {
        const std::size_t end = s_.find("*/", p_ + 2);
        p_ = end == std::string_view::npos ? s_.size() : end + 2;
      } else {
        break;
      }
    }
  }

  // Whitespace and separators between statements (newlines, ';').
  void Seps() {
    for (;;) {
      Ws();
      if (Peek() == ';') {
        ++p_;
        continue;
      }
      break;
    }
  }

  bool Eat(char c) {
    Ws();
    if (Peek() == c) {
      ++p_;
      return true;
    }
    return false;
  }
  bool Expect(char c) {
    if (Eat(c)) return true;
    return Fail(std::string("expected '") + c + "'");
  }

  static bool IdStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80;
  }
  static bool IdCont(char c) { return IdStart(c) || std::isdigit(static_cast<unsigned char>(c)); }

  // Identifier at the cursor (no whitespace skipping); empty when none.
  std::string PeekWord() const {
    std::size_t q = p_;
    if (q >= s_.size() || !IdStart(s_[q])) return {};
    while (q < s_.size() && IdCont(s_[q])) ++q;
    return std::string(s_.substr(p_, q - p_));
  }

  bool EatWord(const char* w) {
    Ws();
    if (PeekWord() == w) {
      p_ += std::strlen(w);
      return true;
    }
    return false;
  }

  // Identifier with optional "::" (CXX namespaces) or ":" (namespaced property names) parts.
  bool Ident(std::string* out, bool allow_colon) {
    Ws();
    std::string w = PeekWord();
    if (w.empty()) return Fail("expected an identifier");
    p_ += w.size();
    for (;;) {
      if (allow_colon && Peek() == ':' && Peek(1) != ':' && IdStart(Peek(1))) {
        ++p_;
        const std::string part = PeekWord();
        p_ += part.size();
        w += ":" + part;
        continue;
      }
      if (Peek() == ':' && Peek(1) == ':' && IdStart(Peek(2))) {
        p_ += 2;
        const std::string part = PeekWord();
        p_ += part.size();
        w += "::" + part;
        continue;
      }
      break;
    }
    *out = std::move(w);
    return true;
  }

  // ---- literals ----

  static int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }

  bool StringLit(std::string* out) {
    Ws();
    const char q = Peek();
    if (q != '"' && q != '\'') return Fail("expected a string");
    const bool triple = Peek(1) == q && Peek(2) == q;
    p_ += triple ? 3 : 1;
    std::string r;
    for (;;) {
      if (AtEnd()) return Fail("unterminated string");
      const char c = s_[p_];
      if (triple) {
        if (c == q && Peek(1) == q && Peek(2) == q) {
          p_ += 3;
          break;
        }
      } else {
        if (c == q) {
          ++p_;
          break;
        }
        if (c == '\n' || c == '\r') return Fail("newline in single-line string");
      }
      if (c == '\\') {
        ++p_;
        if (AtEnd()) return Fail("unterminated escape");
        const char e = s_[p_++];
        switch (e) {
          case 'a': r += '\a'; break;
          case 'b': r += '\b'; break;
          case 'f': r += '\f'; break;
          case 'n': r += '\n'; break;
          case 'r': r += '\r'; break;
          case 't': r += '\t'; break;
          case 'v': r += '\v'; break;
          case 'x': {
            int v = 0, n = 0;
            while (n < 2 && HexVal(Peek()) >= 0) {
              v = v * 16 + HexVal(s_[p_++]);
              ++n;
            }
            if (!n) return Fail("bad \\x escape");
            r += static_cast<char>(v);
            break;
          }
          default:
            if (e >= '0' && e <= '7') {
              int v = e - '0', n = 1;
              while (n < 3 && Peek() >= '0' && Peek() <= '7') {
                v = v * 8 + (s_[p_++] - '0');
                ++n;
              }
              r += static_cast<char>(v);
            } else {
              r += e;  // \\, \", \' and unknown escapes keep the character
            }
        }
        continue;
      }
      r += c;
      ++p_;
    }
    *out = std::move(r);
    return true;
  }

  bool AssetLit(std::string* out) {
    Ws();
    if (Peek() != '@') return Fail("expected an asset path");
    if (Peek(1) == '@' && Peek(2) == '@') {
      const std::size_t end = s_.find("@@@", p_ + 3);
      if (end == std::string_view::npos) return Fail("unterminated @@@ asset path");
      std::string r(s_.substr(p_ + 3, end - p_ - 3));
      // \@@@ inside a triple-delimited asset stands for @@@.
      for (std::size_t i; (i = r.find("\\@@@")) != std::string::npos;) r.erase(i, 1);
      p_ = end + 3;
      *out = std::move(r);
      return true;
    }
    const std::size_t end = s_.find('@', p_ + 1);
    if (end == std::string_view::npos) return Fail("unterminated asset path");
    const std::string_view body = s_.substr(p_ + 1, end - p_ - 1);
    if (body.find('\n') != std::string_view::npos) return Fail("newline in asset path");
    *out = std::string(body);
    p_ = end + 1;
    return true;
  }

  bool PathLit(std::string* out) {
    Ws();
    if (Peek() != '<') return Fail("expected a path");
    const std::size_t end = s_.find('>', p_ + 1);
    if (end == std::string_view::npos) return Fail("unterminated path");
    std::string_view body = s_.substr(p_ + 1, end - p_ - 1);
    while (!body.empty() && (body.front() == ' ' || body.front() == '\t')) body.remove_prefix(1);
    while (!body.empty() && (body.back() == ' ' || body.back() == '\t')) body.remove_suffix(1);
    *out = std::string(body);
    p_ = end + 1;
    return true;
  }

  // Path literal made absolute against the current anchor.
  bool AbsPath(std::string* out) {
    const std::size_t at = p_;
    std::string raw;
    if (!PathLit(&raw)) return false;
    if (raw.empty()) {
      *out = std::string();
      return true;
    }
    if (!AnchorPath(anchor_, raw, out)) return FailAt(at, "cannot anchor path <" + raw + ">");
    // Relative paths authored inside variants address the composed namespace: drop the
    // selections the anchor carries.
    if (raw[0] != '/' && out->find('{') != std::string::npos) *out = StripSelections(*out);
    if (!ValidAbsPath(*out)) return FailAt(at, "invalid path <" + raw + ">");
    return true;
  }

  bool NumberText(std::string* out) {
    Ws();
    const std::size_t b = p_;
    if (Peek() == '-' || Peek() == '+') ++p_;
    if (PeekWord() == "inf" || PeekWord() == "nan") {
      p_ += 3;
      *out = std::string(s_.substr(b, p_ - b));
      return true;
    }
    bool digits = false;
    while (std::isdigit(static_cast<unsigned char>(Peek()))) {
      ++p_;
      digits = true;
    }
    if (Peek() == '.') {
      ++p_;
      while (std::isdigit(static_cast<unsigned char>(Peek()))) {
        ++p_;
        digits = true;
      }
    }
    if (!digits) {
      p_ = b;
      return Fail("expected a number");
    }
    if (Peek() == 'e' || Peek() == 'E') {
      const std::size_t save = p_;
      ++p_;
      if (Peek() == '+' || Peek() == '-') ++p_;
      if (!std::isdigit(static_cast<unsigned char>(Peek()))) {
        p_ = save;
      } else {
        while (std::isdigit(static_cast<unsigned char>(Peek()))) ++p_;
      }
    }
    *out = std::string(s_.substr(b, p_ - b));
    return true;
  }

  // Any literal value except dictionaries.
  bool RawValue(Raw* out, int depth = 0) {
    if (depth > 64) return Fail("value nested too deeply");
    Ws();
    out->pos = p_;
    const char c = Peek();
    if (c == '(' || c == '[') {
      const char close = c == '(' ? ')' : ']';
      out->kind = c == '(' ? Raw::Tuple : Raw::List;
      ++p_;
      Ws();
      if (Eat(close)) return true;
      for (;;) {
        Raw item;
        if (!RawValue(&item, depth + 1)) return false;
        out->items.push_back(std::move(item));
        if (Eat(',')) {
          if (Eat(close)) return true;  // trailing comma
          continue;
        }
        return Expect(close);
      }
    }
    if (c == '"' || c == '\'') {
      out->kind = Raw::String;
      return StringLit(&out->text);
    }
    if (c == '@') {
      out->kind = Raw::Asset;
      return AssetLit(&out->text);
    }
    if (c == '<') {
      out->kind = Raw::Path;
      return PathLit(&out->text);
    }
    if (std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.') {
      out->kind = Raw::Number;
      return NumberText(&out->text);
    }
    if (IdStart(c)) {
      out->kind = Raw::Ident;
      return Ident(&out->text, true);
    }
    return Fail("expected a value");
  }

  // ---- typed conversion ----

  bool ToReal(const Raw& r, double* d) {
    if (r.kind == Raw::Number) {
      const std::string& t = r.text;
      if (t == "inf" || t == "+inf") *d = std::numeric_limits<double>::infinity();
      else if (t == "-inf") *d = -std::numeric_limits<double>::infinity();
      else if (t == "nan" || t == "-nan" || t == "+nan") *d = std::numeric_limits<double>::quiet_NaN();
      else *d = std::strtod(t.c_str(), nullptr);
      return true;
    }
    if (r.kind == Raw::Ident) {
      if (r.text == "inf") *d = std::numeric_limits<double>::infinity();
      else if (r.text == "nan") *d = std::numeric_limits<double>::quiet_NaN();
      else return FailAt(r.pos, "expected a number, got '" + r.text + "'");
      return true;
    }
    return FailAt(r.pos, "expected a number");
  }

  bool ToInt(const Raw& r, std::int64_t lo, std::int64_t hi, std::int64_t* v) {
    if (r.kind == Raw::Ident && (r.text == "true" || r.text == "false")) {
      *v = r.text == "true";
      return true;
    }
    if (r.kind != Raw::Number) return FailAt(r.pos, "expected an integer");
    const std::string& t = r.text;
    if (t.find_first_of(".eEni") != std::string::npos) {
      // Accept integral reals such as "1.0".
      const double d = std::strtod(t.c_str(), nullptr);
      if (std::floor(d) != d) return FailAt(r.pos, "expected an integer, got " + t);
      *v = static_cast<std::int64_t>(d);
    } else {
      errno = 0;
      const long long x = std::strtoll(t.c_str(), nullptr, 10);
      if (errno == ERANGE) return FailAt(r.pos, "integer out of range: " + t);
      *v = x;
    }
    if (*v < lo || *v > hi) return FailAt(r.pos, "integer out of range: " + t);
    return true;
  }

  bool ToUInt64(const Raw& r, std::uint64_t* v) {
    if (r.kind != Raw::Number || r.text.empty() || r.text[0] == '-') return FailAt(r.pos, "expected an unsigned integer");
    errno = 0;
    *v = std::strtoull(r.text.c_str(), nullptr, 10);
    if (errno == ERANGE) return FailAt(r.pos, "integer out of range: " + r.text);
    return true;
  }

  // Append one element of type \p t (from \p r) to \p v.
  bool Element(ValueType t, const Raw& r, Value* v) {
    switch (t) {
      case ValueType::Bool:
      case ValueType::UChar:
      case ValueType::Int:
      case ValueType::UInt:
      case ValueType::Int64: {
        std::int64_t lo = std::numeric_limits<std::int64_t>::min(), hi = std::numeric_limits<std::int64_t>::max();
        if (t == ValueType::Bool) lo = 0, hi = 1;
        if (t == ValueType::UChar) lo = 0, hi = 255;
        if (t == ValueType::Int) lo = std::numeric_limits<std::int32_t>::min(), hi = std::numeric_limits<std::int32_t>::max();
        if (t == ValueType::UInt) lo = 0, hi = std::numeric_limits<std::uint32_t>::max();
        std::int64_t x = 0;
        if (t == ValueType::Bool && r.kind == Raw::Number && r.text != "0" && r.text != "1") {
          double d = 0;
          if (!ToReal(r, &d)) return false;
          v->ints.push_back(d != 0);
          return true;
        }
        if (!ToInt(r, lo, hi, &x)) return false;
        v->ints.push_back(x);
        return true;
      }
      case ValueType::UInt64: {
        std::uint64_t x = 0;
        if (!ToUInt64(r, &x)) return false;
        v->uints.push_back(x);
        return true;
      }
      case ValueType::Half:
      case ValueType::Float:
      case ValueType::Double:
      case ValueType::TimeCode: {
        double d = 0;
        if (!ToReal(r, &d)) return false;
        v->reals.push_back(d);
        return true;
      }
      case ValueType::String:
      case ValueType::Token:
      case ValueType::PathExpression:
        if (r.kind != Raw::String) return FailAt(r.pos, "expected a string");
        v->strings.push_back(r.text);
        return true;
      case ValueType::Asset:
        if (r.kind != Raw::Asset && r.kind != Raw::String) return FailAt(r.pos, "expected an asset path");
        v->strings.push_back(r.text);
        return true;
      case ValueType::Quatd:
      case ValueType::Quatf:
      case ValueType::Quath: {
        if (r.kind != Raw::Tuple || r.items.size() != 4) return FailAt(r.pos, "expected a quaternion (r, i, j, k)");
        double q[4];
        for (int i = 0; i < 4; ++i) {
          if (!ToReal(r.items[i], &q[i])) return false;
        }
        // Text is real-first; storage is imaginary-first.
        v->reals.insert(v->reals.end(), {q[1], q[2], q[3], q[0]});
        return true;
      }
      case ValueType::Matrix2d:
      case ValueType::Matrix3d:
      case ValueType::Matrix4d: {
        const std::size_t n = t == ValueType::Matrix2d ? 2 : t == ValueType::Matrix3d ? 3 : 4;
        if (r.kind != Raw::Tuple || r.items.size() != n) return FailAt(r.pos, "expected a matrix of " + std::to_string(n) + " rows");
        for (const Raw& row : r.items) {
          if (row.kind != Raw::Tuple || row.items.size() != n) return FailAt(row.pos, "bad matrix row");
          for (const Raw& x : row.items) {
            double d = 0;
            if (!ToReal(x, &d)) return false;
            v->reals.push_back(d);
          }
        }
        return true;
      }
      default:
        break;
    }
    const std::size_t comps = ValueTypeComponentCount(t);
    if (comps > 1) {
      if (r.kind != Raw::Tuple || r.items.size() != comps) {
        return FailAt(r.pos, "expected a tuple of " + std::to_string(comps));
      }
      const bool integral = ValueTypeStorage(t) == StorageKind::Int;
      for (const Raw& x : r.items) {
        if (integral) {
          std::int64_t i = 0;
          if (!ToInt(x, std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max(), &i)) return false;
          v->ints.push_back(i);
        } else {
          double d = 0;
          if (!ToReal(x, &d)) return false;
          v->reals.push_back(d);
        }
      }
      return true;
    }
    return FailAt(r.pos, std::string("cannot read a value of type ") + ValueTypeName(t));
  }

  bool Typed(ValueType t, bool is_array, const Raw& r, Value* out) {
    out->type = t;
    out->is_array = is_array;
    if (r.kind == Raw::Ident && r.text == "None") {
      *out = Value{};
      out->type = ValueType::ValueBlock;
      return true;
    }
    if (!is_array) {
      if (!Element(t, r, out)) return false;
      RoundToType(out);
      return true;
    }
    if (r.kind != Raw::List) return FailAt(r.pos, "expected an array");
    for (const Raw& item : r.items) {
      if (!Element(t, item, out)) return false;
    }
    RoundToType(out);
    return true;
  }

  // Parse a USDA type name with optional "[]". Opaque types set *opaque.
  bool TypeName(std::string* name, ValueType* t, bool* is_array, bool* opaque) {
    const std::size_t at = p_;
    std::string base;
    if (!Ident(&base, false)) return false;
    auto it = TypeTable().find(base);
    if (it == TypeTable().end()) return FailAt(at, "unknown value type '" + base + "'");
    *t = it->second.type;
    *opaque = it->second.opaque;
    *is_array = false;
    const std::size_t save = p_;
    Ws();
    if (Peek() == '[') {
      ++p_;
      if (Eat(']')) {
        *is_array = true;
      } else {
        p_ = save;
      }
    } else {
      p_ = save;
    }
    *name = base + (*is_array ? "[]" : "");
    return true;
  }

  // ---- dictionaries ----

  bool DictionaryBody(Dictionary* d, int depth = 0) {
    if (depth > 64) return Fail("dictionary nested too deeply");
    if (!Expect('{')) return false;
    for (;;) {
      Seps();
      if (Eat('}')) return true;
      if (AtEnd()) return Fail("unterminated dictionary");
      Value v;
      std::string type_word = PeekWord();
      std::string key;
      if (type_word == "dictionary") {
        p_ += type_word.size();
        if (!DictKey(&key)) return false;
        if (!Expect('=')) return false;
        v.type = ValueType::Dictionary;
        v.dictionary = std::make_shared<Dictionary>();
        if (!DictionaryBody(v.dictionary.get(), depth + 1)) return false;
      } else {
        std::string tname;
        ValueType t;
        bool arr = false, opaque = false;
        if (!TypeName(&tname, &t, &arr, &opaque)) return false;
        if (opaque) return Fail("opaque values cannot be stored in a dictionary");
        if (!DictKey(&key)) return false;
        if (!Expect('=')) return false;
        Raw r;
        if (!RawValue(&r)) return false;
        if (!Typed(t, arr, r, &v)) return false;
      }
      // A later entry with the same key replaces the earlier one.
      auto it = std::find(d->keys.begin(), d->keys.end(), key);
      if (it != d->keys.end()) {
        d->values[static_cast<std::size_t>(it - d->keys.begin())] = std::move(v);
      } else {
        d->keys.push_back(std::move(key));
        d->values.push_back(std::move(v));
      }
    }
  }

  bool DictKey(std::string* key) {
    Ws();
    if (Peek() == '"' || Peek() == '\'') return StringLit(key);
    return Ident(key, true);
  }

  // ---- references and payloads ----

  bool ReferenceItem(Reference* r, bool is_payload) {
    Ws();
    if (Peek() == '@') {
      if (!AssetLit(&r->asset_path)) return false;
      Ws();
      if (Peek() == '<' && !AbsPrimPath(&r->prim_path)) return false;
    } else if (Peek() == '<') {
      if (!AbsPrimPath(&r->prim_path)) return false;
    } else {
      return Fail(is_payload ? "expected a payload" : "expected a reference");
    }
    const std::size_t save = p_;
    Ws();
    if (Peek() != '(') {
      p_ = save;
      return true;
    }
    ++p_;
    for (;;) {
      Seps();
      if (Eat(')')) return true;
      std::string k;
      const std::size_t at = p_;
      if (!Ident(&k, false)) return false;
      if (!Expect('=')) return false;
      if (k == "offset" || k == "scale") {
        Raw n;
        if (!RawValue(&n)) return false;
        double d = 0;
        if (!ToReal(n, &d)) return false;
        (k == "offset" ? r->layer_offset.offset : r->layer_offset.scale) = d;
      } else if (k == "customData" && !is_payload) {
        r->custom_data = std::make_shared<Dictionary>();
        if (!DictionaryBody(r->custom_data.get())) return false;
      } else {
        return FailAt(at, "unknown " + std::string(is_payload ? "payload" : "reference") + " parameter '" + k + "'");
      }
    }
  }

  // Prim path in a reference: empty path stays empty; relative paths are anchored.
  bool AbsPrimPath(std::string* out) { return AbsPath(out); }

  // ---- list ops ----

  // Items for a list op of \p op_type, from "None", a single item, or a [...] list.
  bool ListOpItems(ValueType op_type, Value* items, bool* is_none) {
    Ws();
    *is_none = false;
    if (PeekWord() == "None") {
      p_ += 4;
      *is_none = true;
      return true;
    }
    const bool bracket = Peek() == '[';
    if (bracket) ++p_;
    for (;;) {
      if (bracket) {
        Ws();
        if (Eat(']')) break;
      }
      if (!ListOpItem(op_type, items)) return false;
      if (!bracket) break;
      if (Eat(',')) continue;
      if (!Expect(']')) return false;
      break;
    }
    return true;
  }

  bool ListOpItem(ValueType op_type, Value* items) {
    switch (op_type) {
      case ValueType::ReferenceListOp:
      case ValueType::PayloadListOp: {
        items->type = op_type == ValueType::ReferenceListOp ? ValueType::ReferenceListOp : ValueType::Payload;
        Reference r;
        if (!ReferenceItem(&r, op_type == ValueType::PayloadListOp)) return false;
        items->references.push_back(std::move(r));
        return true;
      }
      case ValueType::PathListOp: {
        items->type = ValueType::PathVector;
        std::string p;
        if (!AbsPath(&p)) return false;
        items->strings.push_back(std::move(p));
        return true;
      }
      default:
        break;
    }
    ValueType elem = ValueType::Token;
    switch (op_type) {
      case ValueType::StringListOp: elem = ValueType::String; break;
      case ValueType::IntListOp: elem = ValueType::Int; break;
      case ValueType::Int64ListOp: elem = ValueType::Int64; break;
      case ValueType::UIntListOp: elem = ValueType::UInt; break;
      case ValueType::UInt64ListOp: elem = ValueType::UInt64; break;
      default: break;
    }
    items->type = elem;
    items->is_array = true;
    Raw r;
    if (!RawValue(&r)) return false;
    return Element(elem, r, items);
  }

  static Value EmptyItems(ValueType op_type) {
    Value v;
    switch (op_type) {
      case ValueType::ReferenceListOp: v.type = ValueType::ReferenceListOp; break;
      case ValueType::PayloadListOp: v.type = ValueType::Payload; break;
      case ValueType::PathListOp: v.type = ValueType::PathVector; break;
      case ValueType::StringListOp: v.type = ValueType::String; v.is_array = true; break;
      case ValueType::IntListOp: v.type = ValueType::Int; v.is_array = true; break;
      case ValueType::Int64ListOp: v.type = ValueType::Int64; v.is_array = true; break;
      case ValueType::UIntListOp: v.type = ValueType::UInt; v.is_array = true; break;
      case ValueType::UInt64ListOp: v.type = ValueType::UInt64; v.is_array = true; break;
      default: v.type = ValueType::Token; v.is_array = true; break;
    }
    return v;
  }

  // Apply "<op> field = items" to the list-op field on \p spec. \p op is "" for explicit.
  bool ApplyListOp(Spec* spec, const std::string& field, ValueType op_type, const std::string& op) {
    Value items = EmptyItems(op_type);
    bool none = false;
    if (!ListOpItems(op_type, &items, &none)) return false;
    Value* f = FieldRef(spec, field);
    if (f->type != op_type || !f->list_op) {
      *f = Value{};
      f->type = op_type;
      f->list_op = std::make_shared<ListOp>();
    }
    ListOp& lo = *f->list_op;
    if (op.empty()) {
      // An explicit list replaces everything authored before it.
      lo = ListOp{};
      lo.header = ListOp::kMakeExplicit;
      if (!none) {
        lo.header |= ListOp::kHasExplicitItems;
        lo.explicit_items = std::move(items);
      }
      return true;
    }
    struct Slot {
      const char* word;
      std::uint8_t bit;
      Value ListOp::*items;
    };
    static const Slot slots[] = {{"add", ListOp::kHasAddedItems, &ListOp::added_items},
                                 {"prepend", ListOp::kHasPrependedItems, &ListOp::prepended_items},
                                 {"append", ListOp::kHasAppendedItems, &ListOp::appended_items},
                                 {"delete", ListOp::kHasDeletedItems, &ListOp::deleted_items},
                                 {"reorder", ListOp::kHasOrderedItems, &ListOp::ordered_items}};
    for (const Slot& s : slots) {
      if (op != s.word) continue;
      lo.header &= static_cast<std::uint8_t>(~ListOp::kMakeExplicit);
      if (none) {
        lo.header &= static_cast<std::uint8_t>(~s.bit);
        lo.*(s.items) = Value{};
      } else {
        lo.header |= s.bit;
        lo.*(s.items) = std::move(items);
      }
      return true;
    }
    return Fail("unknown list op '" + op + "'");
  }

  // ---- specs and fields ----

  Spec* GetSpec(const std::string& path, SpecForm form) {
    auto it = index_.find(path);
    if (it != index_.end()) return &doc_->specs[it->second];
    index_[path] = doc_->specs.size();
    doc_->specs.push_back(Spec{path, form, {}});
    return &doc_->specs.back();
  }

  static Value* FieldRef(Spec* spec, const std::string& name) {
    for (auto& f : spec->fields) {
      if (f.name == name) return &f.value;
    }
    spec->fields.push_back(Field{name, Value{}});
    return &spec->fields.back().value;
  }

  static void SetField(Spec* spec, const std::string& name, Value v) { *FieldRef(spec, name) = std::move(v); }

  static Value Scalar(ValueType t, std::int64_t i) {
    Value v;
    v.type = t;
    v.ints.push_back(i);
    return v;
  }
  static Value Str(ValueType t, std::string s) {
    Value v;
    v.type = t;
    v.strings.push_back(std::move(s));
    return v;
  }

  // Append \p name to a token-vector child list field, without duplicates.
  void AddChild(Spec* spec, const std::string& field, const std::string& name) {
    Value* v = FieldRef(spec, field);
    if (v->type != ValueType::TokenVector) {
      *v = Value{};
      v->type = ValueType::TokenVector;
    }
    if (std::find(v->strings.begin(), v->strings.end(), name) == v->strings.end()) v->strings.push_back(name);
  }

  bool NameList(std::vector<std::string>* out) {
    Ws();
    if (Peek() != '[') {
      std::string s;
      if (!StringLit(&s)) return false;
      out->push_back(std::move(s));
      return true;
    }
    ++p_;
    for (;;) {
      Ws();
      if (Eat(']')) return true;
      std::string s;
      if (!StringLit(&s)) return false;
      out->push_back(std::move(s));
      if (Eat(',')) continue;
      return Expect(']');
    }
  }

  // Generic "key = value" metadata, typed by the field table.
  bool KeyValueMetadata(Spec* spec, const std::string& key, std::size_t key_pos, const std::string& list_op) {
    std::string field = key;
    if (key == "doc") field = "documentation";
    auto it = FieldTable().find(field);
    if (it != FieldTable().end()) {
      const FieldInfo& fi = it->second;
      if (IsListOpType(fi.type)) return ApplyListOp(spec, field, fi.type, list_op);
      if (!list_op.empty()) return FailAt(key_pos, "'" + key + "' is not a list-op field");
      Value v;
      if (fi.type == ValueType::Dictionary) {
        Ws();
        if (PeekWord() == "None") {
          p_ += 4;
          v.type = ValueType::ValueBlock;
        } else {
          v.type = ValueType::Dictionary;
          v.dictionary = std::make_shared<Dictionary>();
          if (!DictionaryBody(v.dictionary.get())) return false;
        }
        SetField(spec, field, std::move(v));
        return true;
      }
      Raw r;
      if (!RawValue(&r)) return false;
      if (fi.type == ValueType::Permission) {
        if (r.kind != Raw::Ident || (r.text != "public" && r.text != "private")) return FailAt(r.pos, "permission must be public or private");
        SetField(spec, field, Scalar(ValueType::Permission, r.text == "private"));
        return true;
      }
      if (fi.type == ValueType::Token && r.kind == Raw::Ident && !fi.is_array && field == "symmetryFunction") {
        SetField(spec, field, Str(ValueType::Token, r.text));
        return true;
      }
      if (!Typed(fi.type, fi.is_array, r, &v)) return false;
      SetField(spec, field, std::move(v));
      return true;
    }
    if (!opt_.allow_unknown_metadata) return FailAt(key_pos, "unknown metadata field '" + key + "'");
    return UnknownMetadata(spec, key, list_op);
  }

  // Metadata the spec does not define: keep with an inferred type.
  bool UnknownMetadata(Spec* spec, const std::string& key, const std::string& list_op) {
    Ws();
    if (Peek() == '{') {
      Value v;
      v.type = ValueType::Dictionary;
      v.dictionary = std::make_shared<Dictionary>();
      if (!DictionaryBody(v.dictionary.get())) return false;
      SetField(spec, key, std::move(v));
      return true;
    }
    Raw r;
    if (!RawValue(&r)) return false;
    if (!list_op.empty() || r.kind == Raw::List) {
      if (r.kind != Raw::List) return FailAt(r.pos, "expected a list");
      ValueType op_type = ValueType::TokenListOp;
      bool all_int = !r.items.empty(), all_str = !r.items.empty(), all_path = !r.items.empty(), big = false;
      for (const Raw& x : r.items) {
        all_int = all_int && x.kind == Raw::Number && x.text.find_first_of(".eEin") == std::string::npos;
        all_str = all_str && x.kind == Raw::String;
        all_path = all_path && x.kind == Raw::Path;
        if (x.kind == Raw::Number) {
          const long long n = std::strtoll(x.text.c_str(), nullptr, 10);
          big = big || n > std::numeric_limits<std::int32_t>::max() || n < std::numeric_limits<std::int32_t>::min();
        }
      }
      if (all_int) op_type = big ? ValueType::Int64ListOp : ValueType::IntListOp;
      else if (all_path) op_type = ValueType::PathListOp;
      else if (all_str) op_type = ValueType::StringListOp;
      if (list_op.empty() && !all_int && !all_path && !all_str && !r.items.empty()) {
        return FailAt(r.pos, "cannot infer the type of '" + key + "'");
      }
      // Re-read the list through the list-op path for consistent item handling.
      p_ = r.pos;
      return ApplyListOp(spec, key, op_type, list_op);
    }
    auto inner = std::make_shared<Value>();
    switch (r.kind) {
      case Raw::String: *inner = Str(ValueType::String, r.text); break;
      case Raw::Asset: *inner = Str(ValueType::Asset, r.text); break;
      case Raw::Ident:
        if (r.text == "None") {
          inner->type = ValueType::ValueBlock;
        } else if (r.text == "true" || r.text == "false") {
          *inner = Scalar(ValueType::Bool, r.text == "true");
        } else {
          *inner = Str(ValueType::Token, r.text);
        }
        break;
      case Raw::Number:
        if (r.text.find_first_of(".eEin") == std::string::npos) {
          *inner = Scalar(ValueType::Int64, std::strtoll(r.text.c_str(), nullptr, 10));
        } else {
          inner->type = ValueType::Double;
          double d = 0;
          ToReal(r, &d);
          inner->reals.push_back(d);
        }
        break;
      default:
        return FailAt(r.pos, "cannot infer the type of '" + key + "'");
    }
    Value v;
    v.type = ValueType::UnregisteredValue;
    v.inner = std::move(inner);
    SetField(spec, key, std::move(v));
    return true;
  }

  // ---- metadata blocks ----

  enum class Block { Layer, Prim, Attribute, Relationship, Variant };

  // Parses "( ... )" when present.
  bool MetadataBlock(Spec* spec, Block kind) {
    const std::size_t save = p_;
    Ws();
    if (Peek() != '(') {
      p_ = save;
      return true;
    }
    ++p_;
    for (;;) {
      Seps();
      if (Eat(')')) return true;
      if (AtEnd()) return Fail("unterminated metadata block");
      if (Peek() == '"' || Peek() == '\'') {
        std::string c;
        if (!StringLit(&c)) return false;
        SetField(spec, "comment", Str(ValueType::String, c));
        continue;
      }
      std::string list_op;
      std::string key;
      std::size_t key_pos = p_;
      if (!Ident(&key, false)) return false;
      if (key == "add" || key == "delete" || key == "append" || key == "prepend" || key == "reorder") {
        list_op = key;
        key_pos = p_;
        if (!Ident(&key, false)) return false;
      }
      if (!Expect('=')) return false;
      if (!MetadataItem(spec, kind, key, key_pos, list_op)) return false;
    }
  }

  bool MetadataItem(Spec* spec, Block kind, const std::string& key, std::size_t key_pos, const std::string& list_op) {
    if (kind == Block::Layer) {
      if (key == "subLayers") return SubLayers(spec);
      if (key == "relocates") return Relocates(spec, "layerRelocates");
      // The root prim order is spelled "reorder rootPrims" in USDA; a "primOrder" entry here is
      // older FreeUSD layer text (a path list) that this reader must not mistake for that field.
      if (key == "primOrder") return FailAt(key_pos, "'primOrder' is not layer metadata; use 'reorder rootPrims'");
    }
    if (kind == Block::Prim || kind == Block::Variant) {
      if (key == "references") return ApplyListOp(spec, "references", ValueType::ReferenceListOp, list_op);
      if (key == "payload") return ApplyListOp(spec, "payload", ValueType::PayloadListOp, list_op);
      if (key == "inherits") return ApplyListOp(spec, "inheritPaths", ValueType::PathListOp, list_op);
      if (key == "specializes") return ApplyListOp(spec, "specializes", ValueType::PathListOp, list_op);
      if (key == "variantSets") return ApplyListOp(spec, "variantSetNames", ValueType::StringListOp, list_op);
      if (key == "relocates") return Relocates(spec, "relocates");
      if (key == "variants") {
        if (!list_op.empty()) return FailAt(key_pos, "variants is not a list-op field");
        return Variants(spec);
      }
    }
    return KeyValueMetadata(spec, key, key_pos, list_op);
  }

  bool SubLayers(Spec* root) {
    Value names;
    names.type = ValueType::StringVector;
    Value offsets;
    offsets.type = ValueType::LayerOffsetVector;
    if (!Expect('[')) return false;
    for (;;) {
      Ws();
      if (Eat(']')) break;
      std::string a;
      if (!AssetLit(&a)) return false;
      LayerOffset lo;
      const std::size_t save = p_;
      Ws();
      if (Peek() == '(') {
        ++p_;
        for (;;) {
          Seps();
          if (Eat(')')) break;
          std::string k;
          const std::size_t at = p_;
          if (!Ident(&k, false)) return false;
          if (!Expect('=')) return false;
          Raw n;
          if (!RawValue(&n)) return false;
          double d = 0;
          if (!ToReal(n, &d)) return false;
          if (k == "offset") lo.offset = d;
          else if (k == "scale") lo.scale = d;
          else return FailAt(at, "unknown sublayer parameter '" + k + "'");
        }
      } else {
        p_ = save;
      }
      names.strings.push_back(std::move(a));
      offsets.layer_offsets.push_back(lo);
      if (Eat(',')) continue;
      if (!Expect(']')) return false;
      break;
    }
    SetField(root, "subLayers", std::move(names));
    SetField(root, "subLayerOffsets", std::move(offsets));
    return true;
  }

  bool Relocates(Spec* spec, const std::string& field) {
    Value v;
    v.type = ValueType::Relocates;
    if (!Expect('{')) return false;
    for (;;) {
      Seps();
      if (Eat('}')) break;
      std::string from, to;
      if (!AbsPath(&from)) return false;
      if (!Expect(':')) return false;
      if (!AbsPath(&to)) return false;
      v.strings.push_back(std::move(from));
      v.strings.push_back(std::move(to));
      if (Eat(',')) continue;
      if (!Expect('}')) return false;
      break;
    }
    SetField(spec, field, std::move(v));
    return true;
  }

  bool Variants(Spec* spec) {
    Value v;
    v.type = ValueType::VariantSelectionMap;
    if (!Expect('{')) return false;
    for (;;) {
      Seps();
      if (Eat('}')) break;
      if (!EatWord("string")) return Fail("variant selections must be 'string name = \"value\"'");
      std::string set, sel;
      if (!DictKey(&set)) return false;
      if (!Expect('=')) return false;
      if (!StringLit(&sel)) return false;
      bool replaced = false;
      for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) {
        if (v.strings[i] == set) {
          v.strings[i + 1] = sel;
          replaced = true;
        }
      }
      if (!replaced) {
        v.strings.push_back(std::move(set));
        v.strings.push_back(std::move(sel));
      }
    }
    SetField(spec, "variantSelection", std::move(v));
    return true;
  }

  // ---- document structure ----

  bool Document() {
    doc_->specs.clear();
    doc_->tokens.clear();
    doc_->paths.clear();
    doc_->section_names.clear();
    if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
        static_cast<unsigned char>(s_[2]) == 0xBF) {
      p_ = 3;
    }
    if (s_.compare(p_, 5, "#usda") != 0 && s_.compare(p_, 4, "#sdf") != 0) {
      return Fail("missing '#usda <version>' header");
    }
    while (p_ < s_.size() && s_[p_] != '\n' && s_[p_] != '\r') ++p_;
    Spec* root = GetSpec("/", SpecForm::Layer);
    anchor_ = "/";
    if (!MetadataBlock(root, Block::Layer)) return false;
    for (;;) {
      Seps();
      if (AtEnd()) break;
      const std::string w = PeekWord();
      if (w == "reorder") {
        p_ += w.size();
        if (!EatWord("rootPrims")) return Fail("expected 'rootPrims' after 'reorder'");
        if (!Expect('=')) return false;
        std::vector<std::string> names;
        if (!NameList(&names)) return false;
        Value v;
        v.type = ValueType::TokenVector;
        v.strings = std::move(names);
        SetField(GetSpec("/", SpecForm::Layer), "primOrder", std::move(v));
        continue;
      }
      if (w == "def" || w == "over" || w == "class") {
        if (!PrimSpec("/")) return false;
        continue;
      }
      return Fail("expected a prim ('def', 'over' or 'class')");
    }
    return true;
  }

  static std::string ChildPath(const std::string& parent, const std::string& name) {
    if (parent == "/" || parent.back() == '}') return parent + name;
    return parent + "/" + name;
  }

  static bool ValidPrimName(const std::string& n) {
    if (n.empty() || !IdStart(n[0])) return false;
    for (char c : n) {
      if (!IdCont(c)) return false;
    }
    return true;
  }

  bool PrimSpec(const std::string& parent) {
    if (++depth_ > 256) return Fail("prims nested too deeply");
    Ws();
    std::string spec_word = PeekWord();
    p_ += spec_word.size();
    const std::int64_t specifier = spec_word == "def" ? 0 : spec_word == "over" ? 1 : 2;
    Ws();
    std::string type_name;
    if (Peek() != '"' && Peek() != '\'') {
      if (!Ident(&type_name, false)) return false;
    }
    std::string name;
    const std::size_t name_pos = p_;
    if (!StringLit(&name)) return false;
    if (!ValidPrimName(name)) return FailAt(name_pos, "invalid prim name '" + name + "'");
    const std::string path = ChildPath(parent, name);
    Spec* parent_spec = GetSpec(parent, parent == "/" ? SpecForm::Layer : SpecForm::Prim);
    AddChild(parent_spec, "primChildren", name);
    Spec* spec = GetSpec(path, SpecForm::Prim);
    SetField(spec, "specifier", Scalar(ValueType::Specifier, specifier));
    if (!type_name.empty()) SetField(spec, "typeName", Str(ValueType::Token, type_name));
    const std::string saved_anchor = anchor_;
    anchor_ = path;
    if (!MetadataBlock(&doc_->specs[index_[path]], Block::Prim)) return false;
    if (!PrimBody(path)) return false;
    anchor_ = saved_anchor;
    --depth_;
    return true;
  }

  // "{ items }" for a prim or variant at \p path.
  bool PrimBody(const std::string& path) {
    if (!Expect('{')) return false;
    for (;;) {
      Seps();
      if (Eat('}')) return true;
      if (AtEnd()) return Fail("unterminated prim body");
      const std::string w = PeekWord();
      if (w == "def" || w == "over" || w == "class") {
        if (!PrimSpec(path)) return false;
        continue;
      }
      if (w == "variantSet") {
        p_ += w.size();
        if (!VariantSet(path)) return false;
        continue;
      }
      if (w == "reorder") {
        const std::size_t save = p_;
        p_ += w.size();
        Ws();
        const std::string what = PeekWord();
        if (what == "nameChildren" || what == "properties") {
          p_ += what.size();
          if (!Expect('=')) return false;
          std::vector<std::string> names;
          if (!NameList(&names)) return false;
          Value v;
          v.type = ValueType::TokenVector;
          v.strings = std::move(names);
          SetField(&doc_->specs[index_[path]], what == "nameChildren" ? "primOrder" : "propertyOrder", std::move(v));
          continue;
        }
        p_ = save;
      }
      if (!Property(path)) return false;
    }
  }

  bool VariantSet(const std::string& prim) {
    std::string set;
    const std::size_t at = p_;
    if (!StringLit(&set)) return false;
    if (!ValidPrimName(set)) return FailAt(at, "invalid variant set name '" + set + "'");
    if (!Expect('=')) return false;
    if (!Expect('{')) return false;
    AddChild(&doc_->specs[index_[prim]], "variantSetChildren", set);
    const std::string set_path = prim + "{" + set + "=}";
    GetSpec(set_path, SpecForm::VariantSet);
    for (bool first = true;; first = false) {
      Seps();
      // OpenUSD's grammar needs at least one variant in a variantSet block.
      if (!first && Eat('}')) return true;
      std::string variant;
      const std::size_t vat = p_;
      if (!StringLit(&variant)) return false;
      if (variant.empty() || variant.find_first_of("{}=/<>[]") != std::string::npos) {
        return FailAt(vat, "invalid variant name '" + variant + "'");
      }
      AddChild(&doc_->specs[index_[set_path]], "variantChildren", variant);
      const std::string vpath = prim + "{" + set + "=" + variant + "}";
      GetSpec(vpath, SpecForm::Variant);
      const std::string saved = anchor_;
      anchor_ = vpath;
      if (!MetadataBlock(&doc_->specs[index_[vpath]], Block::Variant)) return false;
      if (!PrimBody(vpath)) return false;
      anchor_ = saved;
    }
  }

  // One attribute or relationship statement.
  bool Property(const std::string& prim) {
    const std::size_t start = p_;
    std::string list_op;
    std::string w = PeekWord();
    if (w == "add" || w == "delete" || w == "append" || w == "prepend" || w == "reorder") {
      list_op = w;
      p_ += w.size();
      Ws();
      w = PeekWord();
    }
    bool custom = false;
    if (w == "custom") {
      custom = true;
      p_ += w.size();
      Ws();
      w = PeekWord();
    }
    std::int64_t variability = 0;
    bool varying_kw = false;
    if (w == "uniform" || w == "config" || w == "varying") {
      variability = w == "varying" ? 0 : 1;
      varying_kw = w == "varying";
      p_ += w.size();
      Ws();
      w = PeekWord();
    }
    if (w.empty()) return FailAt(start, "expected a property, prim or '}'");
    if (w == "rel") {
      p_ += w.size();
      return Relationship(prim, list_op, custom);
    }
    (void)varying_kw;
    return Attribute(prim, list_op, custom, variability);
  }

  bool PropertyName(std::string* name) {
    Ws();
    const std::size_t at = p_;
    if (!Ident(name, true)) return false;
    // The name grammar allows keywords such as "default"; nothing else to check here.
    if (name->empty()) return FailAt(at, "expected a property name");
    return true;
  }

  // Optional ".connect" / ".timeSamples" / ".spline" / ".default" suffix.
  std::string Suffix() {
    if (Peek() != '.') return {};
    const std::size_t save = p_;
    ++p_;
    const std::string w = PeekWord();
    if (w == "connect" || w == "timeSamples" || w == "spline" || w == "default") {
      p_ += w.size();
      return w;
    }
    p_ = save;
    return {};
  }

  Spec* PropertySpec(const std::string& prim, const std::string& name, SpecForm form) {
    AddChild(&doc_->specs[index_[prim]], "properties", name);
    return GetSpec(prim + "." + name, form);
  }

  bool Relationship(const std::string& prim, const std::string& list_op, bool custom) {
    std::string name;
    if (!PropertyName(&name)) return false;
    const std::string suffix = Suffix();
    const std::string path = prim + "." + name;
    Spec* spec = PropertySpec(prim, name, SpecForm::Relationship);
    SetField(spec, "variability", Scalar(ValueType::Variability, 1));
    if (custom) SetField(spec, "custom", Scalar(ValueType::Bool, 1));
    const std::string saved = anchor_;
    anchor_ = path;
    const std::size_t save = p_;
    Ws();
    if (Peek() == '=') {
      ++p_;
      if (suffix == "default") {
        std::string target;
        if (!AbsPath(&target)) return false;
        Value v;
        v.type = ValueType::PathVector;
        v.strings.push_back(std::move(target));
        SetField(&doc_->specs[index_[path]], "default", std::move(v));
      } else if (!ApplyListOp(&doc_->specs[index_[path]], "targetPaths", ValueType::PathListOp, list_op)) {
        return false;
      }
    } else {
      p_ = save;
      if (!list_op.empty()) return Fail("list-op relationship statements need '= ...'");
    }
    if (!MetadataBlock(&doc_->specs[index_[path]], Block::Relationship)) return false;
    anchor_ = saved;
    return true;
  }

  bool Attribute(const std::string& prim, const std::string& list_op, bool custom, std::int64_t variability) {
    std::string type_name;
    ValueType t = ValueType::Invalid;
    bool is_array = false, opaque = false;
    if (!TypeName(&type_name, &t, &is_array, &opaque)) return false;
    std::string name;
    if (!PropertyName(&name)) return false;
    const std::string suffix = Suffix();
    const std::string path = prim + "." + name;
    const bool existed = index_.count(path) != 0;
    Spec* spec = PropertySpec(prim, name, SpecForm::Attribute);
    if (!existed || suffix.empty()) {
      SetField(spec, "custom", Scalar(ValueType::Bool, custom ? 1 : 0));
      SetField(spec, "typeName", Str(ValueType::Token, type_name));
      SetField(spec, "variability", Scalar(ValueType::Variability, variability));
    }
    const std::string saved = anchor_;
    anchor_ = path;
    if (!list_op.empty() && suffix != "connect") return Fail("list ops apply to '.connect' statements only");
    const std::size_t save = p_;
    Ws();
    const bool has_value = Peek() == '=';
    if (has_value) ++p_;
    if (suffix == "connect") {
      if (!has_value) return Fail("expected '=' after .connect");
      if (!ApplyListOp(&doc_->specs[index_[path]], "connectionPaths", ValueType::PathListOp, list_op)) return false;
    } else if (suffix == "timeSamples") {
      if (!has_value) return Fail("expected '=' after .timeSamples");
      if (!TimeSampleMap(path, t, is_array, opaque)) return false;
    } else if (suffix == "spline") {
      if (!has_value) return Fail("expected '=' after .spline");
      Value v;
      if (!SplineBody(type_name, is_array, &v)) return false;
      SetField(&doc_->specs[index_[path]], "spline", std::move(v));
    } else if (has_value) {
      Ws();
      Value v;
      if (opaque) {
        if (!EatWord("None")) return Fail("opaque attributes can only be assigned None");
        v.type = ValueType::ValueBlock;
      } else if (t == ValueType::Dictionary && !is_array && Peek() == '{') {
        v.type = ValueType::Dictionary;
        v.dictionary = std::make_shared<Dictionary>();
        if (!DictionaryBody(v.dictionary.get())) return false;
      } else {
        Raw r;
        if (!RawValue(&r)) return false;
        if (!Typed(t, is_array, r, &v)) return false;
      }
      SetField(&doc_->specs[index_[path]], "default", std::move(v));
    } else {
      p_ = save;
    }
    if (!MetadataBlock(&doc_->specs[index_[path]], Block::Attribute)) return false;
    anchor_ = saved;
    return true;
  }

  bool TimeSampleMap(const std::string& path, ValueType t, bool is_array, bool opaque) {
    if (!Expect('{')) return false;
    auto ts = std::make_shared<TimeSamples>();
    std::map<double, Value> samples;
    for (;;) {
      Seps();
      if (Eat('}')) break;
      Raw tr;
      if (!RawValue(&tr)) return false;
      double time = 0;
      if (!ToReal(tr, &time)) return false;
      if (!Expect(':')) return false;
      Raw vr;
      if (!RawValue(&vr)) return false;
      Value v;
      if (opaque) {
        if (vr.kind != Raw::Ident || vr.text != "None") return FailAt(vr.pos, "opaque attributes can only hold None");
        v.type = ValueType::ValueBlock;
      } else if (!Typed(t, is_array, vr, &v)) {
        return false;
      }
      samples[time] = std::move(v);
      if (Eat(',')) continue;
      if (!Expect('}')) return false;
      break;
    }
    for (auto& kv : samples) {
      ts->times.push_back(kv.first);
      ts->values.push_back(std::move(kv.second));
    }
    Value v;
    v.type = ValueType::TimeSamples;
    v.time_samples = std::move(ts);
    SetField(&doc_->specs[index_[path]], "timeSamples", std::move(v));
    return true;
  }

  // ---- splines (16.2.13) ----

  bool SplineNumber(double* out) {
    std::string text;
    if (!NumberText(&text)) return false;
    *out = std::strtod(text.c_str(), nullptr);
    return true;
  }

  // "(slope)", "(width, slope)" or either followed by ", <algorithm>".
  bool SplineTangent(double* width, double* slope, SplineTangentAlgorithm* algo) {
    if (!Expect('(')) return false;
    std::vector<double> nums;
    *algo = SplineTangentAlgorithm::None;
    for (;;) {
      Ws();
      const std::string w = PeekWord();
      if (!w.empty() && w != "inf" && w != "nan") {
        if (w == "autoEase") *algo = SplineTangentAlgorithm::AutoEase;
        else if (w == "custom") *algo = SplineTangentAlgorithm::Custom;
        else return Fail("unknown tangent algorithm '" + w + "'");
        p_ += w.size();
        break;
      }
      double d = 0;
      if (!SplineNumber(&d)) return false;
      nums.push_back(d);
      if (!Eat(',')) break;
    }
    if (!Expect(')')) return false;
    if (nums.size() == 1) {
      *width = 0;
      *slope = nums[0];
    } else if (nums.size() == 2) {
      *width = nums[0];
      *slope = nums[1];
    } else {
      return Fail("a spline tangent has one or two numbers");
    }
    return true;
  }

  bool SplineExtrapolation(SplineExtrap* mode, double* slope) {
    Ws();
    const std::string w = PeekWord();
    p_ += w.size();
    if (w == "none") *mode = SplineExtrap::ValueBlock;
    else if (w == "held") *mode = SplineExtrap::Held;
    else if (w == "linear") *mode = SplineExtrap::Linear;
    else if (w == "sloped") {
      *mode = SplineExtrap::Sloped;
      if (!Expect('(') || !SplineNumber(slope) || !Expect(')')) return false;
    } else if (w == "loop") {
      Ws();
      const std::string l = PeekWord();
      p_ += l.size();
      if (l == "repeat") *mode = SplineExtrap::LoopRepeat;
      else if (l == "reset") *mode = SplineExtrap::LoopReset;
      else if (l == "oscillate") *mode = SplineExtrap::LoopOscillate;
      else return Fail("expected repeat, reset or oscillate after 'loop'");
    } else {
      return Fail("unknown spline extrapolation '" + w + "'");
    }
    return true;
  }

  bool SplineBody(const std::string& type_name, bool is_array, Value* out) {
    Spline s;
    if (is_array || !SplineValueTypeFor(type_name, &s.value_type, &s.time_valued))
      return Fail("splines need a double, float, half or timecode attribute");
    if (!Expect('{')) return false;
    for (;;) {
      Ws();
      if (Eat('}')) break;
      if (AtEnd()) return Fail("unterminated spline");
      const std::string w = PeekWord();
      if (w == "bezier" || w == "hermite") {
        p_ += w.size();
        s.hermite = w == "hermite";
      } else if (w == "pre" || w == "post") {
        p_ += w.size();
        if (!Expect(':')) return false;
        if (w == "pre" ? !SplineExtrapolation(&s.pre_extrap, &s.pre_slope)
                       : !SplineExtrapolation(&s.post_extrap, &s.post_slope))
          return false;
      } else if (w == "loop") {
        p_ += w.size();
        double n[5];
        if (!Expect(':') || !Expect('(')) return false;
        for (int i = 0; i < 5; ++i) {
          if (i && !Expect(',')) return false;
          if (!SplineNumber(&n[i])) return false;
        }
        if (!Expect(')')) return false;
        s.has_inner_loop = true;
        s.loop_start = n[0];
        s.loop_end = n[1];
        s.num_pre_loops = static_cast<std::int32_t>(n[2]);
        s.num_post_loops = static_cast<std::int32_t>(n[3]);
        s.loop_value_offset = n[4];
      } else {
        SplineKnot k;
        double v = 0;
        if (!SplineNumber(&k.time) || !Expect(':') || !SplineNumber(&v)) return false;
        k.value = v;
        if (Eat('&')) {
          k.dual_valued = true;
          k.pre_value = v;
          if (!SplineNumber(&k.value)) return false;
        }
        while (Eat(';')) {
          Ws();
          if (Peek() == '{') {
            auto d = std::make_shared<Dictionary>();
            if (!DictionaryBody(d.get())) return false;
            k.custom_data = d->keys.empty() ? nullptr : d;
            continue;
          }
          const std::string pw = PeekWord();
          p_ += pw.size();
          // OpenUSD keeps custom data only when no tangent item follows it.
          k.custom_data = nullptr;
          if (pw == "pre") {
            if (!SplineTangent(&k.pre_width, &k.pre_slope, &k.pre_algorithm)) return false;
          } else if (pw == "post") {
            Ws();
            const std::string m = PeekWord();
            p_ += m.size();
            if (m == "none") k.next_interp = SplineInterp::ValueBlock;
            else if (m == "held") k.next_interp = SplineInterp::Held;
            else if (m == "linear") k.next_interp = SplineInterp::Linear;
            else if (m == "curve") k.next_interp = SplineInterp::Curve;
            else return Fail("unknown spline interpolation '" + m + "'");
            Ws();
            if (Peek() == '(' && !SplineTangent(&k.post_width, &k.post_slope, &k.post_algorithm)) return false;
          } else {
            return Fail("expected pre, post or a dictionary in a spline knot");
          }
        }
        // The first knot authored at a time wins.
        const bool dup = std::any_of(s.knots.begin(), s.knots.end(), [&](const SplineKnot& o) { return o.time == k.time; });
        if (!dup) s.knots.push_back(std::move(k));
      }
      if (Eat(',')) continue;
      Ws();
      if (Peek() != '}') return Fail("expected ',' or '}' in spline");
    }
    std::stable_sort(s.knots.begin(), s.knots.end(), [](const SplineKnot& a, const SplineKnot& b) { return a.time < b.time; });
    if (s.value_type != SplineValueType::Double) {
      auto round = [&](double* v) {
        *v = s.value_type == SplineValueType::Float ? static_cast<double>(static_cast<float>(*v)) : RoundToHalf(*v);
      };
      for (auto& k : s.knots) {
        round(&k.value);
        round(&k.pre_value);
        round(&k.pre_slope);
        round(&k.post_slope);
      }
    }
    UpdateSplineTangents(&s);
    *out = EncodeSpline(s);
    return true;
  }

  bool SkipBraces() {
    if (!Expect('{')) return false;
    int depth = 1;
    while (!AtEnd() && depth > 0) {
      const char c = s_[p_];
      if (c == '"' || c == '\'') {
        std::string ignored;
        if (!StringLit(&ignored)) return false;
        continue;
      }
      if (c == '{') ++depth;
      if (c == '}') --depth;
      ++p_;
    }
    if (depth) return Fail("unterminated block");
    return true;
  }

  std::string_view s_;
  std::size_t p_ = 0;
  CrateDocument* doc_;
  std::vector<std::string>* warnings_;
  UsdaImportOptions opt_;
  std::unordered_map<std::string, std::size_t> index_;
  std::string anchor_ = "/";
  int depth_ = 0;
  std::string error_;
  std::size_t error_pos_ = 0;
};

// ---- equivalence -------------------------------------------------------------------------

const Value& Unwrap(const Value& v) {
  if (v.type == ValueType::Value && v.inner) return Unwrap(*v.inner);
  return v;
}

bool RealsEqual(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::isnan(a[i]) && std::isnan(b[i])) continue;
    if (a[i] != b[i]) return false;
  }
  return true;
}

bool DictsEqual(const Dictionary* a, const Dictionary* b) {
  const std::size_t na = a ? a->keys.size() : 0, nb = b ? b->keys.size() : 0;
  if (na != nb) return false;
  for (std::size_t i = 0; i < na; ++i) {
    auto it = std::find(b->keys.begin(), b->keys.end(), a->keys[i]);
    if (it == b->keys.end()) return false;
    if (!ValuesEqual(a->values[i], b->values[static_cast<std::size_t>(it - b->keys.begin())])) return false;
  }
  return true;
}

bool RefsEqual(const std::vector<Reference>& a, const std::vector<Reference>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].asset_path != b[i].asset_path || a[i].prim_path != b[i].prim_path ||
        a[i].layer_offset.offset != b[i].layer_offset.offset || a[i].layer_offset.scale != b[i].layer_offset.scale ||
        !DictsEqual(a[i].custom_data.get(), b[i].custom_data.get())) {
      return false;
    }
  }
  return true;
}

// List-op item lists: an absent list equals an empty one.
bool ItemsEqual(const Value& a, const Value& b) {
  return a.ints == b.ints && a.uints == b.uints && a.strings == b.strings && RealsEqual(a.reals, b.reals) &&
         RefsEqual(a.references, b.references) && DictsEqual(a.dictionary.get(), b.dictionary.get());
}

std::vector<std::pair<std::string, std::string>> Pairs(const Value& v) {
  std::vector<std::pair<std::string, std::string>> out;
  for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) out.emplace_back(v.strings[i], v.strings[i + 1]);
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace

bool ValuesEqual(const Value& a_in, const Value& b_in) {
  const Value& a = Unwrap(a_in);
  const Value& b = Unwrap(b_in);
  // A single Payload (older crate files) equals an explicit one-item payload list op.
  if (a.type == ValueType::Payload && b.type == ValueType::PayloadListOp) return ValuesEqual(b, a);
  if (a.type == ValueType::PayloadListOp && b.type == ValueType::Payload) {
    return a.list_op && a.list_op->header == (ListOp::kMakeExplicit | ListOp::kHasExplicitItems) &&
           RefsEqual(a.list_op->explicit_items.references, b.references);
  }
  if (a.type != b.type) return false;
  switch (a.type) {
    case ValueType::Dictionary: return DictsEqual(a.dictionary.get(), b.dictionary.get());
    case ValueType::VariantSelectionMap:
    case ValueType::Relocates: return Pairs(a) == Pairs(b);
    case ValueType::TimeSamples: {
      if (!a.time_samples || !b.time_samples) return a.time_samples == b.time_samples;
      if (!RealsEqual(a.time_samples->times, b.time_samples->times)) return false;
      if (a.time_samples->values.size() != b.time_samples->values.size()) return false;
      for (std::size_t i = 0; i < a.time_samples->values.size(); ++i) {
        if (!ValuesEqual(a.time_samples->values[i], b.time_samples->values[i])) return false;
      }
      return true;
    }
    case ValueType::UnregisteredValue:
      if (a.inner && b.inner) return ValuesEqual(*a.inner, *b.inner);
      return !a.inner && !b.inner;
    default: break;
  }
  if (IsListOpType(a.type) || a.type == ValueType::UnregisteredValueListOp) {
    if (!a.list_op || !b.list_op) return a.list_op == b.list_op;
    const ListOp& x = *a.list_op;
    const ListOp& y = *b.list_op;
    if (x.header != y.header) return false;
    return ItemsEqual(x.explicit_items, y.explicit_items) && ItemsEqual(x.added_items, y.added_items) &&
           ItemsEqual(x.prepended_items, y.prepended_items) && ItemsEqual(x.appended_items, y.appended_items) &&
           ItemsEqual(x.deleted_items, y.deleted_items) && ItemsEqual(x.ordered_items, y.ordered_items);
  }
  if (a.type != ValueType::StringVector && a.type != ValueType::TokenVector && a.type != ValueType::PathVector &&
      a.type != ValueType::DoubleVector && a.type != ValueType::LayerOffsetVector && a.is_array != b.is_array) {
    return false;
  }
  if (a.layer_offsets.size() != b.layer_offsets.size()) return false;
  for (std::size_t i = 0; i < a.layer_offsets.size(); ++i) {
    if (a.layer_offsets[i].offset != b.layer_offsets[i].offset || a.layer_offsets[i].scale != b.layer_offsets[i].scale) return false;
  }
  return ItemsEqual(a, b) && a.bytes == b.bytes;
}

namespace {

// Value a reader assumes when a field is absent, for fields writers commonly omit.
bool FallbackFor(const Spec& spec, const std::string& field, Value* out) {
  *out = Value{};
  if (field == "custom" && (spec.form == SpecForm::Attribute || spec.form == SpecForm::Relationship)) {
    out->type = ValueType::Bool;
    out->ints.push_back(0);
    return true;
  }
  if (field == "variability" && (spec.form == SpecForm::Attribute || spec.form == SpecForm::Relationship)) {
    out->type = ValueType::Variability;
    out->ints.push_back(spec.form == SpecForm::Relationship ? 1 : 0);
    return true;
  }
  if (field == "specifier" && spec.form == SpecForm::Prim) {
    out->type = ValueType::Specifier;
    out->ints.push_back(1);
    return true;
  }
  if (field == "subLayerOffsets" && spec.form == SpecForm::Layer) {
    out->type = ValueType::LayerOffsetVector;
    const Value* subs = spec.FindField("subLayers");
    out->layer_offsets.resize(subs ? subs->strings.size() : 0);
    return true;
  }
  if (field == "primChildren" || field == "properties" || field == "variantSetChildren" || field == "variantChildren") {
    out->type = ValueType::TokenVector;
    return true;
  }
  return false;
}

}  // namespace

bool DocumentsEquivalent(const CrateDocument& a, const CrateDocument& b, std::string* diff) {
  auto say = [&](const std::string& s) {
    if (diff) *diff = s;
    return false;
  };
  std::map<std::string, const Spec*> ma, mb;
  for (const auto& s : a.specs) ma[s.path] = &s;
  for (const auto& s : b.specs) mb[s.path] = &s;
  for (const auto& kv : ma) {
    auto it = mb.find(kv.first);
    if (it == mb.end()) return say("spec " + kv.first + " only in the first document");
    const Spec& x = *kv.second;
    const Spec& y = *it->second;
    if (x.form != y.form) return say("spec " + kv.first + " differs in form");
    for (const auto& f : x.fields) {
      const Value* other = y.FindField(f.name);
      Value fallback;
      if (!other && FallbackFor(y, f.name, &fallback)) other = &fallback;
      if (!other) return say(kv.first + ": field '" + f.name + "' only in the first document");
      if (!ValuesEqual(f.value, *other)) {
        return say(kv.first + ": field '" + f.name + "' differs: " + FormatValue(f.value) + " vs " + FormatValue(*other));
      }
    }
    for (const auto& f : y.fields) {
      if (x.FindField(f.name)) continue;
      Value fallback;
      if (FallbackFor(x, f.name, &fallback) && ValuesEqual(fallback, f.value)) continue;
      return say(kv.first + ": field '" + f.name + "' only in the second document");
    }
  }
  for (const auto& kv : mb) {
    if (!ma.count(kv.first)) return say("spec " + kv.first + " only in the second document");
  }
  return true;
}

bool ImportUsda(std::string_view text, CrateDocument* out, UsdaImportError* err, std::vector<std::string>* warnings,
                const UsdaImportOptions& options) {
  if (!out) return false;
  CrateDocument doc;
  doc.version = CrateVersion{0, 8, 0};
  Parser p(text, &doc, warnings, options);
  if (!p.Run(err)) return false;
  *out = std::move(doc);
  return true;
}

bool ImportUsdaFile(const std::string& path, CrateDocument* out, UsdaImportError* err, std::vector<std::string>* warnings,
                    const UsdaImportOptions& options) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    if (err) err->message = "cannot open " + path;
    return false;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  return ImportUsda(ss.str(), out, err, warnings, options);
}

}  // namespace freeusd::usdc

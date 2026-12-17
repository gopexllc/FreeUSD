/* SPDX-License-Identifier: MIT */

#include "freeusd/usdc/spline.hpp"
#include "freeusd/usdc/usdaImport.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace freeusd::usdc {

namespace {

double HalfToDouble(std::uint16_t h) {
  const int sign = (h >> 15) & 1;
  const int exp = (h >> 10) & 0x1F;
  const int mant = h & 0x3FF;
  double v;
  if (exp == 0) v = std::ldexp(static_cast<double>(mant), -24);
  else if (exp == 31) v = mant ? std::nan("") : INFINITY;
  else v = std::ldexp(static_cast<double>(mant | 0x400), exp - 25);
  return sign ? -v : v;
}

std::uint16_t DoubleToHalf(double d) {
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

std::string TimeKey(double t) {
  std::ostringstream key;
  key.precision(17);
  key << t;
  return key.str();
}

class BlobReader {
 public:
  explicit BlobReader(const std::vector<std::uint8_t>& b) : b_(b) {}
  bool U8(std::uint8_t* v) {
    if (p_ + 1 > b_.size()) return false;
    *v = b_[p_++];
    return true;
  }
  template <typename T>
  bool Pod(T* v) {
    if (p_ + sizeof(T) > b_.size()) return false;
    std::memcpy(v, b_.data() + p_, sizeof(T));
    p_ += sizeof(T);
    return true;
  }
  bool Typed(SplineValueType t, double* v) {
    switch (t) {
      case SplineValueType::Double: return Pod(v);
      case SplineValueType::Float: {
        float f;
        if (!Pod(&f)) return false;
        *v = f;
        return true;
      }
      case SplineValueType::Half: {
        std::uint16_t h;
        if (!Pod(&h)) return false;
        *v = HalfToDouble(h);
        return true;
      }
    }
    return false;
  }
  bool Done() const { return p_ == b_.size(); }

 private:
  const std::vector<std::uint8_t>& b_;
  std::size_t p_ = 0;
};

class BlobWriter {
 public:
  void U8(std::uint8_t v) { b_.push_back(v); }
  template <typename T>
  void Pod(T v) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    b_.insert(b_.end(), p, p + sizeof(T));
  }
  void Typed(SplineValueType t, double v) {
    switch (t) {
      case SplineValueType::Double: Pod(v); break;
      case SplineValueType::Float: Pod(static_cast<float>(v)); break;
      case SplineValueType::Half: Pod(DoubleToHalf(v)); break;
    }
  }
  std::vector<std::uint8_t> b_;
};

bool Fail(std::string* err, const std::string& msg) {
  if (err) *err = msg;
  return false;
}

// ---- evaluation ------------------------------------------------------------------------

double PreOrValue(const SplineKnot& k) { return k.dual_valued ? k.pre_value : k.value; }

// Value on a curve segment from k0 to k1 at time t (k0.time <= t <= k1.time).
double CurveValue(const SplineKnot& k0, const SplineKnot& k1, bool hermite, double t) {
  const double len = k1.time - k0.time;
  const double v0 = k0.value;
  const double v1 = PreOrValue(k1);
  double w0 = hermite ? len / 3 : k0.post_width;
  double w1 = hermite ? len / 3 : k1.pre_width;
  double a = w0 / len, b = w1 / len;
  if (a < 0) a = 0;
  if (b < 0) b = 0;
  // Time must increase along the segment. When the tangents make it double back, both
  // widths shrink by the same factor until the curve just stops regressing.
  {
    const double A = 3 * a + 3 * b - 2;
    const double B = 2 - 4 * a - 2 * b;
    const double D = a * a + b * b + a * b - 2 * a - 2 * b + 1;
    if (A > 0 && D > 0) {
      const double u = -B / (2 * A);
      if (u > 0 && u < 1) {
        // Stop just short of the limit, as OpenUSD does.
        const double k = ((a + b) + std::sqrt(a * b)) / (a * a + a * b + b * b) * (1 - 1e-5);
        a *= k;
        b *= k;
      }
    }
  }
  w0 = a * len;
  w1 = b * len;
  const double y0 = v0, y1 = v0 + k0.post_slope * w0, y2 = v1 - k1.pre_slope * w1, y3 = v1;
  const double x = (t - k0.time) / len;
  const double x1 = a, x2 = 1 - b;
  auto X = [&](double u) {
    const double m = 1 - u;
    return 3 * m * m * u * x1 + 3 * m * u * u * x2 + u * u * u;
  };
  auto dX = [&](double u) {
    const double m = 1 - u;
    return 3 * m * m * x1 + 6 * m * u * (x2 - x1) + 3 * u * u * (1 - x2);
  };
  double u;
  if (hermite) {
    u = x;
  } else {
    double lo = 0, hi = 1;
    u = x;
    for (int i = 0; i < 100; ++i) {
      const double f = X(u) - x;
      if (f == 0) break;
      if (f < 0) lo = u;
      else hi = u;
      const double d = dX(u);
      double nu = d > 0 ? u - f / d : (lo + hi) / 2;
      if (!(nu > lo && nu < hi)) nu = (lo + hi) / 2;
      if (std::fabs(nu - u) < 1e-17) {
        u = nu;
        break;
      }
      u = nu;
      if (hi - lo < 1e-16) break;
    }
  }
  const double m = 1 - u;
  return m * m * m * y0 + 3 * m * m * u * y1 + 3 * m * u * u * y2 + u * u * u * y3;
}

// Interior evaluation for first <= t <= last.
bool Interior(const std::vector<SplineKnot>& k, bool hermite, double t, bool pre, double* out) {
  const std::size_t n = k.size();
  auto it = std::upper_bound(k.begin(), k.end(), t, [](double v, const SplineKnot& x) { return v < x.time; });
  std::size_t i = static_cast<std::size_t>(it - k.begin());  // first knot with time > t
  if (i == 0) return false;
  --i;  // k[i].time <= t
  if (k[i].time == t) {
    if (!pre || i == 0) {
      // A knot that starts a value-block segment has no value of its own (except as the
      // last knot, whose value extrapolation decides).
      if (k[i].next_interp == SplineInterp::ValueBlock && i + 1 < n) return false;
      *out = k[i].value;
      return true;
    }
    const SplineKnot& p = k[i - 1];
    switch (p.next_interp) {
      case SplineInterp::ValueBlock: return false;
      case SplineInterp::Held: *out = p.value; return true;
      default: *out = PreOrValue(k[i]); return true;
    }
  }
  if (i + 1 >= n) {
    *out = k[i].value;
    return true;
  }
  const SplineKnot& a = k[i];
  const SplineKnot& b = k[i + 1];
  switch (a.next_interp) {
    case SplineInterp::ValueBlock: return false;
    case SplineInterp::Held: *out = a.value; return true;
    case SplineInterp::Linear: {
      const double f = (t - a.time) / (b.time - a.time);
      *out = a.value + (PreOrValue(b) - a.value) * f;
      return true;
    }
    case SplineInterp::Curve: *out = CurveValue(a, b, hermite, t); return true;
  }
  return false;
}

// Knots with the inner loop (if any) written out: the prototype [start, end) is copied
// num_pre_loops times before and num_post_loops times after itself, each copy offset in value
// by loop_value_offset, and closed by a copy of the start knot. Knots in the copied regions
// are hidden.
std::vector<SplineKnot> Baked(const Spline& s) {
  if (!s.has_inner_loop) return s.knots;
  const double start = s.loop_start, end = s.loop_end;
  const double period = end - start;
  if (!(period > 0) || s.num_pre_loops < 0 || s.num_post_loops < 0) return s.knots;
  if (s.num_pre_loops == 0 && s.num_post_loops == 0) return s.knots;
  const SplineKnot* start_knot = nullptr;
  std::vector<SplineKnot> proto;
  for (const auto& k : s.knots) {
    if (k.time == start) start_knot = &k;
    if (k.time >= start && k.time < end) proto.push_back(k);
  }
  if (!start_knot) return s.knots;
  const double lo = start - s.num_pre_loops * period;
  const double hi = end + s.num_post_loops * period;
  std::vector<SplineKnot> out;
  for (const auto& k : s.knots) {
    if (k.time < lo) {
      out.push_back(k);
    }
  }
  for (int i = -s.num_pre_loops; i <= s.num_post_loops; ++i) {
    for (std::size_t j = 0; j < proto.size(); ++j) {
      SplineKnot k = proto[j];
      k.time += i * period;
      k.value += i * s.loop_value_offset;
      k.pre_value += i * s.loop_value_offset;
      out.push_back(std::move(k));
    }
  }
  SplineKnot last = *start_knot;
  last.time = hi;
  last.value += (s.num_post_loops + 1) * s.loop_value_offset;
  last.pre_value += (s.num_post_loops + 1) * s.loop_value_offset;
  out.push_back(std::move(last));
  for (const auto& k : s.knots) {
    if (k.time > hi) {
      out.push_back(k);
    }
  }
  return out;
}

double EdgeSlope(const std::vector<SplineKnot>& k, bool post) {
  const std::size_t n = k.size();
  if (n < 2) return 0;
  if (!post) {
    if (k[0].dual_valued) return 0;
    switch (k[0].next_interp) {
      case SplineInterp::Linear: return (PreOrValue(k[1]) - k[0].value) / (k[1].time - k[0].time);
      case SplineInterp::Curve: return k[0].post_slope;
      default: return 0;
    }
  }
  if (k[n - 1].dual_valued) return 0;
  switch (k[n - 2].next_interp) {
    case SplineInterp::Linear: return (PreOrValue(k[n - 1]) - k[n - 2].value) / (k[n - 1].time - k[n - 2].time);
    case SplineInterp::Curve: return k[n - 1].pre_slope;
    default: return 0;
  }
}

}  // namespace

bool SplineValueTypeFor(const std::string& type_name, SplineValueType* out, bool* time_valued) {
  bool tv = false;
  SplineValueType t;
  if (type_name == "double") t = SplineValueType::Double;
  else if (type_name == "float") t = SplineValueType::Float;
  else if (type_name == "half") t = SplineValueType::Half;
  else if (type_name == "timecode") {
    t = SplineValueType::Double;
    tv = true;
  } else {
    return false;
  }
  if (out) *out = t;
  if (time_valued) *time_valued = tv;
  return true;
}

bool DecodeSpline(const Value& value, Spline* out, std::string* err) {
  if (value.type != ValueType::Splines) return Fail(err, "not a spline value");
  *out = Spline{};
  if (value.bytes.empty()) return true;
  BlobReader r(value.bytes);
  std::uint8_t b0 = 0, b1 = 0;
  if (!r.U8(&b0) || !r.U8(&b1)) return Fail(err, "truncated spline header");
  const int version = b0 & 0x0F;
  if (version < 1 || version > 3) return Fail(err, "unsupported spline version " + std::to_string(version));
  out->time_valued = (b0 & 0x40) != 0;
  int type = (b0 & 0x30) >> 4;
  if (type == 0 && out->time_valued) type = static_cast<int>(SplineValueType::Double);
  if (type < 1 || type > 3) return Fail(err, "unsupported spline value type");
  out->value_type = static_cast<SplineValueType>(type);
  out->hermite = (b0 & 0x80) != 0;
  const int pre = b1 & 0x07, post = (b1 >> 3) & 0x07;
  if (pre > 6 || post > 6) return Fail(err, "bad spline extrapolation");
  out->pre_extrap = static_cast<SplineExtrap>(pre);
  out->post_extrap = static_cast<SplineExtrap>(post);
  out->has_inner_loop = (b1 & 0x40) != 0;
  if (version >= 3) {
    std::uint8_t b2 = 0;  // reserved in version 3
    if (!r.U8(&b2)) return Fail(err, "truncated spline header");
  }
  if (out->pre_extrap == SplineExtrap::Sloped && !r.Pod(&out->pre_slope)) return Fail(err, "truncated spline");
  if (out->post_extrap == SplineExtrap::Sloped && !r.Pod(&out->post_slope)) return Fail(err, "truncated spline");
  if (out->has_inner_loop) {
    if (!r.Pod(&out->loop_start) || !r.Pod(&out->loop_end) || !r.Pod(&out->num_pre_loops) ||
        !r.Pod(&out->num_post_loops) || !r.Pod(&out->loop_value_offset))
      return Fail(err, "truncated spline loop");
  }
  std::uint32_t count = 0;
  if (!r.Pod(&count)) return Fail(err, "truncated spline");
  if (count > value.bytes.size()) return Fail(err, "bad spline knot count");
  out->knots.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    SplineKnot k;
    std::uint8_t flags = 0;
    if (!r.U8(&flags) || !r.Pod(&k.time) || !r.Typed(out->value_type, &k.value)) return Fail(err, "truncated knot");
    k.dual_valued = (flags & 0x01) != 0;
    k.next_interp = static_cast<SplineInterp>((flags >> 1) & 0x03);
    if (k.dual_valued && !r.Typed(out->value_type, &k.pre_value)) return Fail(err, "truncated knot");
    if (!out->hermite && (!r.Pod(&k.pre_width) || !r.Pod(&k.post_width))) return Fail(err, "truncated knot");
    if (!r.Typed(out->value_type, &k.pre_slope) || !r.Typed(out->value_type, &k.post_slope))
      return Fail(err, "truncated knot");
    if (version >= 2) {
      std::uint8_t algo = 0;
      if (!r.U8(&algo)) return Fail(err, "truncated knot");
      k.pre_algorithm = static_cast<SplineTangentAlgorithm>(std::min(algo & 0x0F, 2));
      k.post_algorithm = static_cast<SplineTangentAlgorithm>(std::min(algo >> 4, 2));
    }
    out->knots.push_back(std::move(k));
  }
  if (value.dictionary) {
    for (std::size_t i = 0; i < value.dictionary->keys.size(); ++i) {
      const double t = std::strtod(value.dictionary->keys[i].c_str(), nullptr);
      const Value& d = value.dictionary->values[i];
      for (auto& k : out->knots) {
        if (k.time == t && d.dictionary) k.custom_data = d.dictionary;
      }
    }
  }
  return true;
}

Value EncodeSpline(const Spline& s) {
  Value v;
  v.type = ValueType::Splines;
  v.dictionary = std::make_shared<Dictionary>();
  std::vector<const SplineKnot*> knots;
  for (const auto& k : s.knots) knots.push_back(&k);
  std::stable_sort(knots.begin(), knots.end(), [](const SplineKnot* a, const SplineKnot* b) { return a->time < b->time; });
  // Version 1: the original layout; 2 adds tangent algorithms (crate 0.13); 3 adds
  // time-valued splines (crate 0.15), stored with value type 0 and a reserved header byte.
  const int version = s.time_valued ? 3 : SplineNeedsUsda11(s) ? 2 : 1;
  const bool v2 = version >= 2;
  const int type = s.time_valued ? 0 : static_cast<int>(s.value_type);
  BlobWriter w;
  w.U8(static_cast<std::uint8_t>(version | (type << 4) | (s.time_valued ? 0x40 : 0) | (s.hermite ? 0x80 : 0)));
  w.U8(static_cast<std::uint8_t>(static_cast<int>(s.pre_extrap) | (static_cast<int>(s.post_extrap) << 3) |
                                 (s.has_inner_loop ? 0x40 : 0)));
  if (version >= 3) w.U8(0);
  if (s.pre_extrap == SplineExtrap::Sloped) w.Pod(s.pre_slope);
  if (s.post_extrap == SplineExtrap::Sloped) w.Pod(s.post_slope);
  if (s.has_inner_loop) {
    w.Pod(s.loop_start);
    w.Pod(s.loop_end);
    w.Pod(s.num_pre_loops);
    w.Pod(s.num_post_loops);
    w.Pod(s.loop_value_offset);
  }
  w.Pod(static_cast<std::uint32_t>(knots.size()));
  for (const SplineKnot* k : knots) {
    w.U8(static_cast<std::uint8_t>((k->dual_valued ? 1 : 0) | (static_cast<int>(k->next_interp) << 1)));
    w.Pod(k->time);
    w.Typed(s.value_type, k->value);
    if (k->dual_valued) w.Typed(s.value_type, k->pre_value);
    if (!s.hermite) {
      w.Pod(k->pre_width);
      w.Pod(k->post_width);
    }
    w.Typed(s.value_type, k->pre_slope);
    w.Typed(s.value_type, k->post_slope);
    if (v2) w.U8(static_cast<std::uint8_t>(static_cast<int>(k->pre_algorithm) | (static_cast<int>(k->post_algorithm) << 4)));
    if (k->custom_data && !k->custom_data->keys.empty()) {
      Value d;
      d.type = ValueType::Dictionary;
      d.dictionary = k->custom_data;
      v.dictionary->keys.push_back(TimeKey(k->time));
      v.dictionary->values.push_back(std::move(d));
    }
  }
  v.bytes = std::move(w.b_);
  return v;
}

bool SplineNeedsUsda11(const Spline& s) {
  for (const auto& k : s.knots) {
    if (k.pre_algorithm != SplineTangentAlgorithm::None || k.post_algorithm != SplineTangentAlgorithm::None) return true;
  }
  return false;
}

bool EvaluateSpline(const Spline& s, double t, double* out, bool pre) {
  const std::vector<SplineKnot> k = Baked(s);
  if (k.empty() || std::isnan(t)) return false;
  const double first = k.front().time, last = k.back().time;
  const bool before = t < first || (pre && t == first);
  const bool after = !before && (t > last || (t == last && !pre));
  if (!before && !after) return Interior(k, s.hermite, t, pre, out);
  const SplineExtrap mode = before ? s.pre_extrap : s.post_extrap;
  const SplineKnot& edge = before ? k.front() : k.back();
  const double base = before ? PreOrValue(edge) : edge.value;
  switch (mode) {
    case SplineExtrap::ValueBlock: return false;
    case SplineExtrap::Held: *out = base; return true;
    case SplineExtrap::Linear: *out = base + EdgeSlope(k, !before) * (t - edge.time); return true;
    case SplineExtrap::Sloped:
      *out = base + (before ? s.pre_slope : s.post_slope) * (t - edge.time);
      return true;
    default: break;
  }
  const double period = last - first;
  if (!(period > 0)) {
    *out = base;
    return true;
  }
  const double iter = std::floor((t - first) / period);
  double local = t - iter * period;
  if (local < first) local = first;
  if (local > last) local = last;
  double shift = 0;
  bool side = pre;
  if (mode == SplineExtrap::LoopRepeat) {
    // Copies are offset so that they join: after the knots the values at the joins meet,
    // before the knots the values approached from earlier times meet.
    shift = after ? iter * (k.back().value - k.front().value) : iter * (PreOrValue(k.back()) - PreOrValue(k.front()));
  } else if (mode == SplineExtrap::LoopOscillate && std::fmod(std::fabs(iter), 2.0) == 1.0) {
    // Reversed copies are read from the other side.
    local = first + last - local;
    side = !side;
  }
  double v = 0;
  if (!Interior(k, s.hermite, local, side, &v)) return false;
  *out = v + shift;
  return true;
}

namespace {

std::string JsonNum(double v) {
  if (std::isnan(v) || std::isinf(v)) return "null";
  std::ostringstream os;
  os.precision(17);
  os << v;
  return os.str();
}

std::string JsonStr(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o + "\"";
}

const char* ExtrapName(SplineExtrap m) {
  static const char* names[] = {"none", "held", "linear", "sloped", "loopRepeat", "loopReset", "loopOscillate"};
  return names[static_cast<int>(m)];
}

const char* InterpName(SplineInterp m) {
  static const char* names[] = {"none", "held", "linear", "curve"};
  return names[static_cast<int>(m)];
}

const char* AlgoName(SplineTangentAlgorithm a) {
  static const char* names[] = {"none", "custom", "autoEase"};
  return names[static_cast<int>(a)];
}

}  // namespace

std::string EvaluateSplineJson(const std::string& type_name, const std::string& spline_text,
                               const std::vector<double>& times) {
  CrateDocument doc;
  UsdaImportError err;
  const std::string text = "#usda 1.1\ndef \"P\"\n{\n" + type_name + " a.spline = " + spline_text + "\n}\n";
  if (!ImportUsda(text, &doc, &err)) return "{\"error\":" + JsonStr(err.message) + "}";
  const Spec* spec = doc.FindSpec("/P.a");
  const Value* v = spec ? spec->FindField("spline") : nullptr;
  Spline s;
  std::string derr;
  if (!v || !DecodeSpline(*v, &s, &derr)) return "{\"error\":" + JsonStr(derr.empty() ? "no spline" : derr) + "}";
  std::string o = "{\"curveType\":\"";
  o += s.hermite ? "hermite" : "bezier";
  o += "\",\"preExtrapolation\":\"" + std::string(ExtrapName(s.pre_extrap)) + "\"";
  o += ",\"preSlope\":" + JsonNum(s.pre_slope);
  o += ",\"postExtrapolation\":\"" + std::string(ExtrapName(s.post_extrap)) + "\"";
  o += ",\"postSlope\":" + JsonNum(s.post_slope);
  o += ",\"innerLoop\":";
  if (s.has_inner_loop) {
    o += "{\"protoStart\":" + JsonNum(s.loop_start) + ",\"protoEnd\":" + JsonNum(s.loop_end) +
         ",\"numPreLoops\":" + std::to_string(s.num_pre_loops) + ",\"numPostLoops\":" +
         std::to_string(s.num_post_loops) + ",\"valueOffset\":" + JsonNum(s.loop_value_offset) + "}";
  } else {
    o += "null";
  }
  o += ",\"knots\":[";
  for (std::size_t i = 0; i < s.knots.size(); ++i) {
    const SplineKnot& k = s.knots[i];
    if (i) o += ",";
    o += "{\"time\":" + JsonNum(k.time) + ",\"value\":" + JsonNum(k.value) +
         ",\"preValue\":" + (k.dual_valued ? JsonNum(k.pre_value) : std::string("null")) +
         ",\"interpolation\":\"" + InterpName(k.next_interp) + "\",\"preWidth\":" + JsonNum(k.pre_width) +
         ",\"preSlope\":" + JsonNum(k.pre_slope) + ",\"postWidth\":" + JsonNum(k.post_width) +
         ",\"postSlope\":" + JsonNum(k.post_slope) + ",\"preAlgorithm\":\"" + AlgoName(k.pre_algorithm) +
         "\",\"postAlgorithm\":\"" + AlgoName(k.post_algorithm) + "\"}";
  }
  o += "],\"values\":[";
  for (std::size_t i = 0; i < times.size(); ++i) {
    if (i) o += ",";
    double val = 0;
    if (EvaluateSpline(s, times[i], &val)) {
      if (s.value_type == SplineValueType::Float) val = static_cast<float>(val);
      else if (s.value_type == SplineValueType::Half) val = RoundToHalf(val);
      o += JsonNum(val);
    } else {
      o += "null";
    }
  }
  return o + "]}";
}

double RoundToHalf(double value) { return HalfToDouble(DoubleToHalf(value)); }

void UpdateSplineTangents(Spline* spline) {
  auto& k = spline->knots;
  const std::size_t n = k.size();
  for (std::size_t i = 0; i < n; ++i) {
    const bool pre = k[i].pre_algorithm == SplineTangentAlgorithm::AutoEase;
    const bool post = k[i].post_algorithm == SplineTangentAlgorithm::AutoEase;
    if (!pre && !post) continue;
    // Slope: zero at the ends, at dual-valued knots and at local extremes; otherwise a blend
    // of the neighboring segment slopes weighted toward the shorter side, limited so that
    // the curve does not overshoot either neighbor.
    // Value-block segments separate a knot from its neighbor.
    const bool left = i > 0 && k[i - 1].next_interp != SplineInterp::ValueBlock;
    const bool right = i + 1 < n && k[i].next_interp != SplineInterp::ValueBlock;
    double slope = 0;
    if (left && right && !k[i].dual_valued) {
      const double dl = k[i].time - k[i - 1].time, dr = k[i + 1].time - k[i].time;
      const double sl = (k[i].value - k[i - 1].value) / dl;
      const double sr = (PreOrValue(k[i + 1]) - k[i].value) / dr;
      if (sl * sr > 0) {
        const double sum = dl + dr;
        const double wl = (dr * dr * dr + dr * dr * dl + 2 * dr * dl * dl) / (sum * sum * sum);
        slope = wl * sl + (1 - wl) * sr;
        const double limit = 3 * std::min(std::fabs(sl), std::fabs(sr));
        if (std::fabs(slope) > limit) slope = slope > 0 ? limit : -limit;
      }
    }
    // A side with no neighboring knot is left as authored.
    if (pre && left) {
      k[i].pre_width = (k[i].time - k[i - 1].time) / 3;
      k[i].pre_slope = slope;
    }
    if (post && right) {
      k[i].post_width = (k[i + 1].time - k[i].time) / 3;
      k[i].post_slope = slope;
    }
  }
}

}  // namespace freeusd::usdc

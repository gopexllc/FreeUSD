// SPDX-License-Identifier: MIT
// Differential check between the legacy usd::Stage and the composition engine
// (freeusd::compose::ComposedStage) on the same files. The engine is validated against OpenUSD
// (scripts/compose_openusd_conformance.py), so differences point at legacy gaps that must be
// closed before usd::Stage reads switch over to the engine (roadmap step 2f).
//
// Usage: freeusd_stagediff [-v] FILE...
// Prints one line per file: prims, compared values and mismatch counts per category.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <variant>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/usd/prim.hpp"
#include "freeusd/usd/stage.hpp"

namespace {

using freeusd::sdf::Path;
using freeusd::tf::Token;

struct Flat {
  std::vector<double> nums;
  std::vector<std::string> strs;
  bool ok = false;
};

Flat FromEngine(const freeusd::usdc::Value& v) {
  Flat f;
  f.ok = true;
  for (auto x : v.ints) f.nums.push_back(static_cast<double>(x));
  for (auto x : v.uints) f.nums.push_back(static_cast<double>(x));
  for (auto x : v.reals) f.nums.push_back(x);
  f.strs = v.strings;
  if (v.type == freeusd::usdc::ValueType::Bool && !f.nums.empty()) f.nums = {f.nums[0] != 0 ? 1.0 : 0.0};
  return f;
}

Flat FromLegacy(const freeusd::vt::Value& v) {
  Flat f;
  f.ok = true;
  std::visit(
      [&](auto&& a) {
        using T = std::decay_t<decltype(a)>;
        if constexpr (std::is_same_v<T, std::monostate>) {
          f.ok = false;
        } else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::int32_t> ||
                             std::is_same_v<T, std::int64_t> || std::is_same_v<T, float> ||
                             std::is_same_v<T, double>) {
          f.nums.push_back(static_cast<double>(a));
        } else if constexpr (std::is_same_v<T, std::string>) {
          f.strs.push_back(a);
        } else if constexpr (std::is_same_v<T, Token>) {
          f.strs.push_back(a.GetText());
        } else if constexpr (std::is_same_v<T, std::vector<Token>>) {
          for (const auto& t : a) f.strs.push_back(t.GetText());
        } else if constexpr (std::is_same_v<T, freeusd::gf::Quatd> || std::is_same_v<T, freeusd::gf::Quatf>) {
          // Engine keeps on-disk order i, j, k, real.
          f.nums = {double(a.i), double(a.j), double(a.k), double(a.real)};
        } else if constexpr (std::is_same_v<T, freeusd::gf::Matrix4d>) {
          for (double x : a.m) f.nums.push_back(x);
        } else if constexpr (std::is_same_v<T, std::vector<freeusd::gf::Matrix4d>>) {
          for (const auto& m : a)
            for (double x : m.m) f.nums.push_back(x);
        } else if constexpr (std::is_same_v<T, freeusd::gf::Vec3d> || std::is_same_v<T, freeusd::gf::Vec3f>) {
          f.nums = {double(a.data[0]), double(a.data[1]), double(a.data[2])};
        } else if constexpr (std::is_same_v<T, std::vector<freeusd::gf::Vec3f>>) {
          for (const auto& x : a) f.nums.insert(f.nums.end(), {double(x.data[0]), double(x.data[1]), double(x.data[2])});
        } else if constexpr (std::is_same_v<T, std::vector<freeusd::gf::Quatf>>) {
          for (const auto& q : a) f.nums.insert(f.nums.end(), {double(q.i), double(q.j), double(q.k), double(q.real)});
        } else if constexpr (std::is_same_v<T, std::vector<std::int32_t>> || std::is_same_v<T, std::vector<float>>) {
          for (auto x : a) f.nums.push_back(static_cast<double>(x));
        }
      },
      v.GetPayload());
  return f;
}

bool Same(const Flat& a, const Flat& b) {
  if (a.strs != b.strs || a.nums.size() != b.nums.size()) return false;
  for (std::size_t i = 0; i < a.nums.size(); ++i) {
    const double x = a.nums[i], y = b.nums[i];
    if (std::isnan(x) && std::isnan(y)) continue;
    if (x == y) continue;
    if (std::fabs(x - y) > 1e-5 * std::max(1.0, std::fabs(x))) return false;
  }
  return true;
}

int SpecifierOf(freeusd::sdf::Layer::PrimSpecifierKind k) {
  switch (k) {
    case freeusd::sdf::Layer::PrimSpecifierKind::Over:
      return 1;
    case freeusd::sdf::Layer::PrimSpecifierKind::Class:
      return 2;
    default:
      return 0;
  }
}

}  // namespace

int main(int argc, char** argv) {
  bool verbose = false;
  int total_mismatch = 0;
  for (int a = 1; a < argc; ++a) {
    const std::string file = argv[a];
    if (file == "-v") {
      verbose = true;
      continue;
    }
    std::string err;
    auto engine = freeusd::compose::ComposedStage::Open(file, {}, &err);
    auto legacy = freeusd::usd::Stage::OpenFromRootFile(file, freeusd::usd::RootLayerSublayersPolicy::DepthFirst, &err);
    if (!engine || !legacy) {
      std::printf("%s: open failed (%s%s)\n", file.c_str(), engine ? "" : "engine ", legacy ? "" : "legacy");
      ++total_mismatch;
      continue;
    }
    std::map<std::string, int> miss;
    int prims = 0, values = 0, unconvertible = 0;
    auto report = [&](const char* cat, const std::string& what) {
      ++miss[cat];
      if (verbose) std::printf("  %s: %s\n", cat, what.c_str());
    };

    std::vector<std::string> legacy_paths;
    for (const auto& p : legacy->ListComposedPrimPaths()) legacy_paths.push_back(p.GetString());
    std::vector<std::string> engine_paths;
    for (const auto& p : engine->Prims())
      if (p.path != "/") engine_paths.push_back(p.path);
    for (const auto& p : engine_paths)
      if (std::find(legacy_paths.begin(), legacy_paths.end(), p) == legacy_paths.end()) report("prim-missing", p);
    for (const auto& p : legacy_paths)
      if (!engine->GetPrim(p)) report("prim-extra", p);

    for (const auto& p : engine->Prims()) {
      if (p.path == "/") continue;
      ++prims;
      const Path path = Path::FromString(p.path);
      if (SpecifierOf(legacy->ResolvePrimSpecifierKind(path)) != engine->ResolveSpecifier(p.path))
        report("specifier", p.path);
      if (legacy->ResolvePrimActive(path) != p.active) report("active", p.path);
      freeusd::usdc::Value kv;
      // Legacy ResolvePrimKind returns the composed kind, or the type name when no kind is
      // authored.
      std::string etype = engine->ResolveField(p.path, "kind", &kv) && !kv.strings.empty() ? kv.strings[0] : "";
      if (etype.empty())
        etype = engine->ResolveField(p.path, "typeName", &kv) && !kv.strings.empty() ? kv.strings[0] : "";
      if (legacy->ResolvePrimKind(path).GetText() != etype)
        report("typeName", p.path + " engine=" + etype + " legacy=" + legacy->ResolvePrimKind(path).GetText());
      for (const auto& prop : p.properties) {
        const std::string pp = p.path + "." + prop;
        if (engine->PropertyKind(pp) != "attribute") continue;
        for (double t : {0.0, 1.0, 2.5, 10.0}) {
          freeusd::usdc::Value ev;
          const bool eh = engine->ResolveAtTime(pp, t, &ev);
          freeusd::vt::Value lv;
          const bool lh = legacy->ReadFieldAtEvaluatedTime(path, Token(prop), t, &lv);
          if (!eh && !lh) continue;
          ++values;
          if (eh != lh) {
            report(eh ? "value-missing" : "value-extra", pp + " @" + std::to_string(t));
            break;
          }
          const Flat lf = FromLegacy(lv);
          if (!lf.ok) {
            ++unconvertible;
            break;
          }
          if (!Same(FromEngine(ev), lf)) {
            report("value-differs", pp + " @" + std::to_string(t));
            break;
          }
        }
      }
    }
    int fm = 0;
    std::string cats;
    for (const auto& [k, n] : miss) {
      fm += n;
      cats += " " + k + "=" + std::to_string(n);
    }
    total_mismatch += fm;
    std::printf("%s: prims=%d values=%d unconvertible=%d mismatches=%d%s\n", file.c_str(), prims, values,
                unconvertible, fm, cats.c_str());
  }
  return total_mismatch ? 1 : 0;
}

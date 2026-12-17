/* SPDX-License-Identifier: MIT */
// Package-relative asset paths, nested .usdz packages, and saving layers as .usdc.
// Expected values match OpenUSD 26.11 (checked as a black box by
// scripts/usdz_openusd_conformance.py; nothing from OpenUSD is stored here).

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "freeusd/ar/defaultResolver.hpp"
#include "freeusd/ar/packageUtils.hpp"
#include "freeusd/compose/stage.hpp"
#include "freeusd/io/usda.hpp"
#include "freeusd/sdf/layer.hpp"
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/writer.hpp"
#include "freeusd/usdz/package.hpp"

namespace ar = freeusd::ar;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

void Eq(const std::string& got, const std::string& want, const std::string& what) {
  Check(got == want, what + ": got '" + got + "', want '" + want + "'");
}

std::vector<std::uint8_t> Bytes(const std::string& s) { return {s.begin(), s.end()}; }

std::string TempDir() {
  const char* t = std::getenv("TMPDIR");
  std::string base = t && *t ? t : "/tmp";
  return base + "/freeusd_ar_package_test";
}

void TestPathFunctions() {
  Check(ar::IsPackageRelativePath("a.usdz[b.usda]"), "simple is package-relative");
  Check(ar::IsPackageRelativePath("a.usdz[b.usdz[c.usda]]"), "nested is package-relative");
  Check(ar::IsPackageRelativePath("a.usdz[]"), "empty inner is package-relative");
  Check(!ar::IsPackageRelativePath("a.usdz"), "plain path");
  Check(!ar::IsPackageRelativePath("a[b]c"), "brackets in the middle");
  Check(!ar::IsPackageRelativePath("a\\]"), "escaped bracket");

  auto o = ar::SplitPackageRelativePathOuter("a.usdz[b.usdz[c.usda]]");
  Eq(o.first, "a.usdz", "outer package");
  Eq(o.second, "b.usdz[c.usda]", "outer packaged");
  auto i = ar::SplitPackageRelativePathInner("a.usdz[b.usdz[c.usda]]");
  Eq(i.first, "a.usdz[b.usdz]", "inner package");
  Eq(i.second, "c.usda", "inner packaged");
  o = ar::SplitPackageRelativePathOuter("a.usdz[x\\[1\\].usda]");
  Eq(o.second, "x[1].usda", "escapes removed from packaged path");
  o = ar::SplitPackageRelativePathOuter("a.usdz[m\\[x.usda[m]]");
  Eq(o.second, "m[x.usda[m]", "next package name unescaped");

  Eq(ar::JoinPackageRelativePath(std::vector<std::string>{"a.usdz", "b.usdz", "c.usda"}), "a.usdz[b.usdz[c.usda]]",
     "join three");
  Eq(ar::JoinPackageRelativePath("a.usdz[b.usdz]", "c.usda"), "a.usdz[b.usdz[c.usda]]", "join into nested");
  Eq(ar::JoinPackageRelativePath("a.usdz", "x[1].usda"), "a.usdz[x\\[1\\].usda]", "join escapes");
  Eq(ar::JoinPackageRelativePath("a.usdz", ""), "a.usdz", "join empty packaged");
  Eq(ar::JoinPackageRelativePath("", "c"), "c", "join empty package");

  Eq(ar::AnchorAssetPath("sub/x.usda", "/t/a.usdz[inner/b.usdz[c.usda]]"), "/t/a.usdz[inner/b.usdz[sub/x.usda]]",
     "anchor inside nested package");
  Eq(ar::AnchorAssetPath("../t.png", "/t/a.usdz[inner/b.usdz[sub/x.usda]]"), "/t/a.usdz[inner/b.usdz[t.png]]",
     "anchor with ..");
  Eq(ar::AnchorAssetPath("q.usdz[t.png]", "/t/a.usdz[c.usda]"), "/t/a.usdz[q.usdz[t.png]]",
     "package-relative asset inside a package");
  Eq(ar::AnchorAssetPath("/abs/t.png", "/t/a.usdz[c.usda]"), "/abs/t.png", "absolute stays");
  Eq(ar::AnchorAssetPath("../t.png", "/x/y/c.usda"), "/x/t.png", "filesystem anchor");
}

void TestNestedPackages(const std::string& dir) {
  // b.usdz holds c.usda (root), sub/x.usda and tex.png; a.usdz holds root.usda and inner/b.usdz.
  const std::string x = "#usda 1.0\ndef \"X\" {\n    int v = 7\n    asset tex = @../tex.png@\n}\n";
  const std::string c = "#usda 1.0\ndef \"C\" (\n    references = @sub/x.usda@</X>\n) {\n    int c = 3\n}\n";
  const std::string root = "#usda 1.0\n(\n    defaultPrim = \"R\"\n)\ndef \"R\" (\n    references = @inner/b.usdz@</C>\n) {\n}\n";
  std::vector<std::uint8_t> b;
  std::string err;
  Check(freeusd::usdz::WritePackage({{"c.usda", Bytes(c)}, {"sub/x.usda", Bytes(x)}, {"tex.png", Bytes("png")}}, &b, &err),
        "write b.usdz: " + err);
  const std::string a = dir + "/a.usdz";
  Check(freeusd::usdz::WritePackageFile({{"root.usda", Bytes(root)}, {"inner/b.usdz", b}}, a, &err),
        "write a.usdz: " + err);

  std::vector<std::uint8_t> bytes;
  Check(ar::ReadAsset(a + "[inner/b.usdz[tex.png]]", &bytes, &err) && bytes == Bytes("png"), "read nested entry");
  Check(!ar::AssetExists(a + "[inner/b.usdz[nope]]"), "missing nested entry");
  ar::DefaultResolver resolver(dir);
  Eq(resolver.Resolve("a.usdz[inner/b.usdz[tex.png]]"), a + "[inner/b.usdz[tex.png]]", "resolver finds nested entry");
  Eq(resolver.Resolve("a.usdz[nope]"), "", "resolver misses absent entry");

  auto stage = freeusd::compose::ComposedStage::Open(a, {}, &err);
  Check(stage != nullptr, "open a.usdz: " + err);
  if (!stage) return;
  Check(stage->Errors().empty(), "no composition errors" + (stage->Errors().empty() ? "" : ": " + stage->Errors()[0]));
  freeusd::usdc::Value v;
  Check(stage->ResolveDefault("/R.v", &v) && !v.ints.empty() && v.ints[0] == 7, "/R.v from nested package layer");
  Check(stage->ResolveDefault("/R.c", &v) && !v.ints.empty() && v.ints[0] == 3, "/R.c from nested package root");

  // The legacy layer API reads package-relative paths too.
  auto layer = freeusd::sdf::Layer::NewAnonymous("x");
  auto r = freeusd::io::usda::LoadFromFile(a + "[inner/b.usdz[sub/x.usda]]", layer);
  Check(r.ok, "LoadFromFile on a packaged layer: " + r.message);
}

void TestSaveAsUsdc(const std::string& dir) {
  auto layer = freeusd::sdf::Layer::NewAnonymous("x");
  const std::string text =
      "#usda 1.0\ndef Xform \"G\"\n{\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n"
      "    double3 xformOp:translate = (1, 2, 3)\n    float[] st = [0, 0, 1, 0, 0, 1]\n    int[] n = [5, 0, 1]\n}\n";
  auto r = freeusd::io::usda::LoadFromString(text, layer);
  Check(r.ok, "load: " + r.message);
  const std::string path = dir + "/saved.usdc";
  r = freeusd::io::usda::SaveToFile(path, *layer);
  Check(r.ok, "save .usdc: " + r.message);
  std::string err;
  freeusd::usdc::CrateDocument doc;
  Check(freeusd::usdc::ReadCrateFile(path, &doc, &err), "read back: " + err);
  const auto* st = doc.FindSpec("/G.st");
  const auto* sv = st ? st->FindField("default") : nullptr;
  Check(sv && sv->reals == std::vector<double>{0, 0, 1, 0, 0, 1}, "float[] survives");
  const auto* ord = doc.FindSpec("/G.xformOpOrder");
  Check(ord != nullptr, "uniform token[] keeps its name");
  r = freeusd::io::usda::SaveToFile(dir + "/saved.usdz", *layer);
  Check(!r.ok, ".usdz save is refused");

  // Small arrays are never written compressed: readers treat them as raw.
  freeusd::usdc::CrateDocument small;
  freeusd::usdc::UsdaImportError ie;
  Check(freeusd::usdc::ImportUsda("#usda 1.0\ndef \"M\" {\n    int[] a = [5, 0, 1, 0, 0, 1]\n}\n", &small, &ie),
        "import small");
  std::vector<std::uint8_t> crate;
  Check(freeusd::usdc::WriteCrate(small, &crate, &err), "write small: " + err);
  freeusd::usdc::CrateDocument back;
  Check(freeusd::usdc::ReadCrate(crate.data(), crate.size(), &back, &err), "read small: " + err);
  const auto* a = back.FindSpec("/M.a");
  const auto* av = a ? a->FindField("default") : nullptr;
  Check(av && av->ints == std::vector<std::int64_t>{5, 0, 1, 0, 0, 1}, "small int[] round trip");
}

}  // namespace

int main() {
  const std::string dir = TempDir();
  std::system(("mkdir -p '" + dir + "'").c_str());
  TestPathFunctions();
  TestNestedPackages(dir);
  TestSaveAsUsdc(dir);
  if (g_failures) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("ar_package_test: ok\n");
  return 0;
}

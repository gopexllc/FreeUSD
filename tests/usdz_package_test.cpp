/* SPDX-License-Identifier: MIT */
// Tests for USDZ package reading/writing (freeusd::usdz) and opening packages through Stage.
//
// Fixture parity_package.usdz is written by this test: a small USDA root layer plus a binary
// asset. Set FREEUSD_REGENERATE_FIXTURES=1 to rewrite it.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "freeusd/sdf/path.hpp"
#include "freeusd/usd/stage.hpp"
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdz/package.hpp"

#if !defined(FREEUSD_TEST_FIXTURES_DIR) || !defined(FREEUSD_TEST_BINARY_DIR)
#error "FREEUSD_TEST_FIXTURES_DIR and FREEUSD_TEST_BINARY_DIR must be set by CMake"
#endif

using namespace freeusd::usdz;

namespace {

int g_failures = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (!(cond)) {                                                                  \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                                 \
    }                                                                               \
  } while (0)

std::string fixture(const char* name) { return std::string(FREEUSD_TEST_FIXTURES_DIR) + "/" + name; }

std::vector<std::uint8_t> bytes_of(const std::string& s) { return {s.begin(), s.end()}; }

std::vector<std::uint8_t> read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return {(std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()};
}

const char* kRootUsda = R"(#usda 1.0
(
    defaultPrim = "Asset"
)

def Xform "Asset" (
    kind = "component"
)
{
    asset tex = @textures/albedo.png@
    double size = 2
}
)";

std::vector<FileToWrite> package_files() {
  std::vector<std::uint8_t> png(100);
  for (std::size_t i = 0; i < png.size(); ++i) png[i] = static_cast<std::uint8_t>(i * 7);
  return {{"root.usda", bytes_of(kRootUsda)}, {"textures/albedo.png", png}};
}

}  // namespace

int main() {
  // CRC-32 check value from the ZIP / ISO-HDLC definition.
  const std::string check = "123456789";
  CHECK(Crc32(reinterpret_cast<const std::uint8_t*>(check.data()), check.size()) == 0xCBF43926u);

  std::vector<std::uint8_t> pkg_bytes;
  std::string err;
  CHECK(WritePackage(package_files(), &pkg_bytes, &err));
  const std::string path = fixture("parity_package.usdz");
  const char* regen = std::getenv("FREEUSD_REGENERATE_FIXTURES");
  if (regen && std::string(regen) == "1") CHECK(WritePackageFile(package_files(), path, &err));
  CHECK(read_file(path) == pkg_bytes);  // byte-stable writer

  Package pkg;
  std::vector<std::string> warnings;
  CHECK(pkg.Open(pkg_bytes.data(), pkg_bytes.size(), &err, &warnings));
  CHECK(warnings.empty());
  CHECK(pkg.Entries().size() == 2u);
  CHECK(pkg.RootLayer() && pkg.RootLayer()->name == "root.usda");
  for (const auto& e : pkg.Entries()) {
    CHECK(e.data_offset % 64 == 0);
    const auto data = pkg.Read(e);
    CHECK(Crc32(data.data(), data.size()) == e.crc32);
  }
  const Entry* tex = pkg.Find("textures/albedo.png");
  CHECK(tex && tex->size == 100u);
  // Spec layout: end record is the last 22 bytes with no comment.
  CHECK(pkg_bytes.size() > 22 && pkg_bytes[pkg_bytes.size() - 22] == 0x50 && pkg_bytes[pkg_bytes.size() - 1] == 0 &&
        pkg_bytes[pkg_bytes.size() - 2] == 0);

  // Stage opens the package's root layer.
  auto stage = freeusd::usd::Stage::OpenFromRootFile(path, freeusd::usd::RootLayerSublayersPolicy::None, &err);
  CHECK(stage != nullptr);
  if (stage) {
    CHECK(stage->GetDefaultPrimName() == "Asset");
    freeusd::vt::Value v;
    double d = 0;
    CHECK(stage->ReadFieldAtEvaluatedTime(freeusd::sdf::Path::FromString("/Asset"), freeusd::tf::Token("size"), 0.0,
                                          &v));
    CHECK(v.GetDouble(&d) && d == 2.0);
  }

  // A package whose root layer is a crate file.
  const auto crate = read_file(fixture("parity_crate_scene.usdc"));
  std::vector<std::uint8_t> crate_pkg;
  CHECK(WritePackage({{"scene.usdc", crate}}, &crate_pkg, &err));
  const std::string tmp = std::string(FREEUSD_TEST_BINARY_DIR) + "/usdz_crate_tmp.usdz";
  {
    std::ofstream o(tmp, std::ios::binary);
    o.write(reinterpret_cast<const char*>(crate_pkg.data()), static_cast<std::streamsize>(crate_pkg.size()));
  }
  auto crate_stage = freeusd::usd::Stage::OpenFromRootFile(tmp, freeusd::usd::RootLayerSublayersPolicy::None, &err);
  CHECK(crate_stage && crate_stage->GetDefaultPrimName() == "World");
  std::remove(tmp.c_str());

  // Writer validation.
  std::vector<std::uint8_t> out;
  CHECK(!WritePackage({{"/abs.usda", {}}}, &out, &err));
  CHECK(!WritePackage({{"a.usda", {}}, {"a.usda", {}}}, &out, &err));
  CHECK(!WritePackage({{"../escape.usda", {}}}, &out, &err));

  // Reader rejects compressed entries: flip the method field of the first central entry.
  {
    std::vector<std::uint8_t> bad = pkg_bytes;
    const std::uint32_t cd = static_cast<std::uint32_t>(bad[bad.size() - 6]) |
                             (static_cast<std::uint32_t>(bad[bad.size() - 5]) << 8) |
                             (static_cast<std::uint32_t>(bad[bad.size() - 4]) << 16) |
                             (static_cast<std::uint32_t>(bad[bad.size() - 3]) << 24);
    bad[cd + 10] = 8;  // deflate
    Package p2;
    CHECK(!p2.Open(bad.data(), bad.size(), &err));
    CHECK(err.find("compressed") != std::string::npos);
  }
  // Truncations and corruptions never crash.
  for (std::size_t n = 0; n < pkg_bytes.size(); ++n) {
    Package p3;
    p3.Open(pkg_bytes.data(), n, &err);
  }
  std::mt19937 rng(5);
  for (int i = 0; i < 2000; ++i) {
    auto m = pkg_bytes;
    m[rng() % m.size()] = static_cast<std::uint8_t>(rng());
    Package p4;
    if (p4.Open(m.data(), m.size(), &err)) {
      for (const auto& e : p4.Entries()) p4.Read(e);
    }
  }

  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::puts("usdz_package_test: ok");
  return 0;
}

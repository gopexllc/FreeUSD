/* SPDX-License-Identifier: MIT */
// Tests for the spec-conformant USDC (Crate) reader and writer (freeusd::usdc).
//
// Fixture: tests/fixtures/parity_crate_all_types.usdc is written by this test from the document
// built in make_document(). Set FREEUSD_REGENERATE_FIXTURES=1 to rewrite it after an intended
// writer change; otherwise the test requires byte-identical output (stable writer).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "compression.hpp"
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/writer.hpp"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

using namespace freeusd::usdc;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                       \
    }                                                                     \
  } while (0)

std::string fixture(const char* name) { return std::string(FREEUSD_TEST_FIXTURES_DIR) + "/" + name; }

Value make(ValueType t, bool array = false) {
  Value v;
  v.type = t;
  v.is_array = array;
  return v;
}
Value ints(ValueType t, std::vector<std::int64_t> x, bool array = false) {
  Value v = make(t, array);
  v.ints = std::move(x);
  return v;
}
Value reals(ValueType t, std::vector<double> x, bool array = false) {
  Value v = make(t, array);
  v.reals = std::move(x);
  return v;
}
Value strs(ValueType t, std::vector<std::string> x, bool array = false) {
  Value v = make(t, array);
  v.strings = std::move(x);
  return v;
}
Value dict(std::vector<std::pair<std::string, Value>> entries) {
  Value v = make(ValueType::Dictionary);
  v.dictionary = std::make_shared<Dictionary>();
  for (auto& [k, x] : entries) {
    v.dictionary->keys.push_back(k);
    v.dictionary->values.push_back(std::move(x));
  }
  return v;
}

void attr(CrateDocument& doc, const std::string& prim, const std::string& name, const std::string& type_name,
          Value value) {
  Spec s;
  s.path = prim + "." + name;
  s.form = SpecForm::Attribute;
  s.fields.push_back({"typeName", strs(ValueType::Token, {type_name})});
  s.fields.push_back({"default", std::move(value)});
  doc.specs.push_back(std::move(s));
}

// A document exercising every value type the writer supports.
CrateDocument make_document() {
  CrateDocument doc;
  Spec root;
  root.path = "/";
  root.form = SpecForm::Layer;
  root.fields.push_back({"defaultPrim", strs(ValueType::Token, {"World"})});
  root.fields.push_back({"primChildren", strs(ValueType::TokenVector, {"World"})});
  root.fields.push_back({"customLayerData",
                         dict({{"int", ints(ValueType::Int, {7})},
                               {"nested", dict({{"s", strs(ValueType::String, {"x"})}, {"empty", dict({})}})},
                               {"arr", ints(ValueType::Int, {1, 2, 3}, true)}})});
  root.fields.push_back({"subLayers", strs(ValueType::StringVector, {"a.usda", "b.usdc"})});
  Value offsets = make(ValueType::LayerOffsetVector);
  offsets.layer_offsets = {{0, 1}, {10, 2}};
  root.fields.push_back({"subLayerOffsets", offsets});
  root.fields.push_back({"startTimeCode", reals(ValueType::Double, {1})});
  root.fields.push_back({"endTimeCode", reals(ValueType::Double, {240.5})});
  root.fields.push_back({"layerRelocates", strs(ValueType::Relocates, {"/World/A", "/World/B"})});
  doc.specs.push_back(root);

  Spec world;
  world.path = "/World";
  world.form = SpecForm::Prim;
  world.fields.push_back({"specifier", ints(ValueType::Specifier, {0})});
  world.fields.push_back({"typeName", strs(ValueType::Token, {"Xform"})});
  world.fields.push_back({"active", ints(ValueType::Bool, {1})});
  Value refs = make(ValueType::ReferenceListOp);
  refs.list_op = std::make_shared<ListOp>();
  refs.list_op->header = ListOp::kHasPrependedItems | ListOp::kHasDeletedItems;
  Reference r1;
  r1.asset_path = "model.usd";
  r1.prim_path = "/Model";
  r1.layer_offset = {5, 0.5};
  r1.custom_data = dict({{"k", reals(ValueType::Float, {1.5})}}).dictionary;
  refs.list_op->prepended_items = make(ValueType::ReferenceListOp);
  refs.list_op->prepended_items.references = {r1};
  Reference r2;
  r2.prim_path = "/Internal";
  r2.custom_data = std::make_shared<Dictionary>();
  refs.list_op->deleted_items = make(ValueType::ReferenceListOp);
  refs.list_op->deleted_items.references = {r2};
  world.fields.push_back({"references", refs});
  Value pay = make(ValueType::Payload);
  Reference p1;
  p1.asset_path = "heavy.usdc";
  p1.prim_path = "/Heavy";
  pay.references = {p1};
  world.fields.push_back({"payload", pay});
  Value inh = make(ValueType::PathListOp);
  inh.list_op = std::make_shared<ListOp>();
  inh.list_op->header = ListOp::kMakeExplicit | ListOp::kHasExplicitItems;
  inh.list_op->explicit_items = strs(ValueType::PathVector, {"/_class_Thing"});
  world.fields.push_back({"inheritPaths", inh});
  Value api = make(ValueType::TokenListOp);
  api.list_op = std::make_shared<ListOp>();
  api.list_op->header = ListOp::kHasAppendedItems;
  api.list_op->appended_items = strs(ValueType::Token, {"MaterialBindingAPI"}, true);
  world.fields.push_back({"apiSchemas", api});
  Value ilo = make(ValueType::Int64ListOp);
  ilo.list_op = std::make_shared<ListOp>();
  ilo.list_op->header = ListOp::kHasPrependedItems;
  ilo.list_op->prepended_items = ints(ValueType::Int64, {-1, 1ll << 40}, true);
  world.fields.push_back({"testInt64ListOp", ilo});
  world.fields.push_back({"variantSelection", strs(ValueType::VariantSelectionMap, {"look", "red"})});
  world.fields.push_back({"variantSetNames", [] {
                            Value v = make(ValueType::StringListOp);
                            v.list_op = std::make_shared<ListOp>();
                            v.list_op->header = ListOp::kHasPrependedItems;
                            v.list_op->prepended_items = strs(ValueType::String, {"look"}, true);
                            return v;
                          }()});
  world.fields.push_back({"properties", strs(ValueType::TokenVector, {"b", "pe", "xs"})});
  world.fields.push_back({"variantChildren", strs(ValueType::TokenVector, {"look"})});
  doc.specs.push_back(world);

  Spec vset;
  vset.path = "/World{look=}";
  vset.form = SpecForm::VariantSet;
  vset.fields.push_back({"variantChildren", strs(ValueType::TokenVector, {"red"})});
  doc.specs.push_back(vset);
  Spec variant;
  variant.path = "/World{look=red}";
  variant.form = SpecForm::Variant;
  variant.fields.push_back({"primChildren", strs(ValueType::TokenVector, {"Inner"})});
  doc.specs.push_back(variant);
  Spec inner;
  inner.path = "/World{look=red}Inner";
  inner.form = SpecForm::Prim;
  inner.fields.push_back({"specifier", ints(ValueType::Specifier, {1})});
  doc.specs.push_back(inner);

  // Scalars, inlined and not.
  attr(doc, "/World", "b", "bool", ints(ValueType::Bool, {1}));
  attr(doc, "/World", "uc", "uchar", ints(ValueType::UChar, {250}));
  attr(doc, "/World", "i", "int", ints(ValueType::Int, {-5}));
  attr(doc, "/World", "ui", "uint", ints(ValueType::UInt, {4000000000ll}));
  attr(doc, "/World", "i64small", "int64", ints(ValueType::Int64, {-7}));
  attr(doc, "/World", "i64big", "int64", ints(ValueType::Int64, {-(1ll << 50)}));
  Value u64 = make(ValueType::UInt64);
  u64.uints = {(1ull << 63) + 3};
  attr(doc, "/World", "u64", "uint64", u64);
  attr(doc, "/World", "h", "half", reals(ValueType::Half, {0.5}));
  attr(doc, "/World", "f", "float", reals(ValueType::Float, {3.25}));
  attr(doc, "/World", "dInline", "double", reals(ValueType::Double, {0.25}));
  attr(doc, "/World", "dOffset", "double", reals(ValueType::Double, {0.1}));
  attr(doc, "/World", "s", "string", strs(ValueType::String, {"text \"quoted\""}));
  attr(doc, "/World", "tok", "token", strs(ValueType::Token, {"tokenValue"}));
  attr(doc, "/World", "asset", "asset", strs(ValueType::Asset, {"tex/albedo.png"}));
  attr(doc, "/World", "pe", "pathExpression", strs(ValueType::PathExpression, {"/World//*"}));
  attr(doc, "/World", "tc", "timecode", reals(ValueType::TimeCode, {12.5}));
  attr(doc, "/World", "m2", "matrix2d", reals(ValueType::Matrix2d, {1, 2, 3, 4}));
  attr(doc, "/World", "m3id", "matrix3d", reals(ValueType::Matrix3d, {1, 0, 0, 0, 1, 0, 0, 0, 1}));
  attr(doc, "/World", "m4", "matrix4d",
       reals(ValueType::Matrix4d, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1.5, 2, 3, 1}));
  attr(doc, "/World", "qd", "quatd", reals(ValueType::Quatd, {1, 2, 3, 0.5}));
  attr(doc, "/World", "qf", "quatf", reals(ValueType::Quatf, {0, 0, 0, 1}));
  attr(doc, "/World", "qh", "quath", reals(ValueType::Quath, {0.5, 0.25, 0, 1}));
  attr(doc, "/World", "v2h", "half2", reals(ValueType::Vec2h, {1.5, -2}));
  attr(doc, "/World", "v3fInline", "float3", reals(ValueType::Vec3f, {1, 2, 3}));
  attr(doc, "/World", "v3fOffset", "float3", reals(ValueType::Vec3f, {1.25, 2, 3}));
  attr(doc, "/World", "v3d", "double3", reals(ValueType::Vec3d, {0.1, 0.2, 0.3}));
  attr(doc, "/World", "v4i", "int4", ints(ValueType::Vec4i, {1, 2, 3, 100000}));
  attr(doc, "/World", "v2i", "int2", ints(ValueType::Vec2i, {-1, 1}));
  attr(doc, "/World", "v4h", "half4", reals(ValueType::Vec4h, {0.5, 1, 1.5, 2}));
  attr(doc, "/World", "blocked", "float", make(ValueType::ValueBlock));
  attr(doc, "/World", "emptyDict", "dictionary", dict({}));

  // Arrays: uncompressed, compressed integers, integral floats and lookup tables.
  std::vector<std::int64_t> big_ints;
  std::vector<double> many_reals, lut_reals, integral_reals;
  std::mt19937_64 rng(42);
  for (int i = 0; i < 200; ++i) {
    big_ints.push_back(static_cast<std::int32_t>(rng()));
    many_reals.push_back(static_cast<float>(static_cast<double>(rng() % 100000) / 7.0));
    lut_reals.push_back(i % 3 == 0 ? 0.125 : 0.75);
    integral_reals.push_back(static_cast<double>(i % 17) - 8);
  }
  attr(doc, "/World", "ia", "int[]", ints(ValueType::Int, big_ints, true));
  attr(doc, "/World", "iaSmall", "int[]", ints(ValueType::Int, {3, 4}, true));
  attr(doc, "/World", "iaEmpty", "int[]", ints(ValueType::Int, {}, true));
  std::vector<std::int64_t> u32s;
  for (int i = 0; i < 50; ++i) u32s.push_back(4294967295ll - i * 1000);
  attr(doc, "/World", "uia", "uint[]", ints(ValueType::UInt, u32s, true));
  std::vector<std::int64_t> i64s;
  for (int i = 0; i < 50; ++i) i64s.push_back(static_cast<std::int64_t>(rng()));
  attr(doc, "/World", "i64a", "int64[]", ints(ValueType::Int64, i64s, true));
  Value u64a = make(ValueType::UInt64, true);
  for (int i = 0; i < 50; ++i) u64a.uints.push_back(rng());
  attr(doc, "/World", "u64a", "uint64[]", u64a);
  attr(doc, "/World", "fa", "float[]", reals(ValueType::Float, many_reals, true));
  attr(doc, "/World", "faLut", "float[]", reals(ValueType::Float, lut_reals, true));
  attr(doc, "/World", "daInt", "double[]", reals(ValueType::Double, integral_reals, true));
  attr(doc, "/World", "haLut", "half[]", reals(ValueType::Half, lut_reals, true));
  attr(doc, "/World", "ba", "bool[]", ints(ValueType::Bool, {1, 0, 1, 1, 0}, true));
  attr(doc, "/World", "sa", "string[]", strs(ValueType::String, {"a", "", "c"}, true));
  attr(doc, "/World", "ta", "token[]", strs(ValueType::Token, {"x", "y"}, true));
  attr(doc, "/World", "aa", "asset[]", strs(ValueType::Asset, {"one.png", "two.png"}, true));
  attr(doc, "/World", "pts", "point3f[]", reals(ValueType::Vec3f, {0, 0, 0, 1, 0, 0, 0, 1, 0, 0.5, 0.5, 0.5}, true));
  attr(doc, "/World", "m4a", "matrix4d[]",
       reals(ValueType::Matrix4d, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1},
             true));
  attr(doc, "/World", "qfa", "quatf[]", reals(ValueType::Quatf, {0, 0, 0, 1, 0.5, 0.5, 0.5, 0.5}, true));
  attr(doc, "/World", "tca", "timecode[]", reals(ValueType::TimeCode, {1, 2.5}, true));

  // Time samples, including a blocked sample and array samples.
  Spec ts;
  ts.path = "/World.xs";
  ts.form = SpecForm::Attribute;
  ts.fields.push_back({"typeName", strs(ValueType::Token, {"float3"})});
  Value samples = make(ValueType::TimeSamples);
  samples.time_samples = std::make_shared<TimeSamples>();
  samples.time_samples->times = {0, 1, 2.5};
  samples.time_samples->values = {reals(ValueType::Vec3f, {0, 0, 0}), reals(ValueType::Vec3f, {0.5, 1, 2}),
                                  make(ValueType::ValueBlock)};
  ts.fields.push_back({"timeSamples", samples});
  doc.specs.push_back(ts);

  Spec rel;
  rel.path = "/World.target";
  rel.form = SpecForm::Relationship;
  Value targets = make(ValueType::PathListOp);
  targets.list_op = std::make_shared<ListOp>();
  targets.list_op->header = ListOp::kMakeExplicit | ListOp::kHasExplicitItems;
  targets.list_op->explicit_items = strs(ValueType::PathVector, {"/World.f", "/World{look=red}Inner"});
  rel.fields.push_back({"targetPaths", targets});
  rel.fields.push_back({"variability", ints(ValueType::Variability, {1})});
  doc.specs.push_back(rel);

  Spec unreg;
  unreg.path = "/World.unregistered";
  unreg.form = SpecForm::Attribute;
  Value uv = make(ValueType::UnregisteredValue);
  uv.inner = std::make_shared<Value>(strs(ValueType::String, {"opaque"}));
  unreg.fields.push_back({"someUnknownField", uv});
  doc.specs.push_back(unreg);
  return doc;
}

bool same_document(const CrateDocument& a, const CrateDocument& b) {
  if (a.specs.size() != b.specs.size()) return false;
  for (std::size_t i = 0; i < a.specs.size(); ++i) {
    const Spec& x = a.specs[i];
    const Spec* y = b.FindSpec(x.path);
    if (!y || y->form != x.form || y->fields.size() != x.fields.size()) {
      std::fprintf(stderr, "spec mismatch at %s\n", x.path.c_str());
      return false;
    }
    for (const auto& f : x.fields) {
      const Value* other = y->FindField(f.name);
      // Half precision values round-trip through binary16, so compare formatted text which
      // shows the values the half type can represent exactly in this document.
      if (!other || FormatValue(*other) != FormatValue(f.value)) {
        std::fprintf(stderr, "field mismatch %s.%s\n  want %s\n  got  %s\n", x.path.c_str(), f.name.c_str(),
                     FormatValue(f.value).c_str(), other ? FormatValue(*other).c_str() : "(missing)");
        return false;
      }
    }
  }
  return true;
}

void test_lz4() {
  std::mt19937 rng(7);
  for (std::size_t n : {0u, 1u, 5u, 13u, 64u, 1000u, 70000u}) {
    std::vector<std::uint8_t> src(n);
    for (std::size_t i = 0; i < n; ++i) src[i] = static_cast<std::uint8_t>((i % 3 == 0) ? rng() : i / 7);
    const auto block = detail::Lz4EncodeBlock(src.data(), src.size());
    std::vector<std::uint8_t> back;
    std::string err;
    CHECK(detail::Lz4DecodeBlock(block.data(), block.size(), n, &back, &err));
    CHECK(back == src);
  }
  // Hand-built block: 4 literals "abcd", then a match of length 8 at offset 4, then "!" literal.
  const std::uint8_t block[] = {0x44, 'a', 'b', 'c', 'd', 0x04, 0x00, 0x10, '!'};
  std::vector<std::uint8_t> out;
  std::string err;
  CHECK(detail::Lz4DecodeBlock(block, sizeof(block), 64, &out, &err));
  CHECK(std::string(out.begin(), out.end()) == "abcdabcdabcd!");
  // Output limit and bad offsets are rejected.
  CHECK(!detail::Lz4DecodeBlock(block, sizeof(block), 8, &out, &err));
  const std::uint8_t bad[] = {0x10, 'a', 0x05, 0x00};
  CHECK(!detail::Lz4DecodeBlock(bad, sizeof(bad), 64, &out, &err));
}

void test_integers() {
  // Example sequence from the Core Specification (16.3.7.2).
  const std::vector<std::int64_t> example = {123, 124, 125, 100125, 100125, 100126, 100126};
  const auto enc = detail::EncodeIntegers(example, 4);
  std::int32_t common = 0;
  std::memcpy(&common, enc.data(), 4);
  CHECK(common == 1);  // most common delta
  std::vector<std::int64_t> back;
  std::string err;
  CHECK(detail::DecodeIntegers(enc.data(), enc.size(), example.size(), 4, &back, &err));
  CHECK(back == example);

  std::mt19937_64 rng(3);
  for (std::size_t width : {4u, 8u}) {
    std::vector<std::int64_t> v;
    for (int i = 0; i < 1000; ++i) {
      std::int64_t x = static_cast<std::int64_t>(rng());
      if (width == 4) x = static_cast<std::int32_t>(x);
      if (i % 5 == 0) x = i;  // runs of small deltas
      v.push_back(x);
    }
    v.push_back(width == 4 ? INT32_MIN : INT64_MIN);
    v.push_back(width == 4 ? INT32_MAX : INT64_MAX);
    const auto e = detail::EncodeIntegers(v, width);
    CHECK(detail::DecodeIntegers(e.data(), e.size(), v.size(), width, &back, &err));
    CHECK(back == v);
    CHECK(!detail::DecodeIntegers(e.data(), e.size() / 2, v.size(), width, &back, &err));
  }
}

void test_round_trip_and_fixture() {
  const CrateDocument doc = make_document();
  std::vector<std::uint8_t> bytes;
  std::string err;
  CHECK(WriteCrate(doc, &bytes, &err));
  CHECK(err.empty());

  CrateDocument back;
  CHECK(ReadCrate(bytes.data(), bytes.size(), &back, &err));
  CHECK(back.version.major == 0 && back.version.minor == 11);  // relocates require 0.11.0
  CHECK(same_document(doc, back));

  // Spot checks on decoded values.
  const Spec* world = back.FindSpec("/World");
  CHECK(world && world->form == SpecForm::Prim);
  const Value* refs = world ? world->FindField("references") : nullptr;
  CHECK(refs && refs->list_op && refs->list_op->prepended_items.references.size() == 1);
  if (refs && refs->list_op && !refs->list_op->prepended_items.references.empty()) {
    const Reference& r = refs->list_op->prepended_items.references[0];
    CHECK(r.asset_path == "model.usd" && r.prim_path == "/Model");
    CHECK(r.layer_offset.offset == 5 && r.layer_offset.scale == 0.5);
  }
  const Spec* inner = back.FindSpec("/World{look=red}Inner");
  CHECK(inner && inner->form == SpecForm::Prim);
  const Spec* xs = back.FindSpec("/World.xs");
  const Value* samples = xs ? xs->FindField("timeSamples") : nullptr;
  CHECK(samples && samples->time_samples && samples->time_samples->times.size() == 3);
  if (samples && samples->time_samples && samples->time_samples->values.size() == 3) {
    CHECK(samples->time_samples->values[2].type == ValueType::ValueBlock);
    CHECK(samples->time_samples->values[1].reals == (std::vector<double>{0.5, 1, 2}));
  }

  // Byte-stable writer: the checked-in fixture must equal fresh output.
  const std::string path = fixture("parity_crate_all_types.usdc");
  const char* regen = std::getenv("FREEUSD_REGENERATE_FIXTURES");
  if (regen && std::string(regen) == "1") {
    CHECK(WriteCrateFile(doc, path, &err));
    std::fprintf(stderr, "regenerated %s\n", path.c_str());
  }
  std::ifstream f(path, std::ios::binary);
  const std::vector<std::uint8_t> fixture_bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(fixture_bytes == bytes);
  CrateDocument from_file;
  CHECK(ReadCrateFile(path, &from_file, &err));
  CHECK(same_document(doc, from_file));

  // Writing what was read reproduces the same bytes.
  std::vector<std::uint8_t> again;
  CHECK(WriteCrate(back, &again, &err));
  CHECK(again == bytes);

  // Hostile input: every truncation and many single-byte corruptions must fail cleanly or
  // decode without crashing.
  for (std::size_t n = 0; n < bytes.size(); n += (n < 256 ? 1 : 7)) {
    CrateDocument junk;
    ReadCrate(bytes.data(), n, &junk, &err);
  }
  std::mt19937 rng(11);
  for (int i = 0; i < 3000; ++i) {
    std::vector<std::uint8_t> mutated = bytes;
    for (int k = 0; k < 1 + i % 4; ++k) mutated[rng() % mutated.size()] = static_cast<std::uint8_t>(rng());
    CrateDocument junk;
    ReadCrate(mutated.data(), mutated.size(), &junk, &err);
  }
}

// Older crate versions: 32 bit array sizes before 0.7.0, a rank before 0.5.0, no compressed
// arrays before 0.5.0 (integers) and 0.6.0 (floating point), plain payload values before 0.8.0.
void test_old_versions() {
  CrateDocument doc = make_document();
  // Drop what needs a newer version than 0.7.0.
  for (auto& s : doc.specs) {
    s.fields.erase(std::remove_if(s.fields.begin(), s.fields.end(),
                                  [](const Field& f) {
                                    CrateDocument one;
                                    Spec s;
                                    s.path = "/";
                                    s.form = SpecForm::Layer;
                                    s.fields.push_back(f);
                                    one.specs.push_back(s);
                                    return RequiredWriteVersion(one, kMinWriteVersion).minor > 7;
                                  }),
                   s.fields.end());
  }
  std::vector<std::int64_t> many;
  for (int i = 0; i < 40; ++i) many.push_back(i * 3 - 50);
  attr(doc, "/World", "manyInts", "int[]", ints(ValueType::Int, many, true));
  attr(doc, "/World", "manyFloats", "float[]", reals(ValueType::Float, std::vector<double>(40, 0.5), true));
  for (const char* text : {"0.4.0", "0.5.0", "0.6.0", "0.7.0", "0.8.0"}) {
    WriteOptions o;
    CHECK(ParseCrateVersion(text, &o.version));
    std::vector<std::uint8_t> bytes;
    std::string err;
    CHECK(WriteCrate(doc, &bytes, &err, o));
    CHECK(bytes.size() > 11 && bytes[9] == o.version.minor);
    CrateDocument back;
    CHECK(ReadCrate(bytes.data(), bytes.size(), &back, &err));
    CHECK(same_document(doc, back));
  }
  WriteOptions bad;
  bad.version = CrateVersion{0, 3, 0};
  std::vector<std::uint8_t> bytes;
  std::string err;
  CHECK(!WriteCrate(doc, &bytes, &err, bad));
  CrateVersion v;
  CHECK(ParseCrateVersion("0.10", &v) && v.minor == 10 && v.patch == 0);
  CHECK(!ParseCrateVersion("0..1", &v) && !ParseCrateVersion("x", &v) && !ParseCrateVersion("0.256.0", &v));
}

void test_rejects() {
  std::string err;
  CrateDocument doc;
  const std::uint8_t not_crate[] = {'#', 'u', 's', 'd', 'a'};
  CHECK(!ReadCrate(not_crate, sizeof(not_crate), &doc, &err));
  CHECK(!LooksLikeCrate(not_crate, sizeof(not_crate)));
  // Version outside 0.4.0 - 0.15.0 (OpenUSD reads nothing older than 0.4.0 either).
  std::vector<std::uint8_t> old(88, 0);
  std::memcpy(old.data(), "PXR-USDC", 8);
  old[9] = 3;
  CHECK(!ReadCrate(old.data(), old.size(), &doc, &err));
  CHECK(err.find("unsupported crate version") != std::string::npos);
  // The writer refuses malformed values.
  CrateDocument bad;
  Spec s;
  s.path = "/A";
  s.form = SpecForm::Prim;
  s.fields.push_back({"x", reals(ValueType::Vec3f, {1, 2})});
  bad.specs.push_back(s);
  std::vector<std::uint8_t> out;
  CHECK(!WriteCrate(bad, &out, &err));
}

}  // namespace

int main() {
  test_lz4();
  test_integers();
  test_round_trip_and_fixture();
  test_rejects();
  test_old_versions();
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::puts("usdc_crate_test: ok");
  return 0;
}

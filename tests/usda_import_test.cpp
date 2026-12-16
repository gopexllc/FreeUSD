/* SPDX-License-Identifier: MIT */
// USDA importer: grammar coverage, field conventions, and lossless USDA <-> USDC round trips.
//
// Expected field layouts were taken from observed behavior of production files (attributes
// always carry custom / typeName / variability, relationships carry variability = uniform,
// "= None" on a list-op field is an explicit empty list). The optional script
// scripts/usdc_openusd_conformance.py --usda-corpus re-checks them against a local OpenUSD.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/writer.hpp"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

using namespace freeusd::usdc;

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

const Value* field(const CrateDocument& doc, const std::string& path, const std::string& name) {
  const Spec* s = doc.FindSpec(path);
  return s ? s->FindField(name) : nullptr;
}

std::string str(const CrateDocument& doc, const std::string& path, const std::string& name) {
  const Value* v = field(doc, path, name);
  return v && !v->strings.empty() ? v->strings[0] : std::string("<missing>");
}

bool parse(const std::string& text, CrateDocument* doc, UsdaImportError* err = nullptr) {
  UsdaImportError e;
  const bool ok = ImportUsda(text, doc, &e);
  if (err) *err = e;
  return ok;
}

// Crate -> document -> bytes -> document must not change anything.
void check_crate_round_trip(const CrateDocument& doc, const char* label) {
  std::vector<std::uint8_t> bytes;
  std::string err;
  CHECK(WriteCrate(doc, &bytes, &err));
  CrateDocument back;
  CHECK(ReadCrate(bytes.data(), bytes.size(), &back, &err));
  std::string diff;
  const bool same = DocumentsEquivalent(doc, back, &diff);
  if (!same) std::fprintf(stderr, "%s: %s\n", label, diff.c_str());
  CHECK(same);
}

void test_grammar_fixture() {
  CrateDocument doc;
  UsdaImportError err;
  std::vector<std::string> warnings;
  const bool ok = ImportUsdaFile(fixture("parity_usda_grammar.usda"), &doc, &err, &warnings);
  if (!ok) std::fprintf(stderr, "grammar fixture: %zu:%zu %s\n", err.line, err.column, err.message.c_str());
  CHECK(ok);
  if (!ok) return;

  // Layer metadata.
  CHECK(str(doc, "/", "comment") == "layer comment");
  CHECK(str(doc, "/", "documentation") == "Multi-line\nlayer documentation");
  const Value* subs = field(doc, "/", "subLayers");
  const Value* offs = field(doc, "/", "subLayerOffsets");
  CHECK(subs && subs->type == ValueType::StringVector && subs->strings.size() == 2);
  CHECK(offs && offs->layer_offsets.size() == 2 && offs->layer_offsets[1].offset == 2 && offs->layer_offsets[1].scale == 0.5);
  CHECK(field(doc, "/", "defaultPrim")->type == ValueType::Token);
  CHECK(field(doc, "/", "metersPerUnit")->type == ValueType::Double);
  const Value* cld = field(doc, "/", "customLayerData");
  CHECK(cld && cld->dictionary && cld->dictionary->keys.size() == 3);
  const Value* reloc = field(doc, "/", "layerRelocates");
  CHECK(reloc && reloc->strings.size() == 2 && reloc->strings[1] == "/World/New");
  const Value* order = field(doc, "/", "primOrder");
  CHECK(order && order->strings.size() == 2);

  // Prim composition metadata.
  const Value* refs = field(doc, "/World", "references");
  CHECK(refs && refs->list_op && refs->list_op->header == (ListOp::kMakeExplicit | ListOp::kHasExplicitItems));
  if (refs && refs->list_op) {
    const auto& items = refs->list_op->explicit_items.references;
    CHECK(items.size() == 2);
    if (items.size() == 2) {
      CHECK(items[0].asset_path == "./ref.usda" && items[0].prim_path == "/Asset");
      CHECK(items[0].layer_offset.offset == 10 && items[0].layer_offset.scale == 2);
      CHECK(items[0].custom_data && items[0].custom_data->keys.size() == 1);
      CHECK(items[1].asset_path.empty() && items[1].prim_path == "/Class");
    }
  }
  const Value* pay = field(doc, "/World", "payload");
  CHECK(pay && pay->type == ValueType::PayloadListOp && pay->list_op->header == ListOp::kHasPrependedItems);
  CHECK(pay && pay->list_op->prepended_items.references[0].prim_path.empty());
  CHECK(field(doc, "/World", "inheritPaths")->list_op->explicit_items.strings[0] == "/Class");
  CHECK(field(doc, "/World", "specializes")->list_op->header == ListOp::kHasDeletedItems);
  CHECK(field(doc, "/World", "apiSchemas")->type == ValueType::TokenListOp);
  CHECK(field(doc, "/World", "variantSetNames")->list_op->explicit_items.strings.size() == 2);
  CHECK(field(doc, "/World", "variantSelection")->strings.size() == 4);
  CHECK(field(doc, "/World", "permission")->ints[0] == 1);
  CHECK(field(doc, "/World", "kind")->type == ValueType::Token);

  // Attribute conventions.
  CHECK(field(doc, "/World.purpose", "custom")->ints[0] == 1);
  CHECK(field(doc, "/World.purpose", "variability")->ints[0] == 1);
  CHECK(field(doc, "/World.purpose", "allowedTokens")->is_array);
  CHECK(str(doc, "/World.points", "typeName") == "point3f[]");
  CHECK(field(doc, "/World.points", "default")->reals.size() == 9);
  CHECK(field(doc, "/World.points", "interpolation")->type == ValueType::Token);
  // Half precision: 0.1 rounds to the nearest half (0.0999755859375).
  CHECK(field(doc, "/World.h", "default")->reals[0] == 0.0999755859375);
  // Quaternions are stored imaginary-first.
  const Value* rot = field(doc, "/World.rot", "default");
  CHECK(rot && rot->reals.size() == 4 && rot->reals[3] == 1 && rot->reals[0] == 0);
  CHECK(field(doc, "/World.xf", "default")->reals[12] == 5);
  // Time samples are sorted, and None is a value block.
  const Value* ts = field(doc, "/World.speed", "timeSamples");
  CHECK(ts && ts->time_samples && ts->time_samples->times == std::vector<double>({0, 5, 10}));
  CHECK(ts && ts->time_samples->values[1].type == ValueType::ValueBlock);
  // Connections, with relative paths anchored at the owning prim.
  CHECK(field(doc, "/World.output", "connectionPaths")->list_op->explicit_items.strings[0] == "/World.input");
  const Value* multi = field(doc, "/World.multi", "connectionPaths");
  CHECK(multi && multi->list_op->prepended_items.strings ==
                     std::vector<std::string>({"/World.input", "/World/Child.out"}));
  CHECK(str(doc, "/World.text", "default") == "tab\there \"quoted\" \\ done");
  CHECK(str(doc, "/World.file", "default") == "weird@name.png");
  CHECK(field(doc, "/World.big", "default")->ints[0] == -9000000000LL);
  CHECK(field(doc, "/World.ubig", "default")->uints[0] == 18000000000000000000ULL);
  CHECK(str(doc, "/World.op", "typeName") == "opaque");
  CHECK(field(doc, "/World", "propertyOrder")->strings.size() == 2);

  // Relationships.
  CHECK(field(doc, "/World.material:binding", "variability")->ints[0] == 1);
  CHECK(!field(doc, "/World.material:binding", "custom"));
  CHECK(field(doc, "/World.proxyPrim", "targetPaths")->list_op->prepended_items.strings[1] == "/World/Overridden");
  const Value* empty = field(doc, "/World.empty", "targetPaths");
  CHECK(empty && empty->list_op->header == ListOp::kMakeExplicit);

  // Hierarchy and variants.
  CHECK(field(doc, "/World", "primChildren")->strings ==
        std::vector<std::string>({"Child", "Overridden", "Template"}));
  CHECK(field(doc, "/World/Overridden", "specifier")->ints[0] == 1);
  CHECK(field(doc, "/World/Template", "specifier")->ints[0] == 2);
  CHECK(field(doc, "/World", "variantSetChildren")->strings == std::vector<std::string>({"shading", "lod"}));
  CHECK(field(doc, "/World{shading=}", "variantChildren")->strings == std::vector<std::string>({"blue", "red"}));
  CHECK(str(doc, "/World{shading=blue}", "documentation") == "Blue variant");
  CHECK(doc.FindSpec("/World{shading=red}InVariant") != nullptr);
  CHECK(doc.FindSpec("/World{shading=red}.tint") != nullptr);

  check_crate_round_trip(doc, "grammar fixture");

  // Text -> document -> text -> document is stable.
  CrateDocument again;
  CHECK(parse(ExportToUsda(doc), &again));
  std::string diff;
  const bool same = DocumentsEquivalent(doc, again, &diff);
  if (!same) std::fprintf(stderr, "grammar re-export: %s\n", diff.c_str());
  CHECK(same);
}

// Crate fixtures exported as USDA and parsed back give the same documents.
void test_crate_fixtures_round_trip() {
  for (const char* name : {"parity_crate_all_types.usdc", "parity_crate_scene.usdc", "parity_crate_scene_sub.usdc"}) {
    CrateDocument crate;
    std::string err;
    CHECK(ReadCrateFile(fixture(name), &crate, &err));
    // USDA lists every property, so give the crate document the complete list too.
    for (auto& spec : crate.specs) {
      if (spec.form != SpecForm::Prim && spec.form != SpecForm::Variant) continue;
      std::vector<std::string> props;
      for (const auto& other : crate.specs) {
        if ((other.form == SpecForm::Attribute || other.form == SpecForm::Relationship) &&
            other.path.compare(0, spec.path.size() + 1, spec.path + ".") == 0) {
          props.push_back(other.path.substr(spec.path.size() + 1));
        }
      }
      for (auto& f : spec.fields) {
        if (f.name == "properties") f.value.strings = props;
      }
      // variantChildren belongs on variant set specs; the all-types fixture also stores it on a
      // prim to exercise the writer, which text cannot express.
      spec.fields.erase(std::remove_if(spec.fields.begin(), spec.fields.end(),
                                       [&](const Field& f) { return f.name == "variantChildren" && spec.form == SpecForm::Prim; }),
                        spec.fields.end());
    }
    std::vector<std::string> skipped;
    const std::string text = ExportToUsda(crate, &skipped);
    CrateDocument parsed;
    UsdaImportError e;
    const bool ok = ImportUsda(text, &parsed, &e);
    // Text always records variant set names on the prim; crate fixtures written field by field
    // may leave variantSetChildren out.
    for (auto& spec : parsed.specs) {
      const Spec* original = crate.FindSpec(spec.path);
      // Same for an attribute typeName the fixture leaves out (text needs a type to declare).
      if (!original) continue;
      spec.fields.erase(std::remove_if(spec.fields.begin(), spec.fields.end(),
                                       [&](const Field& f) {
                                         return (f.name == "variantSetChildren" || f.name == "typeName") &&
                                                !original->FindField(f.name);
                                       }),
                        spec.fields.end());
    }
    if (!ok) std::fprintf(stderr, "%s as USDA: %zu:%zu %s\n", name, e.line, e.column, e.message.c_str());
    CHECK(ok);
    std::string diff;
    const bool same = ok && DocumentsEquivalent(crate, parsed, &diff);
    if (ok && !same) std::fprintf(stderr, "%s: %s\n", name, diff.c_str());
    CHECK(same);
  }
}

void test_errors() {
  CrateDocument doc;
  UsdaImportError e;
  CHECK(!parse("def \"A\" {}\n", &doc, &e));  // no header
  CHECK(e.message.find("header") != std::string::npos);
  CHECK(!parse("#usda 1.0\ndef \"A\"\n{\n    flaot x = 1\n}\n", &doc, &e));
  CHECK(e.line == 4 && e.message.find("flaot") != std::string::npos);
  CHECK(!parse("#usda 1.0\ndef \"A\"\n{\n    int x = 1.5\n}\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"A\"\n{\n    uchar x = 300\n}\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"A\"\n{\n    float3 x = (1, 2)\n}\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"A\"\n{\n    string s = \"open\n}\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"A\" {\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"9bad\" {\n}\n", &doc, &e));
  CHECK(!parse("#usda 1.0\ndef \"A\" (\n    references = @a.usda@ (bogus = 1)\n) {\n}\n", &doc, &e));
  UsdaImportOptions strict;
  strict.allow_unknown_metadata = false;
  CHECK(!ImportUsda("#usda 1.0\ndef \"A\" (\n    madeUp = 1\n) {\n}\n", &doc, &e, nullptr, strict));
  CHECK(ImportUsda("#usda 1.0\ndef \"A\" (\n    madeUp = 1\n) {\n}\n", &doc, &e));
  CHECK(field(doc, "/A", "madeUp")->type == ValueType::UnregisteredValue);
}

void test_small_forms() {
  CrateDocument doc;
  // Comments of every style, semicolons, CRLF line ends, and a #sdf legacy header.
  const std::string text =
      "#sdf 1.4.32\r\n/* block */ def \"A\" ( kind = \"component\"; active = 0 ) // tail\r\n{\r\n"
      "    int a = 1; int b = 2 # trailing\r\n    def \"B\"\r\n    {\r\n    }\r\n}\r\n";
  UsdaImportError e;
  const bool ok = parse(text, &doc, &e);
  if (!ok) std::fprintf(stderr, "small forms: %zu:%zu %s\n", e.line, e.column, e.message.c_str());
  CHECK(ok);
  CHECK(field(doc, "/A", "active") && field(doc, "/A", "active")->ints[0] == 0);
  CHECK(field(doc, "/A.b", "default") && field(doc, "/A.b", "default")->ints[0] == 2);
  CHECK(doc.FindSpec("/A/B"));

  // Relative paths: siblings, parents and property paths.
  CHECK(parse("#usda 1.0\ndef \"A\"\n{\n    def \"B\"\n    {\n        rel r = [<../C>, <.x>, <D>]\n    }\n}\n", &doc));
  const Value* r = field(doc, "/A/B.r", "targetPaths");
  CHECK(r && r->list_op->explicit_items.strings == std::vector<std::string>({"/A/C", "/A/B.x", "/A/B/D"}));

  // Repeated declarations merge into one spec; later list-op statements add to the same op.
  CHECK(parse("#usda 1.0\ndef \"A\"\n{\n    float x = 1\n    float x.timeSamples = { 1: 2 }\n"
              "    add rel r = </A>\n    delete rel r = </B>\n}\n",
              &doc));
  CHECK(field(doc, "/A.x", "default") && field(doc, "/A.x", "timeSamples"));
  const Value* rr = field(doc, "/A.r", "targetPaths");
  CHECK(rr && rr->list_op->header == (ListOp::kHasAddedItems | ListOp::kHasDeletedItems));

  // inf / nan / exponents.
  CHECK(parse("#usda 1.0\ndef \"A\"\n{\n    double[] d = [inf, -inf, nan, 1e3, -2.5E-1, .5]\n}\n", &doc));
  const Value* d = field(doc, "/A.d", "default");
  CHECK(d && d->reals.size() == 6 && std::isinf(d->reals[0]) && d->reals[1] < 0 && std::isnan(d->reals[2]) &&
        d->reals[3] == 1000 && d->reals[4] == -0.25 && d->reals[5] == 0.5);
}

// Random edits to valid text must never crash, hang or read out of bounds.
void test_fuzz() {
  std::string base;
  {
    CrateDocument doc;
    if (!ImportUsdaFile(fixture("parity_usda_grammar.usda"), &doc)) return;
    base = ExportToUsda(doc);
  }
  std::mt19937 rng(1234);
  const char alphabet[] = "{}()[]<>@\"'=,:;.#/\\ \n0123456789abcdefNone-";
  for (int iter = 0; iter < 3000; ++iter) {
    std::string t = base;
    const int edits = 1 + static_cast<int>(rng() % 4);
    for (int k = 0; k < edits && !t.empty(); ++k) {
      const std::size_t at = rng() % t.size();
      switch (rng() % 3) {
        case 0: t[at] = alphabet[rng() % (sizeof(alphabet) - 1)]; break;
        case 1: t.erase(at, 1 + rng() % 8); break;
        default: t.insert(at, 1, alphabet[rng() % (sizeof(alphabet) - 1)]);
      }
    }
    if (iter % 7 == 0) t.resize(rng() % (t.size() + 1));
    CrateDocument doc;
    UsdaImportError e;
    if (ImportUsda(t, &doc, &e)) {
      std::vector<std::uint8_t> bytes;
      std::string err;
      WriteCrate(doc, &bytes, &err);  // may refuse, must not crash
    }
  }
}

}  // namespace

int main() {
  test_grammar_fixture();
  test_crate_fixtures_round_trip();
  test_errors();
  test_small_forms();
  test_fuzz();
  if (g_failures) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("usda import: ok\n");
  return 0;
}

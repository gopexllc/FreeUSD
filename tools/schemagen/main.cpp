/* SPDX-License-Identifier: MIT */
// schemagen: reduce published OpenUSD schema definitions to the schema data FreeUSD ships.
//
//   freeusd_schemagen <out_dir> <lib>=<generatedSchema.usda>,<schema.usda> ...
//
// From generatedSchema.usda it keeps every class with its flattened properties, types,
// variability, fallback values and allowed tokens, and drops all documentation text. From
// schema.usda it takes only each class's base class and API schema kind, written into the
// class's customData as "baseSchema" and "apiSchemaType". Output: <out_dir>/<lib>.usda.
// Run by scripts/gen_schema_registry.py; see docs/schema-registry.md.

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/usdaImport.hpp"

using namespace freeusd::usdc;

namespace {

bool IsDocKey(const std::string& k) { return k == "userDocBrief" || k == "userDoc"; }

void StripDocs(Value* v) {
  if (v->type != ValueType::Dictionary || !v->dictionary) return;
  auto& d = *v->dictionary;
  Dictionary out;
  for (std::size_t i = 0; i < d.keys.size(); ++i) {
    if (IsDocKey(d.keys[i])) continue;
    out.keys.push_back(d.keys[i]);
    out.values.push_back(d.values[i]);
    StripDocs(&out.values.back());
  }
  d = std::move(out);
}

Value Token(const std::string& s) {
  Value v;
  v.type = ValueType::Token;
  v.strings = {s};
  return v;
}

std::string StrField(const Spec* s, const char* dict_key) {
  if (!s) return {};
  const Value* cd = s->FindField("customData");
  if (!cd || !cd->dictionary) return {};
  for (std::size_t i = 0; i < cd->dictionary->keys.size(); ++i) {
    if (cd->dictionary->keys[i] == dict_key && !cd->dictionary->values[i].strings.empty()) {
      return cd->dictionary->values[i].strings[0];
    }
  }
  return {};
}

std::string Base(const Spec* s) {
  if (!s) return {};
  const Value* inh = s->FindField("inheritPaths");
  if (!inh || !inh->list_op) return {};
  for (const Value* items : {&inh->list_op->explicit_items, &inh->list_op->prepended_items,
                             &inh->list_op->appended_items, &inh->list_op->added_items}) {
    if (!items->strings.empty()) return items->strings[0].substr(items->strings[0].rfind('/') + 1);
  }
  return {};
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <out_dir> <lib>=<generatedSchema.usda>,<schema.usda> ...\n", argv[0]);
    return 2;
  }
  const std::string out_dir = argv[1];
  for (int a = 2; a < argc; ++a) {
    const std::string arg = argv[a];
    const auto eq = arg.find('='), comma = arg.find(',');
    if (eq == std::string::npos || comma == std::string::npos) return 2;
    const std::string lib = arg.substr(0, eq);
    CrateDocument gen, src;
    UsdaImportError err;
    if (!ImportUsdaFile(arg.substr(eq + 1, comma - eq - 1), &gen, &err)) {
      std::fprintf(stderr, "%s: generatedSchema: %d:%d %s\n", lib.c_str(), err.line, err.column, err.message.c_str());
      return 1;
    }
    if (!ImportUsdaFile(arg.substr(comma + 1), &src, &err)) {
      std::fprintf(stderr, "%s: schema: %d:%d %s\n", lib.c_str(), err.line, err.column, err.message.c_str());
      return 1;
    }
    for (auto& spec : gen.specs) {
      std::vector<Field> kept;
      for (auto& f : spec.fields) {
        if (f.name == "documentation" || f.name == "comment") continue;
        if (f.name == "customData") {
          StripDocs(&f.value);
          if (f.value.dictionary && f.value.dictionary->keys.empty()) continue;
        }
        kept.push_back(std::move(f));
      }
      spec.fields = std::move(kept);
      // Root class prims: record base class and API kind from the schema source.
      if (spec.form != SpecForm::Prim || spec.path.size() < 2 || spec.path.find('/', 1) != std::string::npos) continue;
      const Spec* s = src.FindSpec(spec.path);
      const std::string base = Base(s);
      std::string api = StrField(s, "apiSchemaType");
      const std::string name = spec.path.substr(1);
      if (api.empty() && name.size() > 3 && name.compare(name.size() - 3, 3, "API") == 0 && name != "APISchemaBase") {
        api = "singleApply";  // the default kind for API schemas
      }
      Value* cd = nullptr;
      for (auto& f : spec.fields) {
        if (f.name == "customData") cd = &f.value;
      }
      if (!cd) {
        spec.fields.push_back({"customData", Value{}});
        cd = &spec.fields.back().value;
        cd->type = ValueType::Dictionary;
        cd->dictionary = std::make_shared<Dictionary>();
      }
      if (!base.empty()) cd->dictionary->keys.push_back("baseSchema"), cd->dictionary->values.push_back(Token(base));
      if (!api.empty()) cd->dictionary->keys.push_back("apiSchemaType"), cd->dictionary->values.push_back(Token(api));
    }
    std::string text = ExportToUsda(gen);
    const std::string banner =
        "# Schema data for " + lib + " reduced from OpenUSD v26.11 generatedSchema.usda and schema.usda\n"
        "# by tools/schemagen (documentation removed). Do not edit; run scripts/gen_schema_registry.py.\n";
    const auto nl = text.find('\n');
    text.insert(nl + 1, banner);
    std::ofstream o(out_dir + "/" + lib + ".usda", std::ios::binary);
    o << text;
    if (!o) return 1;
  }
  return 0;
}

/* SPDX-License-Identifier: MIT */
#include "freeusd/compose/schemaRegistry.hpp"

#include <algorithm>
#include <functional>
#include <set>
#include <string_view>

#include "freeusd/compose/stage.hpp"
#include "freeusd/usdc/reader.hpp"
#include "freeusd/usdc/usdaImport.hpp"

// Generated at build time from schemas/openusd-v26.11/*.usda (cmake/EmbedSchemas.cmake).
namespace freeusd::compose::detail {
struct EmbeddedSchemaFile {
  const char* library;
  const unsigned char* data;
  std::size_t size;
};
extern const EmbeddedSchemaFile kEmbeddedSchemaFiles[];
extern const std::size_t kEmbeddedSchemaFileCount;
}  // namespace freeusd::compose::detail

namespace freeusd::compose {

using freeusd::usdc::SpecForm;
using freeusd::usdc::Value;

const char* SchemaKindName(SchemaKind kind) noexcept {
  switch (kind) {
    case SchemaKind::AbstractBase:
      return "abstractBase";
    case SchemaKind::AbstractTyped:
      return "abstractTyped";
    case SchemaKind::ConcreteTyped:
      return "concreteTyped";
    case SchemaKind::NonAppliedAPI:
      return "nonApplied";
    case SchemaKind::SingleApplyAPI:
      return "singleApply";
    case SchemaKind::MultipleApplyAPI:
      return "multipleApply";
  }
  return "";
}

const SchemaProperty* SchemaInfo::FindProperty(const std::string& prop) const noexcept {
  for (const auto& p : properties) {
    if (p.name == prop) return &p;
  }
  return nullptr;
}

namespace {

constexpr std::string_view kInstance = "__INSTANCE_NAME__";

std::string DictToken(const Value* dict, const char* key) {
  if (!dict || !dict->dictionary) return {};
  for (std::size_t i = 0; i < dict->dictionary->keys.size(); ++i) {
    if (dict->dictionary->keys[i] == key && !dict->dictionary->values[i].strings.empty()) {
      return dict->dictionary->values[i].strings[0];
    }
  }
  return {};
}

std::vector<std::string> ListItems(const Value* v) {
  std::vector<std::string> out;
  if (!v) return out;
  if (!v->list_op) return v->strings;
  for (const Value* items : {&v->list_op->explicit_items, &v->list_op->prepended_items, &v->list_op->added_items,
                             &v->list_op->appended_items}) {
    out.insert(out.end(), items->strings.begin(), items->strings.end());
  }
  return out;
}

void Load(const char* library, std::string_view text, std::vector<SchemaInfo>* out) {
  freeusd::usdc::CrateDocument doc;
  if (!freeusd::usdc::ImportUsda(text, &doc)) return;
  for (const auto& spec : doc.specs) {
    if (spec.form != SpecForm::Prim || spec.path.size() < 2 || spec.path.find('/', 1) != std::string::npos) continue;
    SchemaInfo info;
    info.name = spec.path.substr(1);
    info.library = library;
    const Value* cd = spec.FindField("customData");
    info.base = DictToken(cd, "baseSchema");
    const std::string api = DictToken(cd, "apiSchemaType");
    const Value* type_name = spec.FindField("typeName");
    if (info.name == "Typed" || info.name == "APISchemaBase") info.kind = SchemaKind::AbstractBase;
    else if (api == "singleApply") info.kind = SchemaKind::SingleApplyAPI;
    else if (api == "multipleApply") info.kind = SchemaKind::MultipleApplyAPI;
    else if (api == "nonApplied") info.kind = SchemaKind::NonAppliedAPI;
    else if (type_name && !type_name->strings.empty() && !type_name->strings[0].empty()) info.kind = SchemaKind::ConcreteTyped;
    else info.kind = SchemaKind::AbstractTyped;
    info.builtin_api_schemas = ListItems(spec.FindField("apiSchemas"));
    const std::string prefix = spec.path + ".";
    for (const auto& ps : doc.specs) {
      if (ps.path.compare(0, prefix.size(), prefix) != 0) continue;
      if (ps.form != SpecForm::Attribute && ps.form != SpecForm::Relationship) continue;
      SchemaProperty p;
      p.name = ps.path.substr(prefix.size());
      p.relationship = ps.form == SpecForm::Relationship;
      if (const Value* tn = ps.FindField("typeName"); tn && !tn->strings.empty()) p.type_name = tn->strings[0];
      if (const Value* var = ps.FindField("variability"); var && !var->ints.empty()) p.uniform = var->ints[0] == 1;
      if (const Value* d = ps.FindField("default")) p.fallback = *d;
      if (const Value* at = ps.FindField("allowedTokens")) p.allowed_tokens = at->strings;
      info.properties.push_back(std::move(p));
    }
    std::sort(info.properties.begin(), info.properties.end(),
              [](const SchemaProperty& a, const SchemaProperty& b) { return DictionaryLess(a.name, b.name); });
    out->push_back(std::move(info));
  }
}

std::string ReplaceInstance(const std::string& name, const std::string& instance) {
  const auto at = name.find(kInstance);
  if (at == std::string::npos) return name;
  return name.substr(0, at) + instance + name.substr(at + kInstance.size());
}

}  // namespace

SchemaRegistry::SchemaRegistry() {
  for (std::size_t i = 0; i < detail::kEmbeddedSchemaFileCount; ++i) {
    const auto& f = detail::kEmbeddedSchemaFiles[i];
    Load(f.library, std::string_view(reinterpret_cast<const char*>(f.data), f.size), &schemas_);
  }
}

const SchemaRegistry& SchemaRegistry::Get() {
  static const SchemaRegistry registry;
  return registry;
}

const SchemaInfo* SchemaRegistry::Find(const std::string& name) const noexcept {
  for (const auto& s : schemas_) {
    if (s.name == name) return &s;
  }
  return nullptr;
}

bool SchemaRegistry::IsA(const std::string& schema, const std::string& base) const {
  std::string cur = schema;
  for (int guard = 0; guard < 64 && !cur.empty(); ++guard) {
    if (cur == base) return true;
    const SchemaInfo* s = Find(cur);
    if (!s) return false;
    cur = s->base;
  }
  return false;
}

std::vector<SchemaProperty> SchemaRegistry::PrimDefinition(const std::string& type_name,
                                                           const std::vector<std::string>& applied) const {
  std::vector<SchemaProperty> out;
  std::set<std::string> names, visited;
  auto add = [&](const SchemaInfo& s, const std::string& instance) {
    for (const auto& p : s.properties) {
      SchemaProperty q = p;
      if (s.kind == SchemaKind::MultipleApplyAPI) {
        if (instance.empty()) continue;
        q.name = ReplaceInstance(p.name, instance);
      }
      if (names.insert(q.name).second) out.push_back(std::move(q));
    }
  };
  std::function<void(const std::string&)> apply = [&](const std::string& entry) {
    if (!visited.insert(entry).second) return;
    const auto colon = entry.find(':');
    const std::string name = entry.substr(0, colon);
    const std::string instance = colon == std::string::npos ? std::string() : entry.substr(colon + 1);
    const SchemaInfo* s = Find(name);
    if (!s || s->kind == SchemaKind::NonAppliedAPI) return;
    add(*s, instance);
    for (const auto& b : s->builtin_api_schemas) apply(b);
  };
  if (const SchemaInfo* t = Find(type_name); t && t->kind == SchemaKind::ConcreteTyped) {
    add(*t, "");
    for (const auto& b : t->builtin_api_schemas) apply(b);
  }
  for (const auto& a : applied) apply(a);
  std::sort(out.begin(), out.end(),
            [](const SchemaProperty& a, const SchemaProperty& b) { return DictionaryLess(a.name, b.name); });
  return out;
}

}  // namespace freeusd::compose

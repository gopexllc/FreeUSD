// SPDX-License-Identifier: MIT
// Authoring on layers and stages. See docs/authoring.md.

#include "freeusd/compose/edit.hpp"
#include "freeusd/compose/schemaRegistry.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>

#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/writer.hpp"

namespace freeusd::compose {

namespace {

using freeusd::usdc::Field;
using freeusd::usdc::ListOp;
using freeusd::usdc::Spec;
using freeusd::usdc::SpecForm;
using freeusd::usdc::ValueType;

Value Tok(const std::string& s) {
  Value v;
  v.type = ValueType::Token;
  v.strings = {s};
  return v;
}

Value Int(ValueType t, std::int64_t i) {
  Value v;
  v.type = t;
  v.ints = {i};
  return v;
}

Value TokenVector(const std::vector<std::string>& names) {
  Value v;
  v.type = ValueType::TokenVector;
  v.is_array = false;
  v.strings = names;
  return v;
}

// Split a path into its parent and the last element, and say what kind of element it is.
enum class Elem { Root, Prim, Property, VariantSet, Variant };

Elem Split(const std::string& path, std::string* parent, std::string* name) {
  if (path == "/") return Elem::Root;
  if (path.back() == '}') {
    const std::size_t open = path.rfind('{');
    const std::size_t eq = path.find('=', open);
    const std::string set = path.substr(open + 1, eq - open - 1);
    const std::string sel = path.substr(eq + 1, path.size() - eq - 2);
    if (sel.empty()) {
      *parent = path.substr(0, open);
      *name = set;
      return Elem::VariantSet;
    }
    *parent = path.substr(0, open) + "{" + set + "=}";
    *name = sel;
    return Elem::Variant;
  }
  const std::size_t slash = path.rfind('/');
  const std::size_t brace = path.rfind('}');
  const std::size_t start = (brace != std::string::npos && (slash == std::string::npos || brace > slash)) ? brace : slash;
  const std::size_t dot = path.find('.', start);
  if (dot != std::string::npos) {
    *parent = path.substr(0, dot);
    *name = path.substr(dot + 1);
    return Elem::Property;
  }
  *name = path.substr(start + 1);
  *parent = start == 0 ? "/" : path.substr(0, path[start] == '}' ? start + 1 : start);
  return Elem::Prim;
}

const char* ChildField(Elem e) {
  switch (e) {
    case Elem::Prim: return "primChildren";
    case Elem::Property: return "properties";
    case Elem::VariantSet: return "variantSetChildren";
    case Elem::Variant: return "variantChildren";
    default: return "";
  }
}

std::vector<std::string>* ItemStrings(Value* v) { return &v->strings; }

std::size_t ItemCount(const Value& v) { return v.references.empty() ? v.strings.size() : v.references.size(); }

bool SameRef(const freeusd::usdc::Reference& a, const freeusd::usdc::Reference& b) {
  return a.asset_path == b.asset_path && a.prim_path == b.prim_path && a.layer_offset.offset == b.layer_offset.offset &&
         a.layer_offset.scale == b.layer_offset.scale;
}

// Remove from \p list every item that \p items holds.
void RemoveItems(Value* list, const Value& items) {
  for (const auto& r : items.references) {
    list->references.erase(std::remove_if(list->references.begin(), list->references.end(),
                                          [&](const freeusd::usdc::Reference& x) { return SameRef(x, r); }),
                           list->references.end());
  }
  for (const auto& s : items.strings) {
    list->strings.erase(std::remove(list->strings.begin(), list->strings.end(), s), list->strings.end());
  }
}

void InsertItems(Value* list, const Value& items, bool front) {
  if (list->type == ValueType::Invalid) {
    *list = items;
    list->references.clear();
    list->strings.clear();
  }
  list->type = items.type;
  list->is_array = items.is_array;
  if (front) {
    list->references.insert(list->references.begin(), items.references.begin(), items.references.end());
    list->strings.insert(list->strings.begin(), items.strings.begin(), items.strings.end());
  } else {
    list->references.insert(list->references.end(), items.references.begin(), items.references.end());
    list->strings.insert(list->strings.end(), items.strings.begin(), items.strings.end());
  }
}

std::string Trim(const std::string& s) {
  const std::size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
  return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

// Parse USDA text and return the document, or set \p err.
bool ParseDoc(const std::string& text, LayerData* doc, std::string* err) {
  freeusd::usdc::UsdaImportError e;
  if (!freeusd::usdc::ImportUsda(text, doc, &e)) {
    if (err) *err = e.message;
    return false;
  }
  return true;
}

bool IsCrateFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  char magic[8] = {};
  f.read(magic, 8);
  return f.gcount() == 8 && std::string(magic, 8) == "PXR-USDC";
}

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool WriteLayer(const LayerData& doc, const std::string& path, bool crate, std::string* err) {
  if (crate) return freeusd::usdc::WriteCrateFile(doc, path, err);
  std::ofstream f(path, std::ios::binary);
  if (!f) {
    if (err) *err = "cannot write " + path;
    return false;
  }
  f << freeusd::usdc::ExportToUsda(doc);
  return static_cast<bool>(f);
}

}  // namespace

bool ParseUsdaValue(const std::string& type_name, const std::string& literal, Value* out, std::string* err) {
  LayerData doc;
  if (!ParseDoc("#usda 1.0\ndef \"X\"\n{\n    " + type_name + " v = " + literal + "\n}\n", &doc, err)) return false;
  const Spec* s = doc.FindSpec("/X.v");
  const Value* v = s ? s->FindField("default") : nullptr;
  if (!v) {
    if (err) *err = "no value parsed";
    return false;
  }
  *out = *v;
  return true;
}

// ---- LayerEditor ----

LayerEditor::LayerEditor(LayerData* doc) : doc_(doc) {
  if (!doc_->FindSpec("/")) {
    Spec root;
    root.path = "/";
    root.form = SpecForm::Layer;
    doc_->specs.insert(doc_->specs.begin(), root);
  }
}

Spec* LayerEditor::Find(const std::string& path) {
  for (auto& s : doc_->specs) {
    if (s.path == path) return &s;
  }
  return nullptr;
}

const Value* LayerEditor::GetField(const std::string& path, const std::string& field) const {
  const Spec* s = doc_->FindSpec(path);
  return s ? s->FindField(field) : nullptr;
}

Spec* LayerEditor::Make(const std::string& path, SpecForm form) {
  std::string parent, name;
  const Elem e = Split(path, &parent, &name);
  Spec s;
  s.path = path;
  s.form = form;
  doc_->specs.push_back(s);
  if (e != Elem::Root) {
    Spec* p = Find(parent);
    if (p) {
      Value* kids = nullptr;
      for (auto& f : p->fields) {
        if (f.name == ChildField(e)) kids = &f.value;
      }
      if (!kids) {
        p->fields.push_back({ChildField(e), TokenVector({})});
        kids = &p->fields.back().value;
      }
      kids->strings.push_back(name);
    }
  }
  return &doc_->specs.back();
}

Spec* LayerEditor::CreatePrimSpec(const std::string& path, int specifier, std::string* err) {
  if (Spec* s = Find(path)) return s;
  std::string parent, name;
  const Elem e = Split(path, &parent, &name);
  if (e != Elem::Prim) {
    if (err) *err = "not a prim path: " + path;
    return nullptr;
  }
  if (parent != "/" && !Find(parent)) {
    std::string pp, pn;
    const Elem pe = Split(parent, &pp, &pn);
    if (pe == Elem::Variant) {
      if (!AddVariant(pp.substr(0, pp.rfind('{')), pp.substr(pp.rfind('{') + 1, pp.size() - pp.rfind('{') - 3), pn, err)) {
        return nullptr;
      }
    } else if (!CreatePrimSpec(parent, 1, err)) {
      return nullptr;
    }
  }
  Spec* s = Make(path, SpecForm::Prim);
  s->fields.push_back({"specifier", Int(ValueType::Specifier, specifier)});
  return s;
}

Spec* LayerEditor::CreatePropertySpec(const std::string& path, bool relationship, std::string* err) {
  if (Spec* s = Find(path)) return s;
  std::string parent, name;
  if (Split(path, &parent, &name) != Elem::Property || !Find(parent)) {
    if (err) *err = "no prim spec for property " + path;
    return nullptr;
  }
  return Make(path, relationship ? SpecForm::Relationship : SpecForm::Attribute);
}

bool LayerEditor::RemoveSpec(const std::string& path) {
  if (!Find(path)) return false;
  std::string parent, name;
  const Elem e = Split(path, &parent, &name);
  auto below = [&](const std::string& p) {
    if (p == path) return true;
    if (p.size() <= path.size() || p.compare(0, path.size(), path) != 0) return false;
    const char c = p[path.size()];
    return c == '/' || c == '.' || c == '{' || (path.back() == '}' && c != '\0');
  };
  doc_->specs.erase(std::remove_if(doc_->specs.begin(), doc_->specs.end(), [&](const Spec& s) { return below(s.path); }),
                    doc_->specs.end());
  if (Spec* p = Find(parent)) {
    for (auto it = p->fields.begin(); it != p->fields.end(); ++it) {
      if (it->name != ChildField(e)) continue;
      auto& v = it->value.strings;
      v.erase(std::remove(v.begin(), v.end(), name), v.end());
      if (v.empty()) p->fields.erase(it);
      break;
    }
  }
  return true;
}

void LayerEditor::SetField(const std::string& path, const std::string& field, const Value& value) {
  Spec* s = Find(path);
  if (!s) return;
  for (auto& f : s->fields) {
    if (f.name == field) {
      f.value = value;
      return;
    }
  }
  s->fields.push_back({field, value});
}

void LayerEditor::ClearField(const std::string& path, const std::string& field) {
  Spec* s = Find(path);
  if (!s) return;
  s->fields.erase(std::remove_if(s->fields.begin(), s->fields.end(), [&](const Field& f) { return f.name == field; }),
                  s->fields.end());
}

void LayerEditor::SetTimeSample(const std::string& path, double time, const Value& value) {
  Spec* s = Find(path);
  if (!s) return;
  Value* ts = nullptr;
  for (auto& f : s->fields) {
    if (f.name == "timeSamples") ts = &f.value;
  }
  if (!ts) {
    Value v;
    v.type = ValueType::TimeSamples;
    v.time_samples = std::make_shared<freeusd::usdc::TimeSamples>();
    s->fields.push_back({"timeSamples", v});
    ts = &s->fields.back().value;
  }
  if (!ts->time_samples) ts->time_samples = std::make_shared<freeusd::usdc::TimeSamples>();
  auto samples = std::make_shared<freeusd::usdc::TimeSamples>(*ts->time_samples);
  auto& times = samples->times;
  auto it = std::lower_bound(times.begin(), times.end(), time);
  const std::size_t i = static_cast<std::size_t>(it - times.begin());
  if (it != times.end() && *it == time) {
    samples->values[i] = value;
  } else {
    times.insert(it, time);
    samples->values.insert(samples->values.begin() + static_cast<long>(i), value);
  }
  ts->time_samples = samples;
}

void LayerEditor::AddListItems(const std::string& path, const std::string& field, ValueType list_type,
                               const Value& items, ListPosition position) {
  Spec* s = Find(path);
  if (!s) return;
  Value* v = nullptr;
  for (auto& f : s->fields) {
    if (f.name == field) v = &f.value;
  }
  if (!v) {
    Value nv;
    nv.type = list_type;
    nv.list_op = std::make_shared<ListOp>();
    s->fields.push_back({field, nv});
    v = &s->fields.back().value;
  }
  auto op = std::make_shared<ListOp>(v->list_op ? *v->list_op : ListOp());
  if (op->IsExplicit()) {
    RemoveItems(&op->explicit_items, items);
    InsertItems(&op->explicit_items, items, position == ListPosition::FrontOfPrepend);
    op->header |= ListOp::kHasExplicitItems;
  } else {
    // Like OpenUSD: only the list being added to is edited (an item already there moves);
    // the other list keeps its copy.
    const bool prepend = position == ListPosition::FrontOfPrepend || position == ListPosition::BackOfPrepend;
    const bool front = position == ListPosition::FrontOfPrepend || position == ListPosition::FrontOfAppend;
    auto* list = prepend ? &op->prepended_items : &op->appended_items;
    RemoveItems(list, items);
    InsertItems(list, items, front);
    if (ItemCount(op->prepended_items)) op->header |= ListOp::kHasPrependedItems;
    else op->header &= static_cast<std::uint8_t>(~ListOp::kHasPrependedItems);
    if (ItemCount(op->appended_items)) op->header |= ListOp::kHasAppendedItems;
    else op->header &= static_cast<std::uint8_t>(~ListOp::kHasAppendedItems);
  }
  v->list_op = op;
}

void LayerEditor::SetExplicitList(const std::string& path, const std::string& field, ValueType list_type,
                                  const Value& items) {
  Value v;
  v.type = list_type;
  auto op = std::make_shared<ListOp>();
  op->header = ListOp::kMakeExplicit | ListOp::kHasExplicitItems;
  op->explicit_items = items;
  v.list_op = op;
  SetField(path, field, v);
}

bool LayerEditor::AddVariant(const std::string& prim_path, const std::string& set, const std::string& variant,
                             std::string* err) {
  if (!Find(prim_path) && !CreatePrimSpec(prim_path, 1, err)) return false;
  const std::string set_path = prim_path + "{" + set + "=}";
  // Like OpenUSD's AddVariantSet: the name is (re)added at the back of the prepended
  // variantSets every time, which moves a name that is already there.
  Value names;
  names.type = ValueType::StringVector;
  names.strings = {set};
  AddListItems(prim_path, "variantSetNames", ValueType::StringListOp, names, ListPosition::BackOfPrepend);
  if (!Find(set_path)) Make(set_path, SpecForm::VariantSet);
  const std::string var_path = prim_path + "{" + set + "=" + variant + "}";
  if (!Find(var_path)) Make(var_path, SpecForm::Variant);
  return true;
}

// ---- StageEditor ----

std::unique_ptr<StageEditor> StageEditor::Open(const std::string& root_path, std::string* err,
                                               const StageOptions& options) {
  std::unique_ptr<StageEditor> e(new StageEditor());
  e->options_ = options;
  e->root_ = LayerCache::Resolve(root_path, "");
  e->target_ = e->root_;
  std::string oerr;
  e->stage_ = ComposedStage::Open(e->root_, e->options_, &oerr);
  if (!e->stage_) {
    if (err) *err = oerr;
    return nullptr;
  }
  e->dirty_ = false;
  return e;
}

std::unique_ptr<StageEditor> StageEditor::CreateNew(const std::string& root_path, std::string* err) {
  std::unique_ptr<StageEditor> e(new StageEditor());
  e->root_ = LayerCache::Resolve(root_path, "");
  e->target_ = e->root_;
  LayerData doc;
  if (!ParseDoc("#usda 1.0\n", &doc, err)) return nullptr;
  e->edited_[e->root_] = doc;
  e->crate_format_[e->root_] = Lower(root_path).size() > 5 && Lower(root_path).substr(Lower(root_path).size() - 5) == ".usdc";
  return e;
}

const ComposedStage& StageEditor::Stage() {
  if (dirty_ || !stage_) {
    auto cache = std::make_shared<LayerCache>();
    for (const auto& [id, doc] : edited_) cache->Add(id, doc);
    std::string err;
    auto s = ComposedStage::Open(root_, options_, &err, cache);
    if (s) stage_ = std::move(s);
    dirty_ = false;
  }
  return *stage_;
}

std::vector<std::string> StageEditor::LayerStack() {
  std::vector<std::string> out;
  for (const auto& e : Stage().RootLayerStack().layers) out.push_back(e.layer->Identifier());
  return out;
}

bool StageEditor::SetEditTarget(const std::string& layer, std::string* err) {
  const auto stack = LayerStack();
  for (const auto& id : stack) {
    if (id == layer || id == LayerCache::Resolve(layer, root_)) {
      target_ = id;
      return true;
    }
  }
  if (err) *err = "layer " + layer + " is not in the root layer stack";
  return false;
}

void StageEditor::SetEditVariant(const std::string& prim_path, const std::string& set, const std::string& variant) {
  variant_prim_ = prim_path;
  variant_set_ = set;
  variant_name_ = variant;
}

std::string StageEditor::Map(const std::string& path) const {
  if (variant_prim_.empty()) return path;
  if (path == variant_prim_) return path;
  if (path.size() > variant_prim_.size() && path.compare(0, variant_prim_.size(), variant_prim_) == 0 &&
      (path[variant_prim_.size()] == '/' || path[variant_prim_.size()] == '.')) {
    const std::string sel = variant_prim_ + "{" + variant_set_ + "=" + variant_name_ + "}";
    const std::string rest = path.substr(variant_prim_.size());
    return sel + (rest[0] == '/' ? rest.substr(1) : rest);
  }
  return path;
}

LayerEditor StageEditor::Target() {
  auto it = edited_.find(target_);
  if (it == edited_.end()) {
    const Layer* found = nullptr;
    for (const auto& e : Stage().RootLayerStack().layers) {
      if (e.layer->Identifier() == target_) found = e.layer.get();
    }
    LayerData doc = found ? found->Data() : LayerData();
    crate_format_[target_] = IsCrateFile(target_);
    it = edited_.emplace(target_, std::move(doc)).first;
  }
  return LayerEditor(&it->second);
}

void StageEditor::Touch() { dirty_ = true; }

bool StageEditor::EnsurePrimSpec(const std::string& path, std::string* err) {
  LayerEditor ed = Target();
  if (!ed.CreatePrimSpec(Map(path), 1, err)) return false;
  Touch();
  return true;
}

bool StageEditor::IsDefinedChain(const std::string& path) {
  for (std::string p = path; p != "/" && !p.empty(); p = p.substr(0, p.rfind('/') == 0 ? 1 : p.rfind('/'))) {
    if (!Stage().GetPrim(p) || Stage().ResolveSpecifier(p) == 1) return false;
  }
  return true;
}

bool StageEditor::DefinePrim(const std::string& path, const std::string& type_name, std::string* err) {
  // Like OpenUSD: a prim that is already defined (it and its ancestors) with this type, or
  // with any type when none is asked for, is left as it is.
  if (Stage().GetPrim(path) && IsDefinedChain(path)) {
    Value tn;
    const std::string cur = Stage().ResolveField(path, "typeName", &tn) && !tn.strings.empty() ? tn.strings[0] : "";
    if (type_name.empty() || cur == type_name) return true;
  }
  LayerEditor ed = Target();
  // Ancestors that are not defined on the stage become "def" with no type.
  std::vector<std::string> chain;
  for (std::string p = path; p != "/" && !p.empty(); p = p.substr(0, p.rfind('/') == 0 ? 1 : p.rfind('/'))) chain.push_back(p);
  std::reverse(chain.begin(), chain.end());
  for (std::size_t i = 0; i < chain.size(); ++i) {
    const std::string& p = chain[i];
    const bool last = i + 1 == chain.size();
    const ComposedPrim* cp = Stage().GetPrim(p);
    const bool defined = cp && Stage().ResolveSpecifier(p) != 1;
    if (!last && defined) continue;
    auto* s = ed.CreatePrimSpec(Map(p), 0, err);
    if (!s) return false;
    if (!defined || last) {
      Value spec;
      ed.SetField(Map(p), "specifier", Int(ValueType::Specifier, 0));
    }
    if (last && !type_name.empty()) ed.SetField(Map(p), "typeName", Tok(type_name));
    Touch();
  }
  return true;
}

bool StageEditor::OverridePrim(const std::string& path, std::string* err) {
  if (Stage().GetPrim(path)) return true;
  return EnsurePrimSpec(path, err);
}

bool StageEditor::CreateClassPrim(const std::string& path, std::string* err) {
  if (Stage().GetPrim(path) && Stage().ResolveSpecifier(path) == 2) return true;  // already a class
  LayerEditor ed = Target();
  if (!ed.CreatePrimSpec(Map(path), 2, err)) return false;
  ed.SetField(Map(path), "specifier", Int(ValueType::Specifier, 2));
  Touch();
  return true;
}

bool StageEditor::RemovePrim(const std::string& path, std::string* err) {
  LayerEditor ed = Target();
  if (!ed.RemoveSpec(Map(path))) return true;  // nothing authored here (OpenUSD only warns)
  Touch();
  return true;
}

bool StageEditor::CreateAttribute(const std::string& attr_path, const std::string& type_name, bool custom, bool uniform,
                                  std::string* err) {
  const std::string prim = attr_path.substr(0, attr_path.find('.', attr_path.rfind('/')));
  if (!EnsurePrimSpec(prim, err)) return false;
  LayerEditor ed = Target();
  const std::string p = Map(attr_path);
  if (!ed.CreatePropertySpec(p, false, err)) return false;
  ed.SetField(p, "custom", Int(ValueType::Bool, custom ? 1 : 0));
  ed.SetField(p, "typeName", Tok(type_name));
  ed.SetField(p, "variability", Int(ValueType::Variability, uniform ? 1 : 0));
  Touch();
  return true;
}

bool StageEditor::ComposedDefinition(const std::string& attr_path, std::string* type_name, bool* custom,
                                     bool* uniform) {
  const ComposedStage& st = Stage();
  Value type, c, var;
  if (st.ResolveField(attr_path, "typeName", &type) && !type.strings.empty() && !type.strings[0].empty()) {
    *type_name = type.strings[0];
    *custom = st.ResolveField(attr_path, "custom", &c) && !c.ints.empty() && c.ints[0] != 0;
    *uniform = st.ResolveField(attr_path, "variability", &var) && !var.ints.empty() && var.ints[0] != 0;
    return true;
  }
  // Not authored anywhere: the prim's schemas may define it (schema properties are not custom).
  const std::size_t dot = attr_path.find('.', attr_path.rfind('/'));
  if (dot == std::string::npos) return false;
  const std::string prim = attr_path.substr(0, dot);
  const std::string name = attr_path.substr(dot + 1);
  Value ptype;
  const std::string prim_type =
      st.ResolveField(prim, "typeName", &ptype) && !ptype.strings.empty() ? ptype.strings[0] : std::string();
  for (const auto& d : SchemaRegistry::Get().PrimDefinition(prim_type, st.AppliedApiSchemas(prim))) {
    if (d.name != name || d.relationship) continue;
    *type_name = d.type_name;
    *custom = false;
    *uniform = d.uniform;
    return true;
  }
  return false;
}

bool StageEditor::ComposedCustom(const std::string& prop_path) {
  // A property spec made in a weaker or new layer copies "custom" from the composed property;
  // one that exists nowhere yet is custom.
  if (Stage().PropertyKind(prop_path).empty()) return true;
  Value c;
  return Stage().ResolveField(prop_path, "custom", &c) && !c.ints.empty() && c.ints[0] != 0;
}

bool StageEditor::SetAttribute(const std::string& attr_path, const std::string& literal, std::optional<double> time,
                               std::string* err) {
  LayerEditor ed = Target();
  const std::string p = Map(attr_path);
  if (!ed.Find(p)) {
    // Like OpenUSD: the spec is made from the attribute's composed definition.
    std::string type_name;
    bool c = false, u = false;
    if (!ComposedDefinition(attr_path, &type_name, &c, &u) || type_name.empty()) {
      if (err) *err = "attribute " + attr_path + " has no type";
      return false;
    }
    if (!CreateAttribute(attr_path, type_name, c, u, err)) return false;
  }
  const Value* tn = ed.GetField(p, "typeName");
  Value v;
  if (!ParseUsdaValue(tn && !tn->strings.empty() ? tn->strings[0] : "", literal, &v, err)) return false;
  if (time) ed.SetTimeSample(p, *time, v);
  else ed.SetField(p, "default", v);
  Touch();
  return true;
}

bool StageEditor::ClearAttribute(const std::string& attr_path, std::string* err) {
  LayerEditor ed = Target();
  const std::string p = Map(attr_path);
  if (!ed.Find(p)) return true;  // like OpenUSD's Clear(): nothing authored here, nothing to do
  ed.ClearField(p, "default");
  ed.ClearField(p, "timeSamples");
  Touch();
  return true;
}

bool StageEditor::CreateRelationship(const std::string& rel_path, bool custom, std::string* err) {
  const std::string prim = rel_path.substr(0, rel_path.find('.', rel_path.rfind('/')));
  if (!EnsurePrimSpec(prim, err)) return false;
  LayerEditor ed = Target();
  const std::string p = Map(rel_path);
  const bool existed = ed.Find(p) != nullptr;
  if (!ed.CreatePropertySpec(p, true, err)) return false;
  if (!existed) {
    ed.SetField(p, "custom", Int(ValueType::Bool, custom ? 1 : 0));
    ed.SetField(p, "variability", Int(ValueType::Variability, 1));
  }
  Touch();
  return true;
}

namespace {
Value PathItems(const std::vector<std::string>& paths) {
  Value v;
  v.type = ValueType::PathVector;
  v.strings = paths;
  return v;
}
}  // namespace

bool StageEditor::SetTargets(const std::string& property_path, const std::vector<std::string>& targets, std::string* err) {
  LayerEditor ed = Target();
  const std::string p = Map(property_path);
  if (!ed.Find(p)) {
    std::string type_name;
    bool c = false, u = false;
    if (ComposedDefinition(property_path, &type_name, &c, &u) && !type_name.empty()) {
      if (!CreateAttribute(property_path, type_name, c, u, err)) return false;
    } else if (!CreateRelationship(property_path, ComposedCustom(property_path), err)) {
      return false;
    }
    ed = Target();
  }
  const Spec* s = ed.Find(p);
  const bool rel = s->form == SpecForm::Relationship;
  ed.SetExplicitList(p, rel ? "targetPaths" : "connectionPaths", ValueType::PathListOp, PathItems(targets));
  Touch();
  return true;
}

bool StageEditor::AddTarget(const std::string& property_path, const std::string& target, ListPosition position,
                            std::string* err) {
  LayerEditor ed = Target();
  const std::string p = Map(property_path);
  if (!ed.Find(p) && !CreateRelationship(property_path, ComposedCustom(property_path), err)) return false;
  ed = Target();
  const bool rel = ed.Find(p)->form == SpecForm::Relationship;
  ed.AddListItems(p, rel ? "targetPaths" : "connectionPaths", ValueType::PathListOp, PathItems({target}), position);
  Touch();
  return true;
}

bool StageEditor::SetMetadata(const std::string& path, const std::string& field, const std::string& literal,
                              std::string* err) {
  const bool property = path.find('.', path.rfind('/')) != std::string::npos;
  LayerData doc;
  const std::string text = property ? "#usda 1.0\ndef \"X\"\n{\n    custom double v (\n        " + field + " = " + literal +
                                          "\n    )\n}\n"
                                    : "#usda 1.0\ndef \"X\" (\n    " + field + " = " + literal + "\n)\n{\n}\n";
  if (!ParseDoc(text, &doc, err)) return false;
  const Spec* s = doc.FindSpec(property ? "/X.v" : "/X");
  const Value* v = s ? s->FindField(field) : nullptr;
  if (!v) {
    if (err) *err = "cannot parse metadata " + field;
    return false;
  }
  if (property) {
    LayerEditor ed = Target();
    if (!ed.Find(Map(path))) {
      std::string type_name;
      bool c = false, u = false;
      if (ComposedDefinition(path, &type_name, &c, &u) && !type_name.empty()) {
        if (!CreateAttribute(path, type_name, c, u, err)) return false;
      } else if (!CreateRelationship(path, ComposedCustom(path), err)) {
        return false;
      }
    }
  } else if (!EnsurePrimSpec(path, err)) {
    return false;
  }
  Target().SetField(Map(path), field, *v);
  Touch();
  return true;
}

bool StageEditor::ClearMetadata(const std::string& path, const std::string& field, std::string* err) {
  LayerEditor ed = Target();
  if (!ed.Find(Map(path))) {
    if (err) *err = "no spec for " + path;
    return false;
  }
  ed.ClearField(Map(path), field);
  Touch();
  return true;
}

bool StageEditor::AddArc(const std::string& prim_path, const std::string& kind, const std::string& item,
                         ListPosition position, std::string* err) {
  std::string field = kind == "inherits" ? "inheritPaths" : kind;
  if (field != "references" && field != "payload" && field != "inheritPaths" && field != "specializes") {
    if (err) *err = "unknown arc kind " + kind;
    return false;
  }
  LayerData doc;
  if (!ParseDoc("#usda 1.0\ndef \"X\" (\n    prepend " + kind + " = " + Trim(item) + "\n)\n{\n}\n", &doc, err)) return false;
  const Value* v = doc.FindSpec("/X") ? doc.FindSpec("/X")->FindField(field) : nullptr;
  if (!v || !v->list_op) {
    if (err) *err = "cannot parse " + kind + " item";
    return false;
  }
  if (!EnsurePrimSpec(prim_path, err)) return false;
  Target().AddListItems(Map(prim_path), field, v->type, v->list_op->prepended_items, position);
  Touch();
  return true;
}

bool StageEditor::ApplyApiSchema(const std::string& prim_path, const std::string& schema, std::string* err) {
  if (!EnsurePrimSpec(prim_path, err)) return false;
  LayerEditor ed = Target();
  const Value* existing = ed.GetField(Map(prim_path), "apiSchemas");
  if (existing && existing->list_op) {
    for (const Value* l : {&existing->list_op->explicit_items, &existing->list_op->prepended_items,
                           &existing->list_op->appended_items}) {
      if (std::find(l->strings.begin(), l->strings.end(), schema) != l->strings.end()) return true;
    }
  }
  Value t;
  t.type = ValueType::TokenVector;
  t.strings = {schema};
  ed.AddListItems(Map(prim_path), "apiSchemas", ValueType::TokenListOp, t, ListPosition::BackOfPrepend);
  Touch();
  return true;
}

bool StageEditor::AddVariant(const std::string& prim_path, const std::string& set, const std::string& variant,
                             std::string* err) {
  if (!EnsurePrimSpec(prim_path, err)) return false;
  if (!Target().AddVariant(Map(prim_path), set, variant, err)) return false;
  Touch();
  return true;
}

bool StageEditor::SetVariantSelection(const std::string& prim_path, const std::string& set, const std::string& variant,
                                      std::string* err) {
  if (!EnsurePrimSpec(prim_path, err)) return false;
  LayerEditor ed = Target();
  const Value* existing = ed.GetField(Map(prim_path), "variantSelection");
  Value v;
  if (existing) v = *existing;
  v.type = ValueType::VariantSelectionMap;
  bool done = false;
  for (std::size_t i = 0; i + 1 < v.strings.size(); i += 2) {
    if (v.strings[i] == set) {
      v.strings[i + 1] = variant;
      done = true;
    }
  }
  if (!done) {
    v.strings.push_back(set);
    v.strings.push_back(variant);
  }
  ed.SetField(Map(prim_path), "variantSelection", v);
  Touch();
  return true;
}

bool StageEditor::AddSublayer(const std::string& asset_path, std::string* err) {
  (void)err;
  LayerEditor ed = Target();
  const Value* existing = ed.GetField("/", "subLayers");
  Value names, offsets;
  if (existing) names = *existing;
  names.type = ValueType::StringVector;
  names.strings.push_back(asset_path);
  if (const Value* o = ed.GetField("/", "subLayerOffsets")) offsets = *o;
  offsets.type = ValueType::LayerOffsetVector;
  offsets.layer_offsets.resize(names.strings.size());
  ed.SetField("/", "subLayers", names);
  ed.SetField("/", "subLayerOffsets", offsets);
  Touch();
  return true;
}

bool StageEditor::Save(std::string* err) {
  for (const auto& [id, doc] : edited_) {
    const std::string lower = Lower(id);
    bool crate = crate_format_[id];
    if (lower.size() > 5 && lower.substr(lower.size() - 5) == ".usda") crate = false;
    if (lower.size() > 5 && lower.substr(lower.size() - 5) == ".usdc") crate = true;
    if (lower.find(".usdz[") != std::string::npos || (lower.size() > 5 && lower.substr(lower.size() - 5) == ".usdz")) {
      if (err) *err = "cannot save into a package: " + id;
      return false;
    }
    if (!WriteLayer(doc, id, crate, err)) return false;
  }
  return true;
}

std::string StageEditor::ExportUsda(const std::string& identifier) {
  std::string id = identifier.empty() ? root_ : identifier;
  for (const auto& l : LayerStack()) {
    if (l == identifier || l == LayerCache::Resolve(identifier, root_)) id = l;
  }
  auto it = edited_.find(id);
  if (it != edited_.end()) return freeusd::usdc::ExportToUsda(it->second);
  for (const auto& e : Stage().RootLayerStack().layers) {
    if (e.layer->Identifier() == id) return freeusd::usdc::ExportToUsda(e.layer->Data());
  }
  return std::string();
}

bool StageEditor::Export(const std::string& path, std::string* err) {
  Target();
  const std::string lower = Lower(path);
  const bool crate = lower.size() > 5 && lower.substr(lower.size() - 5) == ".usdc";
  return WriteLayer(edited_[target_], path, crate, err);
}

bool StageEditor::Apply(const std::vector<std::string>& f, std::string* err) {
  if (f.empty()) {
    if (err) *err = "empty command";
    return false;
  }
  const std::string& c = f[0];
  auto arg = [&](std::size_t i) { return i < f.size() ? f[i] : std::string(); };
  auto pos = [&](std::size_t i, ListPosition* out) {
    const std::string s = arg(i);
    if (s.size() != 1 || s[0] < '0' || s[0] > '3') return false;
    *out = static_cast<ListPosition>(s[0] - '0');
    return true;
  };
  auto num = [&](const std::string& s, double* out) {
    try {
      std::size_t used = 0;
      *out = std::stod(s, &used);
      return used == s.size();
    } catch (const std::exception&) {
      return false;
    }
  };
  ListPosition p = ListPosition::BackOfPrepend;
  double t = 0;
  if (c == "target") return SetEditTarget(arg(1), err);
  if (c == "variant") return SetEditVariant(arg(1), arg(2), arg(3)), true;
  if (c == "novariant") return SetEditVariant("", "", ""), true;
  if (c == "define") return DefinePrim(arg(1), arg(2), err);
  if (c == "over") return OverridePrim(arg(1), err);
  if (c == "class") return CreateClassPrim(arg(1), err);
  if (c == "remove") return RemovePrim(arg(1), err);
  if (c == "attr") return CreateAttribute(arg(1), arg(2), arg(3) == "1", arg(4) == "1", err);
  if (c == "set") return SetAttribute(arg(1), arg(2), {}, err);
  if (c == "setat") {
    if (!num(arg(2), &t)) {
      if (err) *err = "bad time " + arg(2);
      return false;
    }
    return SetAttribute(arg(1), arg(3), t, err);
  }
  if (c == "clear") return ClearAttribute(arg(1), err);
  if (c == "rel") return CreateRelationship(arg(1), arg(2) == "1", err);
  if (c == "targets") return SetTargets(arg(1), std::vector<std::string>(f.begin() + std::min<std::size_t>(2, f.size()), f.end()), err);
  if (c == "meta") return SetMetadata(arg(1), arg(2), arg(3), err);
  if (c == "api") return ApplyApiSchema(arg(1), arg(2), err);
  if (c == "addvariant") return AddVariant(arg(1), arg(2), arg(3), err);
  if (c == "select") return SetVariantSelection(arg(1), arg(2), arg(3), err);
  if (c == "sublayer") return AddSublayer(arg(1), err);
  if (c == "save") return Save(err);
  if (c == "addtarget" || c == "arc") {
    if (!pos(c == "arc" ? 4 : 3, &p)) {
      if (err) *err = "bad list position (0-3)";
      return false;
    }
    return c == "arc" ? AddArc(arg(1), arg(2), arg(3), p, err) : AddTarget(arg(1), arg(2), p, err);
  }
  if (err) *err = "unknown command " + c;
  return false;
}

}  // namespace freeusd::compose

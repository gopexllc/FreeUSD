/* SPDX-License-Identifier: MIT */
// Spec-driven composition engine (clean-room; written from AOUSD Core Specification 1.0
// chapters 10 to 12 and observed behavior, never from another implementation's source).

#include "freeusd/compose/stage.hpp"
#include "freeusd/compose/schemaRegistry.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <cmath>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/usdc/spline.hpp"
#include "freeusd/ar/packageUtils.hpp"
#include "freeusd/usdz/package.hpp"

namespace freeusd::compose {

using freeusd::usdc::Dictionary;
using freeusd::usdc::ListOp;
using freeusd::usdc::Reference;
using freeusd::usdc::Spec;
using freeusd::usdc::SpecForm;
using freeusd::usdc::ValueType;

const char* ArcTypeName(ArcType t) noexcept {
  switch (t) {
    case ArcType::Root: return "root";
    case ArcType::Inherit: return "inherit";
    case ArcType::Variant: return "variant";
    case ArcType::Relocate: return "relocate";
    case ArcType::Reference: return "reference";
    case ArcType::Payload: return "payload";
    case ArcType::Specialize: return "specialize";
  }
  return "?";
}

// ---- paths ------------------------------------------------------------------------------------

namespace {

// Parent of a prim path; variant selections count as their own element.
std::string ParentPath(const std::string& p) {
  if (p == "/" || p.empty()) return std::string();
  if (p.back() == '}') {
    const std::size_t open = p.rfind('{');
    return open == std::string::npos ? std::string() : p.substr(0, open);
  }
  const std::size_t slash = p.rfind('/');
  const std::size_t brace = p.rfind('}');
  if (brace != std::string::npos && (slash == std::string::npos || brace > slash)) return p.substr(0, brace + 1);
  if (slash == std::string::npos) return std::string();
  return slash == 0 ? "/" : p.substr(0, slash);
}

std::string LastElement(const std::string& p) {
  const std::string parent = ParentPath(p);
  if (parent.empty()) return p;
  std::string rest = p.substr(parent.size());
  if (!rest.empty() && rest[0] == '/') rest.erase(0, 1);
  return rest;
}

std::string ChildPath(const std::string& parent, const std::string& name) {
  if (!name.empty() && name[0] == '{') return parent + name;
  if (parent == "/" || (!parent.empty() && parent.back() == '}')) return parent + name;
  return parent + "/" + name;
}

// Number of prim name elements (variant selections do not count).
int Depth(const std::string& p) {
  if (p == "/") return 0;
  int d = 0;
  bool in_brace = false;
  bool at_start = true;
  for (char c : p) {
    if (c == '{') in_brace = true;
    else if (c == '}') {
      in_brace = false;
      at_start = true;
    } else if (c == '/') at_start = true;
    else if (!in_brace && at_start) {
      ++d;
      at_start = false;
    }
  }
  return d;
}

bool HasPrefix(const std::string& p, const std::string& prefix) {
  if (prefix == "/") return !p.empty() && p[0] == '/';
  if (p.size() < prefix.size() || p.compare(0, prefix.size(), prefix) != 0) return false;
  if (p.size() == prefix.size()) return true;
  const char c = p[prefix.size()];
  return c == '/' || c == '.' || c == '{' || c == '[';
}

std::string ReplacePrefix(const std::string& p, const std::string& from, const std::string& to) {
  if (from == "/") {
    if (to == "/") return p;
    return p == "/" ? to : to + p;
  }
  const std::string rest = p.substr(from.size());
  if (to == "/") return rest.empty() ? "/" : (rest[0] == '/' ? rest : "/" + rest);
  return to + rest;
}

// Apply the longest matching (source -> target) pair; empty when none matches.
using Pairs = std::vector<std::pair<std::string, std::string>>;
Pairs ComposeMaps(const Pairs& outer, const Pairs& inner);

std::string MapThrough(const std::vector<std::pair<std::string, std::string>>& pairs, const std::string& p) {
  const std::pair<std::string, std::string>* best = nullptr;
  for (const auto& pr : pairs) {
    if (HasPrefix(p, pr.first) && (!best || pr.first.size() > best->first.size())) best = &pr;
  }
  if (!best) return std::string();
  // The result must not fall inside a deeper target of another pair: that region belongs to
  // that pair (so the mapping stays one-to-one and invertible).
  const std::string r = ReplacePrefix(p, best->first, best->second);
  for (const auto& pr : pairs) {
    if (&pr != best && pr.second.size() > best->second.size() && HasPrefix(r, pr.second)) return std::string();
  }
  return r;
}

std::string StripVariants(const std::string& p) {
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
      // "/A{v=x}B" -> "/A/B"
      if (i + 1 < p.size() && p[i + 1] != '/' && p[i + 1] != '.' && p[i + 1] != '{') out += '/';
      continue;
    }
    if (!in_brace) out += c;
  }
  return out.empty() ? "/" : out;
}

}  // namespace

// ---- layers -----------------------------------------------------------------------------------

Layer::Layer(std::string identifier, LayerData data) : identifier_(std::move(identifier)), data_(std::move(data)) {
  for (std::size_t i = 0; i < data_.specs.size(); ++i) index_[data_.specs[i].path] = i;
}

const Spec* Layer::FindSpec(const std::string& path) const noexcept {
  auto it = index_.find(path);
  return it == index_.end() ? nullptr : &data_.specs[it->second];
}

const Value* Layer::FindField(const std::string& path, const std::string& field) const noexcept {
  const Spec* s = FindSpec(path);
  return s ? s->FindField(field) : nullptr;
}

void LayerCache::Add(const std::string& identifier, LayerData data) {
  layers_[identifier] = std::make_shared<const Layer>(identifier, std::move(data));
}

std::string LayerCache::Resolve(const std::string& asset_path, const std::string& anchor) {
  return freeusd::ar::AnchorAssetPath(asset_path, anchor);
}

std::shared_ptr<const Layer> LayerCache::Open(const std::string& asset_path, const std::string& anchor,
                                              std::string* err) {
  if (layers_.count(asset_path)) return layers_[asset_path];
  const std::string id = Resolve(asset_path, anchor);
  auto it = layers_.find(id);
  if (it != layers_.end()) return it->second;
  auto failed = failures_.find(id);
  if (failed != failures_.end()) {
    if (err) *err = failed->second;
    return nullptr;
  }
  auto fail = [&](const std::string& why) -> std::shared_ptr<const Layer> {
    failures_[id] = why;
    if (err) *err = why;
    return nullptr;
  };
  std::vector<std::uint8_t> bytes;
  std::string aerr;
  if (!freeusd::ar::ReadAsset(id, &bytes, &aerr)) return fail(aerr.rfind("cannot open", 0) == 0 ? "cannot open @" + id + "@" : aerr);
  if (freeusd::usdz::Package::LooksLikePackage(bytes.data(), bytes.size())) {
    // A package (possibly packaged inside another): its root layer is the first entry. Name
    // that layer by its entry so that relative paths resolve inside the package.
    freeusd::usdz::Package pkg;
    std::string perr;
    if (!pkg.Open(bytes.data(), bytes.size(), &perr)) return fail(id + ": " + perr);
    const freeusd::usdz::Entry* e = pkg.RootLayer();
    if (!e) return fail(id + ": package has no root layer");
    auto layer = Open(freeusd::ar::JoinPackageRelativePath(id, e->name), std::string(), err);
    if (layer) layers_[id] = layer;
    return layer;
  }
  LayerData data;
  std::string rerr;
  if (freeusd::usdc::LooksLikeCrate(bytes.data(), bytes.size())) {
    if (!freeusd::usdc::ReadCrate(bytes.data(), bytes.size(), &data, &rerr)) return fail(id + ": " + rerr);
  } else {
    freeusd::usdc::UsdaImportError e;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!freeusd::usdc::ImportUsda(text, &data, &e)) {
      return fail(id + ":" + std::to_string(e.line) + ":" + std::to_string(e.column) + ": " + e.message);
    }
  }
  auto layer = std::make_shared<const Layer>(id, std::move(data));
  layers_[id] = layer;
  return layer;
}

// ---- list ops -----------------------------------------------------------------------------------

namespace {

template <typename T>
struct Tagged {
  T item;
  int origin;  // layer index within the stack that authored the item
};

template <typename T, typename Eq>
void ApplyList(std::vector<Tagged<T>>* cur, const ListOp& op, const std::vector<T>& expl, const std::vector<T>& add,
               const std::vector<T>& pre, const std::vector<T>& app, const std::vector<T>& del, const std::vector<T>& ord,
               int origin, Eq eq) {
  auto find = [&](const T& x) {
    return std::find_if(cur->begin(), cur->end(), [&](const Tagged<T>& t) { return eq(t.item, x); });
  };
  if (op.IsExplicit()) {
    cur->clear();
    for (const T& x : expl) {
      if (find(x) == cur->end()) cur->push_back({x, origin});
    }
    return;
  }
  for (const T& x : del) {
    auto it = find(x);
    if (it != cur->end()) cur->erase(it);
  }
  for (const T& x : add) {
    if (find(x) == cur->end()) cur->push_back({x, origin});
  }
  if (!pre.empty()) {
    std::vector<Tagged<T>> front;
    for (const T& x : pre) {
      auto it = find(x);
      if (it != cur->end()) cur->erase(it);
      if (std::none_of(front.begin(), front.end(), [&](const Tagged<T>& t) { return eq(t.item, x); })) front.push_back({x, origin});
    }
    cur->insert(cur->begin(), front.begin(), front.end());
  }
  for (const T& x : app) {
    auto it = find(x);
    if (it != cur->end()) cur->erase(it);
    cur->push_back({x, origin});
  }
  if (!ord.empty()) {
    std::vector<Tagged<T>> ordered;
    for (const T& x : ord) {
      auto it = find(x);
      if (it != cur->end()) {
        ordered.push_back(*it);
        cur->erase(it);
      }
    }
    // Items not named keep their relative order after the ordered ones' first position.
    ordered.insert(ordered.end(), cur->begin(), cur->end());
    *cur = std::move(ordered);
  }
}

bool RefEq(const Reference& a, const Reference& b) {
  return a.asset_path == b.asset_path && a.prim_path == b.prim_path && a.layer_offset.offset == b.layer_offset.offset &&
         a.layer_offset.scale == b.layer_offset.scale;
}

// Items of one list of a list op as strings (paths, tokens, strings) or references.
const std::vector<std::string>& Strs(const Value& v) { return v.strings; }
const std::vector<Reference>& Refs(const Value& v) { return v.references; }

void ApplyStringListOp(std::vector<Tagged<std::string>>* cur, const Value& v, int origin) {
  if (!v.list_op) {
    // A plain vector value acts as an explicit list.
    if (!v.strings.empty() || v.type == ValueType::TokenVector || v.type == ValueType::StringVector ||
        v.type == ValueType::PathVector || v.is_array) {
      cur->clear();
      for (const auto& s : v.strings) cur->push_back({s, origin});
    }
    return;
  }
  const ListOp& op = *v.list_op;
  auto get = [&](std::uint8_t bit, const Value& items) -> std::vector<std::string> {
    return (op.header & bit) ? Strs(items) : std::vector<std::string>();
  };
  ApplyList<std::string>(cur, op, get(ListOp::kHasExplicitItems, op.explicit_items), get(ListOp::kHasAddedItems, op.added_items),
                         get(ListOp::kHasPrependedItems, op.prepended_items), get(ListOp::kHasAppendedItems, op.appended_items),
                         get(ListOp::kHasDeletedItems, op.deleted_items), get(ListOp::kHasOrderedItems, op.ordered_items), origin,
                         [](const std::string& a, const std::string& b) { return a == b; });
}

void ApplyRefListOp(std::vector<Tagged<Reference>>* cur, const Value& v, int origin) {
  if (v.type == ValueType::Payload) {
    cur->clear();
    for (const auto& r : v.references) cur->push_back({r, origin});
    return;
  }
  if (!v.list_op) return;
  const ListOp& op = *v.list_op;
  auto get = [&](std::uint8_t bit, const Value& items) -> std::vector<Reference> {
    return (op.header & bit) ? Refs(items) : std::vector<Reference>();
  };
  ApplyList<Reference>(cur, op, get(ListOp::kHasExplicitItems, op.explicit_items), get(ListOp::kHasAddedItems, op.added_items),
                       get(ListOp::kHasPrependedItems, op.prepended_items), get(ListOp::kHasAppendedItems, op.appended_items),
                       get(ListOp::kHasDeletedItems, op.deleted_items), get(ListOp::kHasOrderedItems, op.ordered_items), origin, RefEq);
}

int ArcRank(ArcType t) {
  switch (t) {
    case ArcType::Root: return 0;
    case ArcType::Inherit: return 1;
    case ArcType::Variant: return 2;
    case ArcType::Relocate: return 3;
    case ArcType::Reference: return 4;
    case ArcType::Payload: return 5;
    case ArcType::Specialize: return 6;
  }
  return 7;
}

}  // namespace

// ---- the engine -----------------------------------------------------------------------------------

namespace clipdetail {
struct ClipSet;
}  // namespace clipdetail

struct ComposedStage::Impl {
  /// Value clip sets for the attributes of the prim with index \p idx, strongest first.
  std::vector<clipdetail::ClipSet> ClipSetsFor(const PrimIndex& idx);
  bool ClipsFor(const ComposedStage& stage, const std::string& attr_path, std::vector<clipdetail::ClipSet>* sets,
                const PrimIndex** idx, std::string* prop);
  ComposedStage* stage = nullptr;
  std::shared_ptr<LayerCache> cache;
  StageOptions options;
  const LayerStack* root_stack = nullptr;

  bool Loaded(const std::string& path) const { return EffectiveLoadRule(options, path) != LoadRule::None; }
  std::map<std::string, std::unique_ptr<LayerStack>> stacks;
  std::map<std::string, std::unique_ptr<PrimIndex>> indexes;
  std::set<std::string> in_progress;
  std::vector<std::string>* errors = nullptr;

  void Error(const std::string& e) {
    if (errors && std::find(errors->begin(), errors->end(), e) == errors->end()) errors->push_back(e);
  }

  // ---- layer stacks ----

  // Expression variables of a stack rooted at \p root opened from a stack with \p inherited.
  static ExprVariables StackVariables(const Layer& root, const ExprVariables* inherited) {
    ExprVariables vars;
    const Value* v = root.FindField("/", "expressionVariables");
    if (v && v->dictionary) vars = VariablesFromDictionary(*v->dictionary);
    if (inherited) {
      for (const auto& [k, val] : *inherited) vars[k] = val;
    }
    return vars;
  }

  static std::string VariablesKey(const ExprVariables& vars) {
    std::string k;
    for (const auto& [name, v] : vars) k += "\n" + name + "=" + std::to_string(static_cast<int>(v.kind)) + v.ToJson();
    return k;
  }

  // Evaluate an asset path or selection that may be a variable expression. Returns false (and
  // reports) when evaluation fails or does not give a string.
  bool EvalString(const std::string& text, const LayerStack& st, const std::string& what, std::string* out) {
    if (!IsVariableExpression(text)) {
      *out = text;
      return true;
    }
    const ExprResult r = EvaluateVariableExpression(text, st.expression_variables);
    if (!r.errors.empty()) {
      Error(what + " " + text + ": " + r.errors[0]);
      return false;
    }
    if (r.value.kind == ExprValue::Kind::None) {
      *out = std::string();
      return true;
    }
    if (r.value.kind != ExprValue::Kind::String) {
      Error(what + " " + text + ": expression must evaluate to a string");
      return false;
    }
    *out = r.value.s;
    return true;
  }

  const LayerStack* StackFor(const std::shared_ptr<const Layer>& root, const ExprVariables* inherited = nullptr) {
    ExprVariables vars = StackVariables(*root, inherited);
    const std::string key = root->Identifier() + VariablesKey(vars);
    auto it = stacks.find(key);
    if (it != stacks.end()) return it->second.get();
    auto st = std::make_unique<LayerStack>();
    st->root_identifier = root->Identifier();
    st->key = key;
    st->expression_variables = std::move(vars);
    std::vector<std::string> chain;
    AddLayer(st.get(), root, LayerOffset{}, &chain);
    for (const auto& e : st->layers) {
      const Value* rel = e.layer->FindField("/", "layerRelocates");
      if (!rel) continue;
      for (std::size_t i = 0; i + 1 < rel->strings.size(); i += 2) {
        const std::string& from = rel->strings[i];
        const std::string& to = rel->strings[i + 1];
        if (from == to || Depth(from) < 1 || Depth(to) < 1 || HasPrefix(to, from) || HasPrefix(from, to)) {
          Error("invalid relocate <" + from + "> -> <" + to + "> in @" + e.layer->Identifier() + "@");
          continue;
        }
        if (st->relocates.count(from) || st->relocates_by_target.count(to)) continue;  // stronger layer wins
        st->relocates[from] = to;
        st->relocates_by_target[to] = from;
      }
    }
    const LayerStack* out = st.get();
    stacks[key] = std::move(st);
    return out;
  }

  void AddLayer(LayerStack* st, const std::shared_ptr<const Layer>& layer, LayerOffset offset, std::vector<std::string>* chain) {
    st->layers.push_back({layer, offset});
    chain->push_back(layer->Identifier());
    const Value* subs = layer->FindField("/", "subLayers");
    const Value* offs = layer->FindField("/", "subLayerOffsets");
    if (subs) {
      for (std::size_t i = 0; i < subs->strings.size(); ++i) {
        std::string err;
        std::string asset;
        if (!EvalString(subs->strings[i], *st, "sublayer", &asset) || asset.empty()) continue;
        auto sub = cache->Open(asset, layer->Identifier(), &err);
        if (!sub) {
          Error("sublayer @" + subs->strings[i] + "@ of @" + layer->Identifier() + "@: " + err);
          continue;
        }
        if (std::find(chain->begin(), chain->end(), sub->Identifier()) != chain->end()) {
          Error("sublayer cycle at @" + sub->Identifier() + "@");
          continue;
        }
        LayerOffset lo;
        if (offs && i < offs->layer_offsets.size()) {
          lo.offset = offs->layer_offsets[i].offset;
          lo.scale = offs->layer_offsets[i].scale;
          if (lo.scale <= 0) {
            Error("sublayer offset with non-positive scale in @" + layer->Identifier() + "@");
            lo = LayerOffset{};
          }
        }
        AddLayer(st, sub, offset.Compose(lo), chain);
      }
    }
    chain->pop_back();
  }

  // ---- list ops composed over a layer stack at a path ----

  std::vector<Tagged<std::string>> ComposeStrings(const LayerStack& st, const std::string& path, const std::string& field) const {
    std::vector<Tagged<std::string>> cur;
    for (int i = static_cast<int>(st.layers.size()) - 1; i >= 0; --i) {
      const Value* v = st.layers[static_cast<std::size_t>(i)].layer->FindField(path, field);
      if (v) ApplyStringListOp(&cur, *v, i);
    }
    return cur;
  }

  std::vector<Tagged<Reference>> ComposeRefs(const LayerStack& st, const std::string& path, const std::string& field) const {
    std::vector<Tagged<Reference>> cur;
    for (int i = static_cast<int>(st.layers.size()) - 1; i >= 0; --i) {
      const Value* v = st.layers[static_cast<std::size_t>(i)].layer->FindField(path, field);
      if (v) ApplyRefListOp(&cur, *v, i);
    }
    return cur;
  }

  bool HasSpecs(const LayerStack& st, const std::string& path) const {
    for (const auto& e : st.layers) {
      if (e.layer->FindSpec(path)) return true;
    }
    return false;
  }

  // ---- prim indexes ----

  static std::string Key(const LayerStack* st, const std::string& path, bool defer, bool payloads) {
    return st->key + "\n" + path + (defer ? "\n1" : "\n0") + (payloads ? "" : "\nunloaded");
  }

  // \p payloads: whether payload arcs introduced at this namespace level are composed. As in
  // OpenUSD, that is decided by the stage prim whose index is being built, also for payloads
  // reached through its references.
  const PrimIndex& Get(const LayerStack* st, const std::string& path, bool defer, bool payloads) {
    const std::string key = Key(st, path, defer, payloads);
    auto it = indexes.find(key);
    if (it != indexes.end()) return *it->second;
    auto idx = std::make_unique<PrimIndex>();
    if (in_progress.count(key)) {
      // A cycle through composition arcs: return an index with only the local site.
      PrimIndexNode n;
      n.stack = st;
      n.path = path;
      idx->nodes.push_back(n);
      idx->strength_order = {0};
      Error("composition cycle at <" + path + ">");
      const PrimIndex& ref = *idx;
      indexes[key + "\ncycle"] = std::move(idx);
      return ref;
    }
    in_progress.insert(key);
    idx->payloads_included = payloads;
    Compute(st, path, defer, idx.get());
    in_progress.erase(key);
    const PrimIndex& ref = *idx;
    indexes[key] = std::move(idx);
    return ref;
  }

  // Copy \p src's nodes into \p dst under node \p attach_parent (src node 0 becomes \p root_as).
  int Graft(PrimIndex* dst, const PrimIndex& src, int attach_parent, const PrimIndexNode& root_as) {
    const int base = static_cast<int>(dst->nodes.size());
    const int src_depth = Depth(StripVariants(src.nodes[0].path));
    for (std::size_t i = 0; i < src.nodes.size(); ++i) {
      PrimIndexNode n = src.nodes[i];
      if (i == 0) {
        PrimIndexNode r = root_as;
        r.children.clear();
        for (int c : n.children) r.children.push_back(c + base);
        r.inert = r.inert || n.inert;
        r.propagated_copy = n.propagated_copy >= 0 ? n.propagated_copy + base : -1;
        r.implied_to = n.implied_to >= 0 ? n.implied_to + base : -1;
        n = r;
        n.parent = attach_parent;
      } else {
        n.parent += base;
        for (int& c : n.children) c += base;
        if (n.origin >= 0) n.origin += base;
        if (n.propagated_copy >= 0) n.propagated_copy += base;
        if (n.implied_to >= 0) n.implied_to += base;
        n.offset = root_as.offset.Compose(n.offset);
        // Depths count from the root of the index they now live in: an arc on the target prim
        // itself was introduced where this arc was.
        n.namespace_depth = std::max(1, root_as.namespace_depth - (src_depth - n.namespace_depth));
      }
      dst->nodes.push_back(std::move(n));
    }
    if (attach_parent >= 0) dst->nodes[static_cast<std::size_t>(attach_parent)].children.push_back(base);
    for (const auto& e : src.errors) dst->errors.push_back(e);
    // The target's own index was built without knowing where it is attached: an arc inside it
    // that comes back to a site on the chain above the attach point is a cycle here.
    if (attach_parent >= 0) {
      for (std::size_t i = static_cast<std::size_t>(base) + 1; i < dst->nodes.size(); ++i) {
        PrimIndexNode& n = dst->nodes[i];
        if (n.parent >= 0 && dst->nodes[static_cast<std::size_t>(n.parent)].culled) {
          n.inert = n.culled = true;
          continue;
        }
        if (n.arc == ArcType::Variant || n.arc == ArcType::Root) continue;
        if (OnChain(*dst, attach_parent, n.stack, StripVariants(n.path))) {
          n.inert = n.culled = true;
          dst->errors.push_back("cyclic " + std::string(ArcTypeName(n.arc)) + " to <" + n.path + ">");
        }
      }
      // A specialize copy stands for its placeholder: when that was cut off, so is the copy.
      for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t i = static_cast<std::size_t>(base); i < dst->nodes.size(); ++i) {
          PrimIndexNode& n = dst->nodes[i];
          if (n.culled) continue;
          const bool origin_culled = n.origin >= 0 && dst->nodes[static_cast<std::size_t>(n.origin)].culled;
          const bool parent_culled = n.parent >= 0 && dst->nodes[static_cast<std::size_t>(n.parent)].culled;
          if (origin_culled || parent_culled) {
            n.inert = n.culled = true;
            changed = true;
          }
        }
      }
    }
    return base;
  }

  // True when a node with site (st, path) already exists on the chain from \p n to the root.
  static bool OnChain(const PrimIndex& idx, int n, const LayerStack* st, const std::string& path) {
    for (int k = n; k >= 0; k = idx.nodes[static_cast<std::size_t>(k)].parent) {
      const auto& node = idx.nodes[static_cast<std::size_t>(k)];
      // Re-entering a site, or an ancestor or descendant of one, would make namespace infinite.
      if (node.stack == st && (HasPrefix(node.path, path) || HasPrefix(path, node.path))) return true;
    }
    return false;
  }

  void Compute(const LayerStack* st, const std::string& path, bool defer, PrimIndex* idx) {
    if (path == "/") {
      PrimIndexNode n;
      n.stack = st;
      n.path = "/";
      idx->nodes.push_back(n);
      idx->strength_order = {0};
      return;
    }
    const std::string parent_path = ParentPath(path);
    const std::string name = LastElement(path);
    const int depth = Depth(path);
    const bool variant_level = !name.empty() && name[0] == '{';
    if (variant_level) {
      // A variant site on its own (used when grafting arcs that target a variant path).
      PrimIndexNode n;
      n.stack = st;
      n.path = path;
      idx->nodes.push_back(n);
    } else {
      // Ancestors in the root layer stack follow the load rules; the ancestors of an arc's
      // target in another layer stack always have their payloads.
      const PrimIndex& parent = Get(st, parent_path, false, st == root_stack ? Loaded(parent_path) : true);
      for (std::size_t i = 0; i < parent.nodes.size(); ++i) {
        PrimIndexNode n = parent.nodes[i];
        n.path = ChildPath(n.path, name);
        n.ancestral = i != 0;
        idx->nodes.push_back(std::move(n));
      }
    }
    std::size_t evaluated = 0;
    // Relocations of copied sites.
    ApplyRelocates(idx, depth);
    for (int round = 0; round < 64; ++round) {
      // Arcs on every node not yet evaluated at this level.
      for (; evaluated < idx->nodes.size(); ++evaluated) EvaluateArcs(idx, static_cast<int>(evaluated), depth);
      const std::size_t before = idx->nodes.size();
      PropagateImplied(idx);
      for (; evaluated < idx->nodes.size(); ++evaluated) EvaluateArcs(idx, static_cast<int>(evaluated), depth);
      PropagateSpecializes(idx);
      if (!defer) Order(idx), Variants(idx, depth);
      if (idx->nodes.size() == before && evaluated == idx->nodes.size()) break;
    }
    Order(idx);
  }

  void ApplyRelocates(PrimIndex* idx, int depth) {
    const std::size_t count = idx->nodes.size();
    for (std::size_t i = 0; i < count; ++i) {
      PrimIndexNode& n = idx->nodes[i];
      if (n.inert) continue;
      // Opinions at a relocation source in the relocating stack are ignored.
      if (n.stack->relocates.count(n.path)) {
        n.inert = true;
        continue;
      }
      auto rt = n.stack->relocates_by_target.find(n.path);
      if (rt == n.stack->relocates_by_target.end()) continue;
      const std::string source = rt->second;
      // Drop ancestral (non-variant) contributions below this node: the relocation replaces them.
      std::function<void(int)> drop = [&](int k) {
        auto& kn = idx->nodes[static_cast<std::size_t>(k)];
        for (int c : kn.children) {
          auto& cn = idx->nodes[static_cast<std::size_t>(c)];
          if (cn.arc == ArcType::Variant || cn.arc == ArcType::Inherit) continue;
          cn.inert = true;
          drop(c);
        }
      };
      drop(static_cast<int>(i));
      const PrimIndex& src = Get(n.stack, source, true, idx->payloads_included);
      PrimIndexNode as;
      as.stack = n.stack;
      as.path = source;
      as.arc = ArcType::Relocate;
      // Paths outside the relocated subtree keep their names (same layer stack).
      as.map_to_parent = {{source, n.path}, {"/", "/"}};
      as.offset = n.offset;
      as.namespace_depth = depth;
      as.inert = true;  // the source site itself contributes nothing in this stack
      const_cast<PrimIndexNode&>(idx->nodes[i]);
      Graft(idx, src, static_cast<int>(i), as);
    }
  }

  void EvaluateArcs(PrimIndex* idx, int ni, int depth) {
    const PrimIndexNode node = idx->nodes[static_cast<std::size_t>(ni)];
    if (node.inert && node.arc != ArcType::Relocate) return;
    const LayerStack& st = *node.stack;
    if (node.path == "/" || !node.stack) return;
    // Inherits and specializes.
    for (int pass = 0; pass < 2; ++pass) {
      const ArcType arc = pass == 0 ? ArcType::Inherit : ArcType::Specialize;
      const auto targets = ComposeStrings(st, node.path, pass == 0 ? "inheritPaths" : "specializes");
      int order = 0;
      for (const auto& t : targets) {
        const std::string target = StripVariants(t.item);
        if (target.empty() || target == "/" || OnChain(*idx, ni, node.stack, target)) {
          ++order;
          continue;
        }
        if (HasPrefix(node.path, target) || HasPrefix(target, node.path)) {
          Error("<" + node.path + "> cannot " + (pass == 0 ? "inherit" : "specialize") + " its own ancestor or descendant <" + target + ">");
          ++order;
          continue;
        }
        if (HasChild(*idx, ni, node.stack, target, arc)) {
          ++order;
          continue;
        }
        if (!HasSpecs(st, target)) Error(std::string(pass == 0 ? "inherit" : "specialize") + " target <" + target + "> has no specs");
        AddArc(idx, ni, node.stack, target, arc, node.path, LayerOffset{}, depth, order++, false, true);
      }
    }
    // References and payloads.
    for (int pass = 0; pass < 2; ++pass) {
      const ArcType arc = pass == 0 ? ArcType::Reference : ArcType::Payload;
      const auto refs = ComposeRefs(st, node.path, pass == 0 ? "references" : "payload");
      if (pass == 1 && !refs.empty()) idx->has_payload = true;
      if (pass == 1 && !idx->payloads_included) break;
      int order = 0;
      for (const auto& tr : refs) {
        const Reference& r = tr.item;
        const auto& authoring = st.layers[static_cast<std::size_t>(tr.origin)];
        const LayerStack* target_stack = node.stack;
        std::string asset;
        if (!EvalString(r.asset_path, st, ArcTypeName(arc), &asset)) {
          ++order;
          continue;
        }
        bool internal = asset.empty();
        if (!internal) {
          std::string err;
          auto layer = cache->Open(asset, authoring.layer->Identifier(), &err);
          if (!layer) {
            Error(std::string(ArcTypeName(arc)) + " @" + r.asset_path + "@: " + err);
            ++order;
            continue;
          }
          target_stack = StackFor(layer, &st.expression_variables);
        }
        std::string target = r.prim_path;
        if (target.empty()) {
          const Value* dp = target_stack->layers.front().layer->FindField("/", "defaultPrim");
          if (!dp || dp->strings.empty() || dp->strings[0].empty()) {
            Error(std::string(ArcTypeName(arc)) + " to @" + r.asset_path + "@ has no prim path and no defaultPrim");
            ++order;
            continue;
          }
          target = dp->strings[0][0] == '/' ? dp->strings[0] : "/" + dp->strings[0];
        }
        target = StripVariants(target);
        if (internal && (HasPrefix(node.path, target) || HasPrefix(target, node.path))) {
          Error("<" + node.path + "> cannot reference its own ancestor or descendant <" + target + ">");
          ++order;
          continue;
        }
        if (OnChain(*idx, ni, target_stack, target)) {
          Error("cyclic " + std::string(ArcTypeName(arc)) + " to <" + target + ">");
          ++order;
          continue;
        }
        if (!HasSpecs(*target_stack, target) && !IndexHasSpecs(target_stack, target, idx->payloads_included)) {
          Error(std::string(ArcTypeName(arc)) + " target <" + target + "> in @" + target_stack->root_identifier + "@ has no specs");
          ++order;
          continue;
        }
        LayerOffset lo{r.layer_offset.offset, r.layer_offset.scale};
        if (lo.scale <= 0) lo = LayerOffset{};
        // Internal references stay in the same layer stack, whose layers already carry their
        // own offsets, so only the reference's own offset applies.
        const LayerOffset arc_offset = internal ? lo : authoring.offset.Compose(lo);
        AddArc(idx, ni, target_stack, target, arc, node.path, arc_offset, depth, order++, false, internal);
      }
    }
  }

  // A target below the root with no specs of its own can still get specs from arcs on its
  // ancestors (for example a payload on its parent): it counts when its composed index has any.
  bool IndexHasSpecs(const LayerStack* st, const std::string& target, bool payloads) {
    if (std::count(target.begin(), target.end(), '/') < 2) return false;
    const PrimIndex& src = Get(st, target, true, payloads);
    for (const auto& n : src.nodes) {
      if (n.stack && HasSpecs(*n.stack, n.path)) return true;
    }
    return false;
  }

  static bool HasChild(const PrimIndex& idx, int ni, const LayerStack* st, const std::string& path, ArcType arc) {
    for (int c : idx.nodes[static_cast<std::size_t>(ni)].children) {
      const auto& cn = idx.nodes[static_cast<std::size_t>(c)];
      if (cn.stack == st && cn.path == path && cn.arc == arc) return true;
    }
    return false;
  }

  int AddArc(PrimIndex* idx, int ni, const LayerStack* st, const std::string& target, ArcType arc,
             const std::string& site_path, const LayerOffset& arc_offset, int depth, int order, bool implied,
             bool identity) {
    const PrimIndex& src = Get(st, target, true, idx->payloads_included);
    if (src.has_payload) idx->has_payload = true;
    PrimIndexNode as;
    as.stack = st;
    as.path = target;
    as.arc = arc;
    as.map_to_parent = {{target, site_path}};
    if (identity) as.map_to_parent.push_back({"/", "/"});
    as.class_map_to_parent = {{target, site_path}, {"/", "/"}};
    as.offset = idx->nodes[static_cast<std::size_t>(ni)].offset.Compose(arc_offset);
    as.namespace_depth = depth;
    as.sibling_order = order;
    as.implied = implied;
    return Graft(idx, src, ni, as);
  }

  static void Cull(PrimIndex* idx, int k) {
    auto& n = idx->nodes[static_cast<std::size_t>(k)];
    n.inert = n.culled = true;
    for (int c : std::vector<int>(n.children)) Cull(idx, c);
  }

  // The implied node standing for class node \p a in a stronger layer stack, if any. A copy of a
  // propagated specialize stands where its origin stands.
  static int Counterpart(const PrimIndex& idx, int a) {
    const auto& n = idx.nodes[static_cast<std::size_t>(a)];
    if (n.implied_to >= 0) return n.implied_to;
    if (n.origin >= 0 && n.arc == ArcType::Specialize && !n.implied) return Counterpart(idx, n.origin);
    return -1;
  }

  // Inherit and specialize arcs found inside other layer stacks imply the same arc (mapped
  // into the introducing namespace) in the stronger layer stack. A class arc beneath a class
  // node that was itself implied is implied beneath that implied node, so whole class trees
  // carry over. The implied node is in turn implied further up in a later round.
  void PropagateImplied(PrimIndex* idx) {
    const std::size_t count = idx->nodes.size();
    for (std::size_t i = 0; i < count; ++i) {
      const PrimIndexNode x = idx->nodes[i];
      if ((x.arc != ArcType::Inherit && x.arc != ArcType::Specialize) || x.parent < 0 || x.culled ||
          x.implies_nothing || x.implied_to >= 0) {
        continue;
      }
      // A copy at the root implies from where its origin was authored.
      if (x.origin >= 0 && x.arc == ArcType::Specialize && !x.implied) continue;
      int a = x.parent;  // node where the class arc was authored
      if (idx->nodes[static_cast<std::size_t>(a)].origin >= 0 &&
          idx->nodes[static_cast<std::size_t>(a)].arc == ArcType::Specialize && !idx->nodes[static_cast<std::size_t>(a)].implied) {
        a = idx->nodes[static_cast<std::size_t>(a)].origin;
      }
      const int counterpart = Counterpart(*idx, x.parent);
      std::string cls = x.path;
      std::string site = idx->nodes[static_cast<std::size_t>(a)].path;
      for (int b = a; idx->nodes[static_cast<std::size_t>(b)].parent >= 0;) {
        const PrimIndexNode& bn = idx->nodes[static_cast<std::size_t>(b)];
        const int up = bn.parent;
        const std::string mapped_cls = MapThrough(bn.class_map_to_parent, cls);
        const std::string mapped_site = MapThrough(bn.map_to_parent, site);
        if (mapped_cls.empty() || mapped_site.empty()) break;
        cls = mapped_cls;
        site = mapped_site;
        const PrimIndexNode& un = idx->nodes[static_cast<std::size_t>(up)];
        if (un.stack != bn.stack) {
          // Crossing into another layer stack: imply the arc there, beneath the implied
          // counterpart of the class node it hangs from when there is one.
          int dest = counterpart >= 0 ? counterpart : up;
          if (counterpart < 0) {
            // The arc hangs below a class node that was itself implied (for example inside a
            // variant of a propagated specialize): imply it beneath the matching node under
            // that class node's counterpart, so it joins the class tree there.
            const int under = MatchUnderCounterpart(*idx, b, x.parent);
            if (under >= 0) dest = under;
          }
          const PrimIndexNode& dn = idx->nodes[static_cast<std::size_t>(dest)];
          if (OnChain(*idx, dest, dn.stack, cls)) {
            // The implied class is the prim itself or its ancestor or descendant there: that
            // implied arc is a cycle. The originating arc stays, but implies nothing more (also
            // for namespace descendants, which copy this node).
            idx->errors.push_back("cyclic implied " + std::string(ArcTypeName(x.arc)) + " to <" + cls + ">");
            idx->nodes[i].implies_nothing = true;
            break;
          }
          int made = FindChild(*idx, dest, dn.stack, cls, x.arc);
          if (made < 0) {
            made = AddArc(idx, dest, dn.stack, cls, x.arc, dn.path, LayerOffset{}, x.namespace_depth, x.sibling_order,
                          true, true);
            if (x.arc == ArcType::Specialize) idx->nodes[static_cast<std::size_t>(made)].origin = static_cast<int>(i);
          }
          idx->nodes[i].implied_to = made;
          break;
        }
        b = up;
      }
    }
  }

  // The node beneath Counterpart(\p top) that matches the chain of nodes from \p top down to
  // \p bottom (same arcs and paths), or -1.
  static int MatchUnderCounterpart(const PrimIndex& idx, int top, int bottom) {
    if (top == bottom) return -1;
    int d = Counterpart(idx, top);
    if (d < 0) return -1;
    // A counterpart that moved to the root left an inert placeholder: use the moved copy.
    while (idx.nodes[static_cast<std::size_t>(d)].propagated_copy >= 0) d = idx.nodes[static_cast<std::size_t>(d)].propagated_copy;
    std::vector<int> chain;
    for (int k = bottom; k != top; k = idx.nodes[static_cast<std::size_t>(k)].parent) {
      if (k < 0) return -1;
      chain.push_back(k);
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      const auto& kn = idx.nodes[static_cast<std::size_t>(*it)];
      int found = -1;
      for (int c : idx.nodes[static_cast<std::size_t>(d)].children) {
        const auto& cn = idx.nodes[static_cast<std::size_t>(c)];
        if (cn.arc == kn.arc && cn.path == kn.path && !cn.culled) {
          found = c;
          break;
        }
      }
      if (found < 0) return -1;
      d = found;
    }
    return d;
  }

  static int FindChild(const PrimIndex& idx, int ni, const LayerStack* st, const std::string& path, ArcType arc) {
    for (int c : idx.nodes[static_cast<std::size_t>(ni)].children) {
      const auto& cn = idx.nodes[static_cast<std::size_t>(c)];
      if (cn.stack == st && cn.path == path && cn.arc == arc) return c;
    }
    return -1;
  }

  // Specializes are weaker than every other arc wherever they are authored, so every
  // specialize node below the root moves to the root: a fresh one leaves an inert placeholder
  // behind and its subtree moves to a copy at the root; a copy grafted below the root (from
  // another prim's index) moves up itself.
  void PropagateSpecializes(PrimIndex* idx) {
    for (std::size_t i = 0; i < idx->nodes.size(); ++i) {
      const PrimIndexNode x = idx->nodes[i];
      if (x.arc != ArcType::Specialize || x.parent <= 0 || x.culled || x.propagated_copy >= 0) continue;
      if (x.inert && x.origin < 0) continue;
      // Map from this node's namespace to the root's.
      Pairs f = x.map_to_parent;
      Pairs fc = x.class_map_to_parent;
      for (int k = x.parent; k > 0; k = idx->nodes[static_cast<std::size_t>(k)].parent) {
        f = ComposeMaps(idx->nodes[static_cast<std::size_t>(k)].map_to_parent, f);
        fc = ComposeMaps(idx->nodes[static_cast<std::size_t>(k)].class_map_to_parent, fc);
      }
      auto& parent_children = idx->nodes[static_cast<std::size_t>(x.parent)].children;
      if (x.origin >= 0 && !x.implied) {
        // An existing copy: move it.
        parent_children.erase(std::remove(parent_children.begin(), parent_children.end(), static_cast<int>(i)),
                              parent_children.end());
        PrimIndexNode& n = idx->nodes[i];
        n.parent = 0;
        n.map_to_parent = f;
        n.class_map_to_parent = fc;
        idx->nodes[0].children.push_back(static_cast<int>(i));
        continue;
      }
      PrimIndexNode copy = x;
      copy.parent = 0;
      copy.map_to_parent = f;
      copy.class_map_to_parent = fc;
      copy.origin = static_cast<int>(i);
      copy.implied = false;
      copy.implied_to = -1;
      copy.propagated_copy = -1;
      const int ci = static_cast<int>(idx->nodes.size());
      for (int c : copy.children) idx->nodes[static_cast<std::size_t>(c)].parent = ci;
      idx->nodes.push_back(copy);
      idx->nodes[0].children.push_back(ci);
      PrimIndexNode& ph = idx->nodes[i];
      ph.children.clear();
      ph.inert = true;
      ph.propagated_copy = ci;
    }
  }

  void Variants(PrimIndex* idx, int depth) {
    for (std::size_t oi = 0; oi < idx->strength_order.size(); ++oi) {
      const int ni = idx->strength_order[oi];
      const PrimIndexNode node = idx->nodes[static_cast<std::size_t>(ni)];
      if (node.inert || node.path == "/") continue;
      const auto sets = ComposeStrings(*node.stack, node.path, "variantSetNames");
      int order = 0;
      for (const auto& set : sets) {
        bool exists = false;
        for (int c : idx->nodes[static_cast<std::size_t>(ni)].children) {
          const auto& cn = idx->nodes[static_cast<std::size_t>(c)];
          if (cn.arc == ArcType::Variant && cn.path.compare(0, node.path.size() + set.item.size() + 2, node.path + "{" + set.item + "=") == 0) exists = true;
        }
        if (exists) {
          ++order;
          continue;
        }
        std::string sel;
        if (!Selection(*idx, set.item, &sel)) {
          ++order;
          continue;
        }
        if (sel.empty()) {
          ++order;
          continue;
        }
        PrimIndexNode v;
        v.stack = node.stack;
        v.path = node.path + "{" + set.item + "=" + sel + "}";
        v.arc = ArcType::Variant;
        v.parent = ni;
        v.map_to_parent = {{"/", "/"}};
        v.class_map_to_parent = {{"/", "/"}};
        v.offset = node.offset;
        v.namespace_depth = depth;
        v.sibling_order = order++;
        idx->nodes.push_back(v);
        idx->nodes[static_cast<std::size_t>(ni)].children.push_back(static_cast<int>(idx->nodes.size() - 1));
      }
    }
  }

  // Strongest variantSelection opinion for \p set across the index, then fallbacks.
  bool Selection(const PrimIndex& idx, const std::string& set, std::string* out) const {
    for (int ni : idx.strength_order) {
      const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
      if (n.inert) continue;
      for (const auto& e : n.stack->layers) {
        const Value* v = e.layer->FindField(n.path, "variantSelection");
        if (!v) continue;
        for (std::size_t i = 0; i + 1 < v->strings.size(); i += 2) {
          if (v->strings[i] == set) {
            const std::string& sel = v->strings[i + 1];
            if (!IsVariableExpression(sel)) {
              *out = sel;
              return true;
            }
            const ExprResult r = EvaluateVariableExpression(sel, n.stack->expression_variables);
            if (r.errors.empty() && r.value.kind == ExprValue::Kind::String) {
              *out = r.value.s;
              return true;
            }
            if (r.errors.empty() && r.value.kind == ExprValue::Kind::None) {
              *out = std::string();
              return true;
            }
          }
        }
      }
    }
    auto fb = options.variant_fallbacks.find(set);
    if (fb != options.variant_fallbacks.end()) {
      for (const auto& candidate : fb->second) {
        // Use the first fallback that exists in some variant set spec.
        for (const auto& n : idx.nodes) {
          if (!n.stack) continue;
          for (const auto& e : n.stack->layers) {
            if (e.layer->FindSpec(n.path + "{" + set + "=" + candidate + "}")) {
              *out = candidate;
              return true;
            }
          }
        }
      }
    }
    return false;
  }

  // Sort children by strength and compute the strong-to-weak node order.
  void Order(PrimIndex* idx) {
    for (auto& n : idx->nodes) {
      std::stable_sort(n.children.begin(), n.children.end(), [&](int a, int b) {
        const auto& x = idx->nodes[static_cast<std::size_t>(a)];
        const auto& y = idx->nodes[static_cast<std::size_t>(b)];
        if (ArcRank(x.arc) != ArcRank(y.arc)) return ArcRank(x.arc) < ArcRank(y.arc);
        if (x.namespace_depth != y.namespace_depth) return x.namespace_depth > y.namespace_depth;
        if (x.implied != y.implied) return !x.implied;
        return x.sibling_order < y.sibling_order;
      });
    }
    idx->strength_order.clear();
    // Specializes come after everything else. A specialize at the root that stands for a node
    // elsewhere (a propagated copy, or an implied specialize) is placed right after the node it
    // stands for is reached; every deferred specialize is followed at once by what it defers.
    // An implied specialize stands for the arc it was implied from; follow those links to the
    // authored arc, counting how many layer stacks up the node is.
    auto source = [&](int k, int* hops) {
      *hops = 0;
      while (true) {
        const auto& kn = idx->nodes[static_cast<std::size_t>(k)];
        if (!(kn.implied && kn.arc == ArcType::Specialize && kn.origin >= 0)) return k;
        k = kn.origin;
        ++*hops;
      }
    };
    std::map<int, std::vector<std::pair<int, int>>> by_origin;  // source -> (hops, node)
    for (int c : idx->nodes.empty() ? std::vector<int>{} : idx->nodes[0].children) {
      const auto& cn = idx->nodes[static_cast<std::size_t>(c)];
      if (cn.arc != ArcType::Specialize || cn.origin < 0) continue;
      int hops = 0;
      const int src = source(cn.implied ? c : cn.origin, &hops);
      by_origin[src].push_back({hops, c});
    }
    std::map<int, std::vector<int>> placed;
    for (auto& [o, list] : by_origin) {
      // Stronger layer stacks (more implied hops) first, then the authored arc's copy.
      std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
      for (const auto& pr : list) placed[o].push_back(pr.second);
    }
    std::vector<char> seen(idx->nodes.size(), 0);
    std::function<std::vector<int>(int)> visit = [&](int k) {
      std::vector<int> deferred;
      if (seen[static_cast<std::size_t>(k)]) return deferred;
      seen[static_cast<std::size_t>(k)] = 1;
      idx->strength_order.push_back(k);
      for (int c : idx->nodes[static_cast<std::size_t>(k)].children) {
        const auto& cn = idx->nodes[static_cast<std::size_t>(c)];
        if (cn.arc == ArcType::Specialize) {
          if (k == 0 && cn.origin >= 0) continue;  // placed by its origin
          deferred.push_back(c);
          continue;
        }
        auto sub = visit(c);
        deferred.insert(deferred.end(), sub.begin(), sub.end());
      }
      auto it = placed.find(k);
      if (it != placed.end()) deferred.insert(deferred.begin(), it->second.begin(), it->second.end());
      return deferred;
    };
    std::function<void(const std::vector<int>&)> process = [&](const std::vector<int>& list) {
      for (int c : list) process(visit(c));
    };
    if (!idx->nodes.empty()) process(visit(0));
    // Anything not reached (e.g. a copy whose origin was culled) goes last.
    for (std::size_t k = 0; k < idx->nodes.size(); ++k) {
      if (!seen[k]) process(visit(static_cast<int>(k)));
    }
  }
};

// ---- stage --------------------------------------------------------------------------------------

namespace {

bool IsListOpType(ValueType t) {
  switch (t) {
    case ValueType::TokenListOp:
    case ValueType::StringListOp:
    case ValueType::PathListOp:
    case ValueType::IntListOp:
    case ValueType::Int64ListOp:
    case ValueType::UIntListOp:
    case ValueType::UInt64ListOp:
      return true;
    default:
      return false;
  }
}

// Reorder \p names by \p order. The named items present are emitted, in \p order's sequence,
// where the first of them stood; unnamed items keep their places. (OpenUSD behaves this way;
// the specification's pseudo code would move the named items to the front instead.)
std::vector<std::string> Reorder(const std::vector<std::string>& names, const std::vector<std::string>& order) {
  auto in = [](const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
  };
  std::vector<std::string> out;
  bool placed = false;
  for (const auto& n : names) {
    if (!in(order, n)) {
      out.push_back(n);
      continue;
    }
    if (placed) continue;
    placed = true;
    for (const auto& o : order) {
      if (in(names, o) && !in(out, o)) out.push_back(o);
    }
  }
  return out;
}

void Unique(std::vector<std::string>* v) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  for (auto& s : *v) {
    if (seen.insert(s).second) out.push_back(std::move(s));
  }
  *v = std::move(out);
}


}  // namespace

// Dictionary order: case-insensitive, digit runs compared by value, then case.
bool DictionaryLess(const std::string& a, const std::string& b) {
  std::size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(b[j]);
    if (std::isdigit(ca) && std::isdigit(cb)) {
      std::size_t ie = i, je = j;
      while (ie < a.size() && std::isdigit(static_cast<unsigned char>(a[ie]))) ++ie;
      while (je < b.size() && std::isdigit(static_cast<unsigned char>(b[je]))) ++je;
      std::string na = a.substr(i, ie - i), nb = b.substr(j, je - j);
      na.erase(0, std::min(na.find_first_not_of('0'), na.size()));
      nb.erase(0, std::min(nb.find_first_not_of('0'), nb.size()));
      if (na.size() != nb.size()) return na.size() < nb.size();
      if (na != nb) return na < nb;
      i = ie;
      j = je;
      continue;
    }
    const int la = std::tolower(ca), lb = std::tolower(cb);
    if (la != lb) return la < lb;
    ++i;
    ++j;
  }
  if (a.size() - i != b.size() - j) return a.size() - i < b.size() - j;
  return a < b;
}

std::unique_ptr<ComposedStage> ComposedStage::Open(const std::string& root_path, const StageOptions& options,
                                                   std::string* err, std::shared_ptr<LayerCache> cache) {
  std::unique_ptr<ComposedStage> stage(new ComposedStage());
  stage->cache_ = cache ? std::move(cache) : std::make_shared<LayerCache>();
  stage->options_ = options;
  stage->impl_ = std::make_shared<Impl>();
  Impl& im = *stage->impl_;
  im.stage = stage.get();
  im.cache = stage->cache_;
  im.options = options;
  im.errors = &stage->errors_;
  std::string open_err;
  auto root = stage->cache_->Open(root_path, std::string(), &open_err);
  if (!root) {
    if (err) *err = open_err;
    return nullptr;
  }
  stage->root_stack_ = im.StackFor(root);
  im.root_stack = stage->root_stack_;

  // Instances with the same composition arcs share one prototype.
  std::map<std::string, std::string> prototype_by_key;
  struct PendingPrototype { std::string proto, source; int outer_depth; };
  std::vector<PendingPrototype> pending_prototypes;

  // Populate depth first. \p source is the path whose prim index is used (differs from \p path
  // inside prototypes, which are composed from their source instance minus its local opinions).
  std::function<void(const std::string&, const std::string&, int, const std::string&, int)> populate =
      [&](const std::string& path, const std::string& source, int parent, const std::string& proto_source,
          int outer_depth) {
    ComposedPrim prim;
    prim.path = path;
    prim.name = path == "/" ? std::string() : LastElement(path);
    prim.parent = parent;
    prim.prototype_source = proto_source;
    prim.index = im.Get(stage->root_stack_, source, false, im.Loaded(source));
    // Inside a prototype, opinions at the instance's own namespace in the root layer stack
    // (the root node and its ancestral copies) do not count.
    // Only arcs introduced at the instance or below (OpenUSD's instanceable nodes) count: the
    // root node and arcs copied down from the instance's ancestors are skipped.
    if (!proto_source.empty()) {
      const int instance_depth = static_cast<int>(std::count(proto_source.begin(), proto_source.end(), '/'));
      // Arcs authored by the instance's local opinions on its descendants are ignored with
      // everything they bring in.
      auto& nodes = prim.index.nodes;
      std::function<bool(int)> local = [&](int i) -> bool {
        const auto& n = nodes[static_cast<std::size_t>(i)];
        if (n.parent < 0) return false;
        if (n.parent == 0) return !n.implied && n.origin < 0 && n.namespace_depth > outer_depth;
        return local(n.parent);
      };
      for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& n = nodes[i];
        if (i == 0 || n.namespace_depth < instance_depth || local(static_cast<int>(i))) n.inert = true;
      }
    }
    std::set<std::pair<const LayerStack*, std::string>> sites;
    for (int ni : prim.index.strength_order) {
      const auto& n = prim.index.nodes[static_cast<std::size_t>(ni)];
      if (n.inert) continue;
      // A site (layer stack and path) reached again through another node contributes once,
      // at its strongest position. A layer that appears twice in one stack counts twice.
      if (!sites.insert({n.stack, n.path}).second) continue;
      for (const auto& e : n.stack->layers) {
        if (e.layer->FindSpec(n.path)) prim.opinions.push_back({e.layer.get(), n.path, ni, n.offset.Compose(e.offset)});
      }
    }
    const std::size_t me = stage->prims_.size();
    stage->prim_index_[path] = me;
    stage->prims_.push_back(std::move(prim));
    ComposedPrim& p = stage->prims_[me];
    p.has_payload = p.index.has_payload;
    if (proto_source.empty() && path != "/") {
      const bool parent_loaded = parent < 0 || stage->prims_[static_cast<std::size_t>(parent)].loaded;
      p.loaded = parent_loaded && !(p.has_payload && !im.Loaded(source));
    }
    const bool prototype_root = !proto_source.empty() && path.rfind('/') == 0;
    if (path != "/" && !prototype_root) {
      Value active;
      if (stage->ResolveField(path, "active", &active) && !active.ints.empty() && active.ints[0] == 0) p.active = false;
    }
    // Children: merge primChildren weak to strong, reordering by primOrder after each merge.
    std::vector<std::string> names;
    for (auto it = p.opinions.rbegin(); it != p.opinions.rend(); ++it) {
      const Value* kids = it->layer->FindField(it->path, "primChildren");
      const Value* order = it->layer->FindField(it->path, "primOrder");
      if (kids) names.insert(names.end(), kids->strings.begin(), kids->strings.end());
      Unique(&names);
      if (order) {
        std::vector<std::string> o = order->strings;
        Unique(&o);
        names = Reorder(names, o);
      }
    }
    // Relocations in the root layer stack move children in and out of this prim.
    std::vector<std::string> moved_in;
    for (const auto& [from, to] : stage->root_stack_->relocates) {
      if (ParentPath(from) == source) names.erase(std::remove(names.begin(), names.end(), LastElement(from)), names.end());
      if (ParentPath(to) == source) moved_in.push_back(LastElement(to));
    }
    std::sort(moved_in.begin(), moved_in.end(), DictionaryLess);
    for (const auto& n : moved_in) {
      if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
    }
    // Properties: union of authored properties, dictionary-sorted, then the strongest propertyOrder.
    std::vector<std::string> props;
    const Value* prop_order = nullptr;
    for (const auto& op : p.opinions) {
      if (const Value* pr = op.layer->FindField(op.path, "properties")) props.insert(props.end(), pr->strings.begin(), pr->strings.end());
      if (!prop_order) prop_order = op.layer->FindField(op.path, "propertyOrder");
    }
    Unique(&props);
    std::sort(props.begin(), props.end(), DictionaryLess);
    if (prop_order) props = Reorder(props, prop_order->strings);
    p.properties = props;
    if (prototype_root) {
      // A prototype root carries only namespace: no properties or metadata of its own.
      p.properties.clear();
      p.opinions.clear();
    }
    p.children = p.active ? names : std::vector<std::string>();
    if (!p.active) return;
    if (path != "/" && !prototype_root) {
      Value inst;
      bool instanceable = stage->ResolveField(path, "instanceable", &inst) && !inst.ints.empty() && inst.ints[0] != 0;
      std::string key;
      bool direct = false;
      if (instanceable) {
        // The instancing key (as in OpenUSD): every arc introduced at this prim (not copied from
        // an ancestor) whose subtree brings in specs, with its target site and time offset.
        const auto& nodes = p.index.nodes;
        std::vector<char> has_specs(nodes.size(), 0);
        for (std::size_t i = nodes.size(); i-- > 0;) {
          const auto& n = nodes[i];
          if (n.culled) continue;
          bool s = false;
          for (const auto& e : n.stack->layers) s = s || e.layer->FindSpec(n.path) != nullptr;
          for (int c : n.children) s = s || has_specs[static_cast<std::size_t>(c)];
          has_specs[i] = s;
        }
        for (int ni : p.index.strength_order) {
          if (ni == 0) continue;
          const auto& n = nodes[static_cast<std::size_t>(ni)];
          if (n.culled || n.inert || n.ancestral || !has_specs[static_cast<std::size_t>(ni)]) continue;
          char buf[64];
          std::snprintf(buf, sizeof buf, "|%p|%d|%.17g|%.17g|", static_cast<const void*>(n.stack),
                        static_cast<int>(n.arc), n.offset.offset, n.offset.scale);
          key += buf + n.path + "\n";
          direct = true;
        }
        // Authored variant selections are part of the key, even for sets the prim lacks.
        if (direct) {
          std::map<std::string, std::string> sel;
          for (int ni : p.index.strength_order) {
            const auto& n = nodes[static_cast<std::size_t>(ni)];
            if (n.inert || n.culled) continue;
            for (const auto& e : n.stack->layers) {
              const Value* v = e.layer->FindField(n.path, "variantSelection");
              if (!v) continue;
              for (std::size_t i = 0; i + 1 < v->strings.size(); i += 2) sel.emplace(v->strings[i], v->strings[i + 1]);
            }
          }
          for (const auto& [k, v] : sel) key += "{" + k + "=" + v + "}";
        }
        if (!direct) key.clear();
      }
      if (!key.empty()) {
        auto it = prototype_by_key.find(key);
        if (it == prototype_by_key.end()) {
          const std::string proto = "/__Prototype_" + std::to_string(prototype_by_key.size() + 1);
          it = prototype_by_key.emplace(key, proto).first;
          const int depth_here = static_cast<int>(std::count(source.begin(), source.end(), '/'));
          pending_prototypes.push_back({proto, source, proto_source.empty() ? depth_here : outer_depth});
        }
        ComposedPrim& ip = stage->prims_[me];
        ip.instance = true;
        ip.prototype = it->second;
        ip.children.clear();
        return;
      }
    }
    const std::string child_source = source;
    const auto& mask = im.options.population_mask;
    std::vector<std::string> kept;
    for (const auto& n : names) {
      const std::string child = ChildPath(path, n);
      // The population mask keeps prims at, above or below its paths (prototypes are kept).
      if (!mask.empty() && proto_source.empty()) {
        bool in = false;
        for (const auto& m : mask) in = in || m == "/" || HasPrefix(child, m) || HasPrefix(m, child);
        if (!in) continue;
      }
      kept.push_back(n);
    }
    stage->prims_[me].children = kept;
    for (const auto& n : kept) {
      populate(ChildPath(path, n), ChildPath(child_source, n), static_cast<int>(me), proto_source, outer_depth);
    }
  };
  populate("/", "/", -1, std::string(), 0);
  // Prototypes (and prototypes they need for nested instances) after the stage namespace.
  for (std::size_t i = 0; i < pending_prototypes.size(); ++i) {
    const PendingPrototype pp = pending_prototypes[i];
    stage->prototypes_.push_back(pp.proto);
    populate(pp.proto, pp.source, -1, pp.source, pp.outer_depth);
  }
  return stage;
}

std::string ComposedStage::ProxyToPrototype(const std::string& path) const {
  // Find the nearest ancestor that is a populated instance.
  for (std::string p = path; p != "/" && !p.empty();) {
    const std::size_t slash = p.rfind('/');
    const std::string parent = slash == 0 ? "/" : p.substr(0, slash);
    if (parent == "/") break;
    auto it = prim_index_.find(parent);
    if (it != prim_index_.end() && prims_[it->second].instance) {
      const std::string rest = path.substr(parent.size());
      return ProxyToPrototype(prims_[it->second].prototype + rest);
    }
    p = parent;
  }
  return path;
}

const ComposedPrim* ComposedStage::GetPrim(const std::string& path) const noexcept {
  auto it = prim_index_.find(path);
  if (it != prim_index_.end()) return &prims_[it->second];
  if (prototypes_.empty()) return nullptr;
  it = prim_index_.find(ProxyToPrototype(path));
  return it == prim_index_.end() ? nullptr : &prims_[it->second];
}

const PrimIndex& ComposedStage::IndexFor(const std::string& prim_path) const {
  return impl_->Get(root_stack_, prim_path, false, impl_->Loaded(prim_path));
}

std::vector<Opinion> ComposedStage::OpinionsFor(const std::string& path) const {
  std::string prim_path = path;
  std::string prop;
  const std::size_t dot = path.find('.', path.rfind('/') == std::string::npos ? 0 : path.rfind('/'));
  if (dot != std::string::npos && path != "/") {
    prim_path = path.substr(0, dot);
    prop = path.substr(dot);
  }
  std::vector<Opinion> out;
  const ComposedPrim* prim = GetPrim(prim_path);
  std::vector<Opinion> prim_ops;
  if (prim) {
    prim_ops = prim->opinions;
  } else {
    const PrimIndex& idx = IndexFor(prim_path);
    for (int ni : idx.strength_order) {
      const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
      if (n.inert) continue;
      for (const auto& e : n.stack->layers) {
        if (e.layer->FindSpec(n.path)) prim_ops.push_back({e.layer.get(), n.path, ni, n.offset.Compose(e.offset)});
      }
    }
  }
  if (prop.empty()) return prim_ops;
  for (const auto& op : prim_ops) {
    const std::string pp = op.path + prop;
    if (op.layer->FindSpec(pp)) out.push_back({op.layer, pp, op.node, op.offset});
  }
  return out;
}

namespace {

void MergeDict(Dictionary* into, const Dictionary& weaker) {
  for (std::size_t i = 0; i < weaker.keys.size(); ++i) {
    auto it = std::find(into->keys.begin(), into->keys.end(), weaker.keys[i]);
    if (it == into->keys.end()) {
      into->keys.push_back(weaker.keys[i]);
      into->values.push_back(weaker.values[i]);
      continue;
    }
    Value& strong = into->values[static_cast<std::size_t>(it - into->keys.begin())];
    if (strong.type == ValueType::Dictionary && weaker.values[i].type == ValueType::Dictionary && strong.dictionary &&
        weaker.values[i].dictionary) {
      auto merged = std::make_shared<Dictionary>(*strong.dictionary);
      MergeDict(merged.get(), *weaker.values[i].dictionary);
      strong.dictionary = merged;
    }
  }
}

}  // namespace

bool ComposedStage::ResolveField(const std::string& path, const std::string& field, Value* out) const {
  if (path == "/") {
    const Value* v = root_stack_->layers.front().layer->FindField("/", field);
    if (!v) return false;
    *out = *v;
    return true;
  }
  const auto ops = OpinionsFor(path);
  if (field == "custom") {
    bool any = false, found = false;
    for (const auto& op : ops) {
      if (const Value* v = op.layer->FindField(op.path, field)) {
        found = true;
        any = any || (!v->ints.empty() && v->ints[0]);
      }
    }
    if (!found) return false;
    *out = Value{};
    out->type = ValueType::Bool;
    out->ints.push_back(any);
    return true;
  }
  bool found = false;
  for (const auto& op : ops) {
    const Value* v = op.layer->FindField(op.path, field);
    if (!v) continue;
    if (!found) {
      *out = *v;
      found = true;
      if (v->type == ValueType::Dictionary && v->dictionary) out->dictionary = std::make_shared<Dictionary>(*v->dictionary);
      if (v->type != ValueType::Dictionary && !(IsListOpType(v->type) && v->list_op)) return true;
      continue;
    }
    if (out->type == ValueType::Dictionary && v->type == ValueType::Dictionary && v->dictionary) MergeDict(out->dictionary.get(), *v->dictionary);
  }
  if (found && IsListOpType(out->type) && out->list_op) {
    // Compose all list-op opinions weak to strong into one explicit list.
    std::vector<Tagged<std::string>> cur;
    std::vector<std::int64_t> ints_unused;
    for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
      if (const Value* v = it->layer->FindField(it->path, field)) ApplyStringListOp(&cur, *v, 0);
    }
    ValueType elem = ValueType::Token;
    if (out->type == ValueType::StringListOp) elem = ValueType::String;
    if (out->type == ValueType::PathListOp) elem = ValueType::PathVector;
    Value items;
    items.type = elem;
    items.is_array = elem != ValueType::PathVector;
    for (auto& t : cur) items.strings.push_back(t.item);
    const ValueType op_type = out->type;
    *out = Value{};
    out->type = op_type;
    out->list_op = std::make_shared<ListOp>();
    out->list_op->header = ListOp::kMakeExplicit | ListOp::kHasExplicitItems;
    out->list_op->explicit_items = std::move(items);
  }
  return found;
}

int ComposedStage::ResolveSpecifier(const std::string& prim_path) const {
  const auto ops = OpinionsFor(prim_path);
  const ComposedPrim* prim = GetPrim(prim_path);
  if (prim && !prim->prototype_source.empty() && prim->path.find('/', 1) == std::string::npos) return 0;  // prototype root
  const PrimIndex& idx = prim ? prim->index : IndexFor(prim_path);
  // Spec 12.2.1 with the reading that matches observed behavior: a class opinion reached
  // through a direct inherit (an inherit arc authored on this prim itself, not one that comes
  // from an ancestor's arcs) does not decide the specifier; def opinions always count.
  // Inside a prototype, depths are those of the source instance's namespace.
  const int depth = prim && !prim->prototype_source.empty()
                        ? Depth(prim->prototype_source) + Depth(prim_path) - 1
                        : Depth(prim_path);
  auto under_direct_inherit = [&](int node) {
    for (int k = node; k >= 0; k = idx.nodes[static_cast<std::size_t>(k)].parent) {
      const auto& n = idx.nodes[static_cast<std::size_t>(k)];
      if (n.arc == ArcType::Inherit && n.namespace_depth == depth) return true;
    }
    return false;
  };
  bool any_class = false;
  for (const auto& op : ops) {
    const Value* v = op.layer->FindField(op.path, "specifier");
    if (!v || v->ints.empty() || v->ints[0] == 1) continue;
    const int s = static_cast<int>(v->ints[0]);
    if (s == 2) {
      any_class = true;
      if (under_direct_inherit(op.node)) continue;
    }
    return s;
  }
  return any_class ? 2 : 1;
}

bool ComposedStage::ResolveDefault(const std::string& attr_path, Value* out) const {
  for (const auto& op : OpinionsFor(attr_path)) {
    const Value* v = op.layer->FindField(op.path, "default");
    if (!v) continue;
    if (v->type == ValueType::ValueBlock) return false;
    *out = *v;
    return true;
  }
  return false;
}

void ComposedStage::EvaluateAssetPaths(const std::string& attr_path, Value* value) const {
  if (!value || value->type != ValueType::Asset) return;
  bool any = false;
  for (const auto& s : value->strings) any = any || IsVariableExpression(s);
  if (!any) return;
  const ExprVariables* vars = nullptr;
  const std::size_t dot = attr_path.find('.', attr_path.rfind('/') == std::string::npos ? 0 : attr_path.rfind('/'));
  const std::string prim_path = dot == std::string::npos ? attr_path : attr_path.substr(0, dot);
  const ComposedPrim* prim = GetPrim(prim_path);
  const PrimIndex& idx = prim ? prim->index : IndexFor(prim_path);
  for (const auto& op : OpinionsFor(attr_path)) {
    if (!op.layer->FindField(op.path, "default") && !op.layer->FindField(op.path, "timeSamples")) continue;
    if (op.node >= 0 && static_cast<std::size_t>(op.node) < idx.nodes.size() && idx.nodes[static_cast<std::size_t>(op.node)].stack) {
      vars = &idx.nodes[static_cast<std::size_t>(op.node)].stack->expression_variables;
    }
    break;
  }
  static const ExprVariables kNone;
  for (auto& s : value->strings) {
    if (!IsVariableExpression(s)) continue;
    const ExprResult r = EvaluateVariableExpression(s, vars ? *vars : kNone);
    s = r.errors.empty() && r.value.kind == ExprValue::Kind::String ? r.value.s : std::string();
  }
}

namespace {

bool Interpolatable(ValueType t) {
  switch (t) {
    case ValueType::Half:
    case ValueType::Float:
    case ValueType::Double:
    case ValueType::TimeCode:
    case ValueType::Matrix2d:
    case ValueType::Matrix3d:
    case ValueType::Matrix4d:
    case ValueType::Quatd:
    case ValueType::Quatf:
    case ValueType::Quath:
    case ValueType::Vec2d:
    case ValueType::Vec2f:
    case ValueType::Vec2h:
    case ValueType::Vec3d:
    case ValueType::Vec3f:
    case ValueType::Vec3h:
    case ValueType::Vec4d:
    case ValueType::Vec4f:
    case ValueType::Vec4h:
      return true;
    default:
      return false;
  }
}

Value Lerp(const Value& a, const Value& b, double u) {
  Value out = a;
  if (a.type != b.type || a.reals.size() != b.reals.size() || a.is_array != b.is_array) return a;
  const bool quat = a.type == ValueType::Quatd || a.type == ValueType::Quatf || a.type == ValueType::Quath;
  if (!quat) {
    for (std::size_t i = 0; i < a.reals.size(); ++i) out.reals[i] = a.reals[i] + (b.reals[i] - a.reals[i]) * u;
    if (a.type == ValueType::Float || a.type == ValueType::Vec2f || a.type == ValueType::Vec3f || a.type == ValueType::Vec4f) {
      for (double& d : out.reals) d = static_cast<double>(static_cast<float>(d));
    }
    if (a.type == ValueType::Half || a.type == ValueType::Vec2h || a.type == ValueType::Vec3h || a.type == ValueType::Vec4h) {
      for (double& d : out.reals) d = freeusd::usdc::RoundToHalf(d);
    }
    return out;
  }
  // Spherical interpolation per quaternion (storage: i, j, k, real). Like OpenUSD, every step
  // is computed in the quaternion's own precision (half, float or double) and the result is not
  // renormalized.
  auto rnd = [&](double d) {
    if (a.type == ValueType::Quath) return freeusd::usdc::RoundToHalf(d);
    if (a.type == ValueType::Quatf) return static_cast<double>(static_cast<float>(d));
    return d;
  };
  for (std::size_t q = 0; q + 3 < a.reals.size(); q += 4) {
    double x[4], y[4];
    for (int k = 0; k < 4; ++k) {
      x[k] = a.reals[q + static_cast<std::size_t>(k)];
      y[k] = b.reals[q + static_cast<std::size_t>(k)];
    }
    double cosv = x[0] * y[0] + x[1] * y[1] + x[2] * y[2] + x[3] * y[3];
    if (cosv < 0) {
      cosv = -cosv;
      for (double& c : y) c = -c;
    }
    double s0 = 1 - u, s1 = u;
    if (cosv < 0.9999) {
      const double ang = rnd(std::acos(std::min(1.0, cosv)));
      const double sn = rnd(std::sin(ang));
      s0 = rnd(rnd(std::sin((1 - u) * ang)) / sn);
      s1 = rnd(rnd(std::sin(u * ang)) / sn);
    }
    for (int k = 0; k < 4; ++k) out.reals[q + static_cast<std::size_t>(k)] = rnd(rnd(s0 * x[k]) + rnd(s1 * y[k]));
  }
  return out;
}

// Value of a time-sample map at a layer time; false when the result is blocked.
// Spline opinion at stage time \p time through layer offset \p off: true with a value,
// false where the spline has none (value blocks, empty splines).
bool SplineAt(const Value& sp, const LayerOffset& off, double time, Value* out) {
  freeusd::usdc::Spline s;
  if (!freeusd::usdc::DecodeSpline(sp, &s)) return false;
  double v = 0;
  if (!freeusd::usdc::EvaluateSpline(s, off.Invert(time), &v)) return false;
  Value r;
  if (s.time_valued) {
    r.type = ValueType::TimeCode;
    v = off.Apply(v);
  } else if (s.value_type == freeusd::usdc::SplineValueType::Float) {
    r.type = ValueType::Float;
    v = static_cast<float>(v);
  } else if (s.value_type == freeusd::usdc::SplineValueType::Half) {
    r.type = ValueType::Half;
    v = static_cast<double>(static_cast<float>(v));
    v = freeusd::usdc::RoundToHalf(v);
  } else {
    r.type = ValueType::Double;
  }
  r.reals = {v};
  *out = std::move(r);
  return true;
}

bool SampleAt(const freeusd::usdc::TimeSamples& ts, double t, Value* out) {
  const auto& times = ts.times;
  if (times.empty()) return false;
  if (t <= times.front()) {
    if (ts.values.front().type == ValueType::ValueBlock) return false;
    *out = ts.values.front();
    return true;
  }
  if (t >= times.back()) {
    if (ts.values.back().type == ValueType::ValueBlock) return false;
    *out = ts.values.back();
    return true;
  }
  const auto it = std::upper_bound(times.begin(), times.end(), t);
  const std::size_t hi = static_cast<std::size_t>(it - times.begin());
  const std::size_t lo = hi - 1;
  const Value& a = ts.values[lo];
  const Value& b = ts.values[hi];
  if (a.type == ValueType::ValueBlock) return false;
  if (times[lo] == t || b.type == ValueType::ValueBlock || !Interpolatable(a.type)) {
    *out = a;
    return true;
  }
  const double u = (t - times[lo]) / (times[hi] - times[lo]);
  *out = Lerp(a, b, u);
  return true;
}

}  // namespace

// ---- value clips ----

namespace clipdetail {

struct ClipSet {
  std::string name;
  std::vector<std::shared_ptr<const Layer>> clips;  // null when a clip could not be opened
  std::string prim_path;                             // prim in the clip layers for this attribute's prim
  std::vector<std::pair<double, double>> active;     // (layer time, clip index)
  std::vector<std::pair<double, double>> times;      // (layer time, clip time)
  int node = 0;
  std::size_t layer_index = 0;  // anchoring layer within the node's layer stack
  LayerOffset offset;           // anchoring layer time to stage time
};

}  // namespace clipdetail

namespace {

using clipdetail::ClipSet;

// Left side of a jump in a clip times mapping, as OpenUSD reports it.
constexpr double kClipJumpEpsilon = 20e6 * 2.220446049250313e-16;

const Value* DictGet(const Dictionary& d, const std::string& key) {
  for (std::size_t i = 0; i < d.keys.size(); ++i) {
    if (d.keys[i] == key) return &d.values[i];
  }
  return nullptr;
}

std::vector<std::pair<double, double>> Pairs2(const Value* v) {
  std::vector<std::pair<double, double>> out;
  if (!v) return out;
  for (std::size_t i = 0; i + 1 < v->reals.size(); i += 2) out.push_back({v->reals[i], v->reals[i + 1]});
  return out;
}

double ScalarReal(const Value* v, double fallback) {
  if (!v) return fallback;
  if (!v->reals.empty()) return v->reals[0];
  if (!v->ints.empty()) return static_cast<double>(v->ints[0]);
  return fallback;
}

// Clip time for a layer time.
double MapClipTime(const ClipSet& c, double t) {
  const auto& m = c.times;
  if (m.empty()) return t;
  std::size_t i = 0;
  if (t < m.front().first) {
    // Held at the first time; at a jump there, its right side.
    while (i + 1 < m.size() && m[i + 1].first == m.front().first) ++i;
    return m[i].second;
  }
  for (std::size_t k = 0; k < m.size(); ++k) {
    if (m[k].first <= t) i = k;  // at a jump, the right side
  }
  if (i + 1 >= m.size()) return m.back().second;
  const auto& a = m[i];
  const auto& b = m[i + 1];
  if (b.first == a.first) return a.second;
  return a.second + (t - a.first) * (b.second - a.second) / (b.first - a.first);
}

int ActiveClip(const ClipSet& c, double t) {
  if (c.active.empty()) return -1;
  int idx = static_cast<int>(c.active.front().second);
  for (const auto& [s, i] : c.active) {
    if (s <= t) idx = static_cast<int>(i);
  }
  return idx;
}

const freeusd::usdc::TimeSamples* ClipSamples(const Layer& layer, const std::string& attr) {
  const Value* ts = layer.FindField(attr, "timeSamples");
  return ts && ts->time_samples && !ts->time_samples->times.empty() ? ts->time_samples.get() : nullptr;
}

// Expand template clip metadata into asset paths, active and times.
void ExpandTemplate(const Dictionary& d, std::vector<std::string>* assets, ClipSet* c) {
  const Value* tpl = DictGet(d, "templateAssetPath");
  // OpenUSD only accepts a string here (an asset-valued templateAssetPath voids the clip set).
  if (!tpl || tpl->strings.empty() || tpl->type != ValueType::String) return;
  const std::string pattern = tpl->strings[0];
  const double start = ScalarReal(DictGet(d, "templateStartTime"), 0);
  const double end = ScalarReal(DictGet(d, "templateEndTime"), 0);
  const double stride = ScalarReal(DictGet(d, "templateStride"), 0);
  const Value* offv = DictGet(d, "templateActiveOffset");
  const bool has_off = offv && (!offv->reals.empty() || !offv->ints.empty());
  const double active_offset = ScalarReal(offv, 0);
  if (stride <= 0 || end < start) return;
  const std::size_t h0 = pattern.find('#');
  if (h0 == std::string::npos) return;
  std::size_t h1 = h0;
  while (h1 < pattern.size() && (pattern[h1] == '#' || pattern[h1] == '.')) ++h1;
  while (h1 > h0 && pattern[h1 - 1] == '.') --h1;
  const std::string hashes = pattern.substr(h0, h1 - h0);
  const std::size_t dot = hashes.find('.');
  const int int_digits = static_cast<int>(dot == std::string::npos ? hashes.size() : dot);
  const int frac_digits = dot == std::string::npos ? 0 : static_cast<int>(hashes.size() - dot - 1);
  int index = 0;
  for (double t = start; t <= end + 1e-9; t += stride, ++index) {
    char buf[64];
    if (frac_digits > 0) std::snprintf(buf, sizeof buf, "%0*.*f", int_digits + frac_digits + 1, frac_digits, t);
    else std::snprintf(buf, sizeof buf, "%0*d", int_digits, static_cast<int>(std::lround(t)));
    assets->push_back(pattern.substr(0, h0) + buf + pattern.substr(h1));
    c->active.push_back({has_off ? t + active_offset : t, static_cast<double>(index)});
    c->times.push_back({t, t});
    if (has_off) c->times.back().first = t + active_offset;
  }
}

}  // namespace

// Clip sets that apply to \p attr_path, ordered by strength.
std::vector<ClipSet> ComposedStage::Impl::ClipSetsFor(const PrimIndex& idx) {
  Impl& impl = *this;
  std::vector<ClipSet> out;
  for (int ni : idx.strength_order) {
    const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
    if (n.inert || n.path.empty()) continue;
    std::set<std::string> seen;
    for (std::string q = n.path; !q.empty() && q != "/"; q = ParentPath(q)) {
      if (q.back() == '}') continue;
      // Compose the clips dictionary at q across the stack, strongest first.
      std::vector<std::string> names;
      std::map<std::string, Dictionary> sets;
      std::map<std::string, std::size_t> anchor;
      std::map<std::string, std::string> asset_layer;
      for (std::size_t li = 0; li < n.stack->layers.size(); ++li) {
        const auto& e = n.stack->layers[li];
        const Value* clips = e.layer->FindField(q, "clips");
        if (!clips || !clips->dictionary) continue;
        const Dictionary& d = *clips->dictionary;
        for (std::size_t k = 0; k < d.keys.size(); ++k) {
          const std::string& name = d.keys[k];
          if (seen.count(name) || !d.values[k].dictionary) continue;
          auto it = sets.find(name);
          if (it == sets.end()) {
            names.push_back(name);
            sets[name] = *d.values[k].dictionary;
            anchor[name] = li;
            asset_layer[name] = e.layer->Identifier();
          } else {
            Dictionary& into = it->second;
            const Dictionary& weak = *d.values[k].dictionary;
            for (std::size_t j = 0; j < weak.keys.size(); ++j) {
              if (!DictGet(into, weak.keys[j])) {
                into.keys.push_back(weak.keys[j]);
                into.values.push_back(weak.values[j]);
                if (weak.keys[j] == "assetPaths" || weak.keys[j] == "templateAssetPath")
                  asset_layer[name] = e.layer->Identifier();
              }
            }
          }
        }
      }
      if (names.empty()) continue;
      // Order: clipSets first, then the rest by name.
      std::vector<std::string> order;
      for (const auto& s : impl.ComposeStrings(*n.stack, q, "clipSets")) {
        if (sets.count(s.item) && std::find(order.begin(), order.end(), s.item) == order.end()) order.push_back(s.item);
      }
      const bool listed = !order.empty();
      std::sort(names.begin(), names.end());
      for (const auto& s : names) {
        if (!listed && std::find(order.begin(), order.end(), s) == order.end()) order.push_back(s);
      }
      for (const auto& name : order) {
        seen.insert(name);
        const Dictionary& d = sets[name];
        ClipSet c;
        c.name = name;
        c.node = ni;
        c.layer_index = anchor[name];
        c.offset = n.offset.Compose(n.stack->layers[c.layer_index].offset);
        const Value* pp = DictGet(d, "primPath");
        if (!pp || pp->strings.empty()) continue;
        c.prim_path = pp->strings[0] + n.path.substr(q.size());
        std::vector<std::string> assets;
        if (const Value* ap = DictGet(d, "assetPaths")) {
          assets = ap->strings;
          c.active = Pairs2(DictGet(d, "active"));
          c.times = Pairs2(DictGet(d, "times"));
        } else {
          ExpandTemplate(d, &assets, &c);
        }
        if (assets.empty() || c.active.empty()) continue;
        for (const auto& a : assets) c.clips.push_back(impl.cache->Open(a, asset_layer[name], nullptr));
        out.push_back(std::move(c));
      }
    }
  }
  return out;
}

namespace {

// One source of attribute values in strength order: a layer opinion or a clip set.
struct ValueSource {
  const Layer* layer = nullptr;  // layer opinion
  std::string path;
  LayerOffset offset;
  const ClipSet* clips = nullptr;  // or a clip set
};

}  // namespace

// Sources for an attribute when clips may apply; empty \p sets means no clips.
static std::vector<ValueSource> ClipAwareSources(const PrimIndex& idx, const std::string& prop,
                                                 const std::vector<ClipSet>& sets) {
  std::vector<ValueSource> out;
  std::set<std::pair<const LayerStack*, std::string>> sites;
  for (int ni : idx.strength_order) {
    const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
    if (n.inert) continue;
    const bool first = sites.insert({n.stack, n.path}).second;
    for (std::size_t li = 0; li < n.stack->layers.size(); ++li) {
      const auto& e = n.stack->layers[li];
      if (first && e.layer->FindSpec(n.path + prop))
        out.push_back({e.layer.get(), n.path + prop, n.offset.Compose(e.offset), nullptr});
      for (const auto& c : sets) {
        if (c.node == ni && c.layer_index == li) out.push_back({nullptr, std::string(), c.offset, &c});
      }
    }
  }
  return out;
}

static bool ClipHasAttr(const ClipSet& c, const std::string& attr) {
  for (const auto& l : c.clips) {
    if (l && ClipSamples(*l, attr)) return true;
  }
  return false;
}

static std::vector<double> ClipTimeSamples(const ClipSet& c, const std::string& attr) {
  std::vector<double> out;
  const auto& m = c.times;
  for (std::size_t j = 0; j < m.size(); ++j) {
    out.push_back(c.offset.Apply(m[j].first));
    if (j > 0 && j + 1 < m.size() && m[j + 1].first == m[j].first && m[j - 1].first < m[j].first)
      out.push_back(c.offset.Apply(m[j].first) - kClipJumpEpsilon);
  }
  for (const auto& a : c.active) out.push_back(c.offset.Apply(a.first));
  for (std::size_t a = 0; a < c.active.size(); ++a) {
    const double lo = a == 0 ? -1e300 : c.active[a].first;
    const double hi = a + 1 < c.active.size() ? c.active[a + 1].first : 1e300;
    const std::size_t ci = static_cast<std::size_t>(c.active[a].second);
    if (ci >= c.clips.size() || !c.clips[ci]) continue;
    const auto* ts = ClipSamples(*c.clips[ci], attr);
    if (!ts) continue;
    for (double x : ts->times) {
      if (m.empty()) {
        if (x >= lo && x < hi) out.push_back(c.offset.Apply(x));
        continue;
      }
      for (std::size_t j = 0; j + 1 < m.size(); ++j) {
        const auto& p = m[j];
        const auto& q = m[j + 1];
        if (q.first == p.first) continue;
        const double cmin = std::min(p.second, q.second), cmax = std::max(p.second, q.second);
        if (x < cmin || x > cmax) continue;
        const double t = p.second == q.second ? p.first : p.first + (x - p.second) * (q.first - p.first) / (q.second - p.second);
        if (t >= lo && t < hi) out.push_back(c.offset.Apply(t));
      }
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}
// Clip value at an exact stage time: active clip, time mapping, the clip's own samples.
static bool ClipValueDirect(const ClipSet& c, const std::string& attr, double stage_time, Value* out) {
  const double t = c.offset.Invert(stage_time);
  const int i = ActiveClip(c, t);
  if (i < 0 || static_cast<std::size_t>(i) >= c.clips.size() || !c.clips[static_cast<std::size_t>(i)]) return false;
  const auto* ts = ClipSamples(*c.clips[static_cast<std::size_t>(i)], attr);
  if (!ts) return false;
  return SampleAt(*ts, MapClipTime(c, t), out);
}

// 1: value found, 0: blocked (stop), -1: set does not apply. Between the clip set's time
// samples (in stage time) values are interpolated from the values at those samples, the way
// OpenUSD does.
static int ClipValue(const ClipSet& c, const std::string& attr, double stage_time, Value* out) {
  if (!ClipHasAttr(c, attr)) return -1;
  const std::vector<double> samples = ClipTimeSamples(c, attr);
  if (samples.empty()) return ClipValueDirect(c, attr, stage_time, out) ? 1 : 0;
  if (stage_time <= samples.front()) return ClipValueDirect(c, attr, samples.front(), out) ? 1 : 0;
  if (stage_time >= samples.back()) return ClipValueDirect(c, attr, samples.back(), out) ? 1 : 0;
  const auto it = std::upper_bound(samples.begin(), samples.end(), stage_time);
  const double hi = *it, lo = *(it - 1);
  Value a, b;
  if (!ClipValueDirect(c, attr, lo, &a)) return 0;
  if (lo == stage_time || !Interpolatable(a.type) || !ClipValueDirect(c, attr, hi, &b) || b.type != a.type) {
    *out = a;
    return 1;
  }
  *out = Lerp(a, b, (stage_time - lo) / (hi - lo));
  return 1;
}


// Clip sets for an attribute path; false when none apply.
bool ComposedStage::Impl::ClipsFor(const ComposedStage& stage, const std::string& attr_path,
                                   std::vector<ClipSet>* sets, const PrimIndex** idx, std::string* prop) {
  Impl& impl = *this;
  const std::size_t slash = attr_path.rfind('/');
  const std::size_t dot = attr_path.find('.', slash == std::string::npos ? 0 : slash);
  if (dot == std::string::npos) return false;
  const std::string prim_path = attr_path.substr(0, dot);
  *prop = attr_path.substr(dot);
  const ComposedPrim* prim = stage.GetPrim(prim_path);
  *idx = prim ? &prim->index : &stage.IndexFor(prim_path);
  *sets = impl.ClipSetsFor(**idx);
  return !sets->empty();
}

bool ComposedStage::ResolveAtTime(const std::string& attr_path, double time, Value* out) const {
  std::vector<ClipSet> sets;
  const PrimIndex* idx = nullptr;
  std::string prop;
  if (impl_->ClipsFor(*this, attr_path, &sets, &idx, &prop)) {
    const std::string& suffix = prop;
    for (const auto& src : ClipAwareSources(*idx, prop, sets)) {
      if (src.clips) {
        const int r = ClipValue(*src.clips, src.clips->prim_path + suffix, time, out);
        if (r >= 0) return r == 1;
        continue;
      }
      const Value* ts = src.layer->FindField(src.path, "timeSamples");
      if (ts && ts->time_samples && !ts->time_samples->times.empty())
        return SampleAt(*ts->time_samples, src.offset.Invert(time), out);
      if (const Value* sp = src.layer->FindField(src.path, "spline")) return SplineAt(*sp, src.offset, time, out);
      const Value* v = src.layer->FindField(src.path, "default");
      if (v) {
        if (v->type == ValueType::ValueBlock) return false;
        *out = *v;
        return true;
      }
    }
    return false;
  }
  for (const auto& op : OpinionsFor(attr_path)) {
    const Value* ts = op.layer->FindField(op.path, "timeSamples");
    if (ts && ts->time_samples && !ts->time_samples->times.empty()) {
      return SampleAt(*ts->time_samples, op.offset.Invert(time), out);
    }
    if (const Value* sp = op.layer->FindField(op.path, "spline")) return SplineAt(*sp, op.offset, time, out);
    const Value* v = op.layer->FindField(op.path, "default");
    if (v) {
      if (v->type == ValueType::ValueBlock) return false;
      *out = *v;
      return true;
    }
  }
  return false;
}

std::vector<double> ComposedStage::ResolveTimeSamples(const std::string& attr_path) const {
  std::vector<ClipSet> sets;
  const PrimIndex* idx = nullptr;
  std::string prop;
  if (impl_->ClipsFor(*this, attr_path, &sets, &idx, &prop)) {
    const std::string& suffix = prop;
    for (const auto& src : ClipAwareSources(*idx, prop, sets)) {
      if (src.clips) {
        const std::string attr = src.clips->prim_path + suffix;
        if (ClipHasAttr(*src.clips, attr)) return ClipTimeSamples(*src.clips, attr);
        continue;
      }
      const Value* ts = src.layer->FindField(src.path, "timeSamples");
      if (ts && ts->time_samples && !ts->time_samples->times.empty()) {
        std::vector<double> out;
        for (double t : ts->time_samples->times) out.push_back(src.offset.Apply(t));
        return out;
      }
      if (src.layer->FindField(src.path, "spline") || src.layer->FindField(src.path, "default")) return {};
    }
    return {};
  }
  for (const auto& op : OpinionsFor(attr_path)) {
    const Value* ts = op.layer->FindField(op.path, "timeSamples");
    if (ts && ts->time_samples && !ts->time_samples->times.empty()) {
      std::vector<double> out;
      for (double t : ts->time_samples->times) out.push_back(op.offset.Apply(t));
      return out;
    }
    if (op.layer->FindField(op.path, "spline") || op.layer->FindField(op.path, "default")) return {};
  }
  return {};
}

namespace {

// outer after inner, as one set of pairs.
Pairs ComposeMaps(const Pairs& outer, const Pairs& inner) {
  Pairs out;
  auto has_source = [&](const std::string& s) {
    return std::any_of(out.begin(), out.end(), [&](const auto& pr) { return pr.first == s; });
  };
  for (const auto& [s, t] : inner) {
    const std::string t2 = MapThrough(outer, t);
    if (!t2.empty() && !has_source(s)) out.push_back({s, t2});
  }
  for (const auto& [s2, t2] : outer) {
    // Bring the outer pair's source back into the inner namespace.
    const std::pair<std::string, std::string>* best = nullptr;
    for (const auto& pr : inner) {
      if (HasPrefix(s2, pr.second) && (!best || pr.second.size() > best->second.size())) best = &pr;
    }
    if (!best) continue;
    const std::string s = ReplacePrefix(s2, best->second, best->first);
    if (MapThrough(inner, s) != s2 || has_source(s)) continue;
    out.push_back({s, t2});
  }
  return out;
}

Pairs RelocationMap(const LayerStack& st) {
  Pairs out(st.relocates.begin(), st.relocates.end());
  out.push_back({"/", "/"});
  return out;
}

}  // namespace

std::string ComposedStage::MapToStage(const ComposedPrim& prim, int node, const std::string& path) const {
  const auto& nodes = prim.index.nodes;
  Pairs f = {{"/", "/"}};
  for (int k = node; k >= 0; k = nodes[static_cast<std::size_t>(k)].parent) {
    const auto& n = nodes[static_cast<std::size_t>(k)];
    if (!n.stack->relocates.empty()) f = ComposeMaps(RelocationMap(*n.stack), f);
    if (n.parent < 0) break;
    f = ComposeMaps(n.map_to_parent, f);
  }
  std::string p = MapThrough(f, path);
  if (p.empty()) return p;
  p = StripVariants(p);
  if (!prim.prototype_source.empty() && HasPrefix(p, prim.prototype_source)) {
    // Inside a prototype, the source instance's namespace is the prototype's.
    const std::size_t second = prim.path.find('/', 1);
    const std::string proto_root = second == std::string::npos ? prim.path : prim.path.substr(0, second);
    p = ReplacePrefix(p, prim.prototype_source, proto_root);
  }
  return p;
}

std::vector<std::string> ComposedStage::ResolveTargets(const std::string& prop_path, const std::string& field) const {
  const std::size_t dot = prop_path.find('.', prop_path.rfind('/'));
  const ComposedPrim* prim = GetPrim(prop_path.substr(0, dot));
  if (!prim) return {};
  std::vector<Tagged<std::string>> cur;
  const auto ops = OpinionsFor(prop_path);
  for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
    const Value* v = it->layer->FindField(it->path, field);
    if (!v) continue;
    // Map each list's paths into stage namespace first.
    Value mapped = *v;
    if (v->list_op) {
      auto lo = std::make_shared<ListOp>(*v->list_op);
      for (Value* items : {&lo->explicit_items, &lo->added_items, &lo->prepended_items, &lo->appended_items,
                           &lo->deleted_items, &lo->ordered_items}) {
        std::vector<std::string> keep;
        for (const auto& s : items->strings) {
          const std::string m = MapToStage(*prim, it->node, s);
          if (!m.empty()) keep.push_back(m);
        }
        items->strings = std::move(keep);
      }
      mapped.list_op = lo;
    }
    ApplyStringListOp(&cur, mapped, 0);
  }
  std::vector<std::string> out;
  for (auto& t : cur) out.push_back(t.item);
  return out;
}

std::map<std::string, std::string> ComposedStage::ResolveVariantSelections(const std::string& prim_path) const {
  std::map<std::string, std::string> out;
  const ComposedPrim* prim = GetPrim(prim_path);
  if (!prim) return out;
  if (!prim->prototype_source.empty() && prim->path.find('/', 1) == std::string::npos) return out;  // prototype root
  // Variant sets the prim has: composed variantSetNames over every non-ancestral site.
  std::set<std::string> sets;
  for (int ni : prim->index.strength_order) {
    const auto& n = prim->index.nodes[static_cast<std::size_t>(ni)];
    if (n.inert || n.path.back() == '}') continue;
    for (const auto& s : impl_->ComposeStrings(*n.stack, n.path, "variantSetNames")) sets.insert(s.item);
  }
  for (const auto& set : sets) {
    std::string sel;
    if (impl_->Selection(prim->index, set, &sel) && !sel.empty()) out[set] = sel;
  }
  return out;
}

std::string ComposedStage::PropertyKind(const std::string& prop_path) const {
  for (const auto& op : OpinionsFor(prop_path)) {
    const Spec* s = op.layer->FindSpec(op.path);
    if (!s) continue;
    if (s->form == SpecForm::Attribute) return "attribute";
    if (s->form == SpecForm::Relationship) return "relationship";
  }
  return std::string();
}

std::vector<std::string> ComposedStage::AppliedApiSchemas(const std::string& prim_path) const {
  Value v;
  if (!ResolveField(prim_path, "apiSchemas", &v)) return {};
  if (v.list_op) return v.list_op->explicit_items.strings;
  return v.strings;
}

namespace {

std::string PrimTypeName(const ComposedStage& s, const std::string& prim_path) {
  Value v;
  return s.ResolveField(prim_path, "typeName", &v) && !v.strings.empty() ? v.strings[0] : std::string();
}

}  // namespace

bool ComposedStage::IsA(const std::string& prim_path, const std::string& schema) const {
  const std::string t = PrimTypeName(*this, prim_path);
  return !t.empty() && SchemaRegistry::Get().IsA(t, schema);
}

bool ComposedStage::HasAPI(const std::string& prim_path, const std::string& api) const {
  const auto& reg = SchemaRegistry::Get();
  std::vector<std::string> todo = AppliedApiSchemas(prim_path);
  if (const SchemaInfo* t = reg.Find(PrimTypeName(*this, prim_path))) {
    todo.insert(todo.end(), t->builtin_api_schemas.begin(), t->builtin_api_schemas.end());
  }
  std::set<std::string> seen;
  while (!todo.empty()) {
    const std::string e = todo.back();
    todo.pop_back();
    if (!seen.insert(e).second) continue;
    const std::string name = e.substr(0, e.find(':'));
    if (e == api || (api.find(':') == std::string::npos && name == api)) return true;
    if (const SchemaInfo* s = reg.Find(name)) todo.insert(todo.end(), s->builtin_api_schemas.begin(), s->builtin_api_schemas.end());
  }
  return false;
}

std::vector<std::string> ComposedStage::PropertyNames(const std::string& prim_path) const {
  std::vector<std::string> out;
  if (const ComposedPrim* p = GetPrim(prim_path)) out = p->properties;
  for (const auto& d : SchemaRegistry::Get().PrimDefinition(PrimTypeName(*this, prim_path), AppliedApiSchemas(prim_path))) {
    out.push_back(d.name);
  }
  std::sort(out.begin(), out.end(), DictionaryLess);
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

bool ComposedStage::ResolveAtTimeOrFallback(const std::string& attr_path, double time, Value* out) const {
  // An authored value or block decides; only when no opinion has a value does the fallback apply.
  for (const auto& op : OpinionsFor(attr_path)) {
    if (op.layer->FindField(op.path, "timeSamples") || op.layer->FindField(op.path, "spline") ||
        op.layer->FindField(op.path, "default")) {
      return ResolveAtTime(attr_path, time, out);
    }
  }
  const std::size_t dot = attr_path.find('.', attr_path.rfind('/'));
  if (dot == std::string::npos) return false;
  const std::string prim = attr_path.substr(0, dot);
  const std::string name = attr_path.substr(dot + 1);
  for (const auto& d : SchemaRegistry::Get().PrimDefinition(PrimTypeName(*this, prim), AppliedApiSchemas(prim))) {
    if (d.name == name && d.fallback) {
      *out = *d.fallback;
      return true;
    }
  }
  return false;
}

}  // namespace freeusd::compose

namespace freeusd::compose {

LoadRule EffectiveLoadRule(const StageOptions& options, const std::string& path) {
  if (options.load_rules.empty()) return options.load_payloads ? LoadRule::All : LoadRule::None;
  // A later rule at a path replaces an earlier one.
  for (std::size_t i = 0; i < options.load_rules.size(); ++i) {
    for (std::size_t j = i + 1; j < options.load_rules.size(); ++j) {
      if (options.load_rules[j].first == options.load_rules[i].first) {
        StageOptions o = options;
        o.load_rules.erase(o.load_rules.begin() + static_cast<long>(i));
        return EffectiveLoadRule(o, path);
      }
    }
  }
  auto at_or_above = [](const std::string& rule_path, const std::string& p) {
    return rule_path == "/" || p == rule_path || (p.size() > rule_path.size() && p.compare(0, rule_path.size(), rule_path) == 0 &&
                                                   p[rule_path.size()] == '/');
  };
  // The rule at the nearest path at or above \p path (the last one given wins at a path).
  const std::pair<std::string, LoadRule>* nearest = nullptr;
  for (const auto& r : options.load_rules) {
    if (at_or_above(r.first, path) && (!nearest || r.first.size() >= nearest->first.size())) nearest = &r;
  }
  LoadRule rule = LoadRule::All;
  if (nearest) {
    rule = nearest->second;
    if (rule == LoadRule::Only && nearest->first != path) rule = LoadRule::None;
  }
  if (rule != LoadRule::None) return rule;
  // A rule below this prim that loads something makes the prim loaded as well. Only the
  // top-most rules below the prim count: a rule under another rule below the prim is governed
  // by that rule.
  for (const auto& r : options.load_rules) {
    if (r.second == LoadRule::None || r.first == path || !at_or_above(path, r.first)) continue;
    bool covered = false;
    for (const auto& q : options.load_rules) {
      if (q.first != path && q.first != r.first && at_or_above(path, q.first) && at_or_above(q.first, r.first)) covered = true;
    }
    if (!covered) return LoadRule::Only;
  }
  return LoadRule::None;
}

bool ParseLoadRulesAndMask(const std::string& load_rules, const std::string& mask, StageOptions* options,
                           std::string* err) {
  auto split = [](const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : text + ",") {
      if (c == ',' || c == '\n') {
        std::size_t b = cur.find_first_not_of(" \t\r"), e = cur.find_last_not_of(" \t\r");
        if (b != std::string::npos) out.push_back(cur.substr(b, e - b + 1));
        cur.clear();
      } else {
        cur += c;
      }
    }
    return out;
  };
  auto fail = [&](const std::string& m) {
    if (err) *err = m;
    return false;
  };
  for (const auto& item : split(load_rules)) {
    const std::size_t colon = item.rfind(':');
    if (colon == std::string::npos || item.empty() || item[0] != '/') return fail("bad load rule: " + item);
    std::string path = item.substr(0, colon), name = item.substr(colon + 1);
    while (path.size() > 1 && path.back() == ' ') path.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(0, 1);
    LoadRule r;
    if (name == "all") r = LoadRule::All;
    else if (name == "only") r = LoadRule::Only;
    else if (name == "none") r = LoadRule::None;
    else return fail("bad load rule: " + item);
    options->load_rules.emplace_back(path, r);
  }
  for (const auto& item : split(mask)) {
    if (item[0] != '/') return fail("bad mask path: " + item);
    options->population_mask.push_back(item);
  }
  return true;
}

}  // namespace freeusd::compose

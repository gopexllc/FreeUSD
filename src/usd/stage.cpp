#include "freeusd/usd/stage.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "freeusd/ar/defaultResolver.hpp"
#include "freeusd/compose/stage.hpp"
#include "freeusd/ar/pathSecurity.hpp"
#include "freeusd/io/usda.hpp"
#include "freeusd/pcp/compose.hpp"
#include "freeusd/pcp/resolve.hpp"
#include "freeusd/sdf/layer.hpp"
#include "freeusd/sdf/path.hpp"
#include "freeusd/tf/token.hpp"
#include "freeusd/usd/crateFile.hpp"
#include "freeusd/vt/value.hpp"

namespace freeusd::usd {

namespace {

/// Engine value as the legacy vt::Value form (the shapes io::usda produces for the same USDA
/// type). Returns false for types the legacy value bag cannot hold; callers then fall back to
/// the legacy resolution.
bool EngineValueToVt(const freeusd::usdc::Value& v, freeusd::vt::Value* out) {
  using freeusd::usdc::ValueType;
  const auto& r = v.reals;
  const auto& n = v.ints;
  auto vec3f = [&](std::size_t i) {
    freeusd::gf::Vec3f x{};
    x.data[0] = static_cast<float>(r[i]);
    x.data[1] = static_cast<float>(r[i + 1]);
    x.data[2] = static_cast<float>(r[i + 2]);
    return x;
  };
  auto quatf = [&](std::size_t i) {
    freeusd::gf::Quatf q;
    q.i = static_cast<float>(r[i]);
    q.j = static_cast<float>(r[i + 1]);
    q.k = static_cast<float>(r[i + 2]);
    q.real = static_cast<float>(r[i + 3]);
    return q;
  };
  auto mat = [&](std::size_t i) {
    freeusd::gf::Matrix4d m;
    for (std::size_t k = 0; k < 16; ++k) m.m[k] = r[i + k];
    return m;
  };
  if (!v.is_array) {
    switch (v.type) {
      case ValueType::Bool:
        if (n.size() != 1) return false;
        *out = freeusd::vt::Value::MakeBool(n[0] != 0);
        return true;
      case ValueType::Int:
        if (n.size() != 1) return false;
        *out = freeusd::vt::Value::MakeInt32(static_cast<std::int32_t>(n[0]));
        return true;
      case ValueType::Int64:
        if (n.size() != 1) return false;
        *out = freeusd::vt::Value::MakeInt64(n[0]);
        return true;
      case ValueType::Float:
      case ValueType::Half:
        if (r.size() != 1) return false;
        *out = freeusd::vt::Value::MakeFloat(static_cast<float>(r[0]));
        return true;
      case ValueType::Double:
      case ValueType::TimeCode:
        if (r.size() != 1) return false;
        *out = freeusd::vt::Value::MakeDouble(r[0]);
        return true;
      case ValueType::String:
      case ValueType::Asset:
      case ValueType::Token:
        // io::usda keeps quoted literals (every valid token value) as strings.
        if (v.strings.size() != 1) return false;
        *out = freeusd::vt::Value::MakeString(v.strings[0]);
        return true;
      case ValueType::Vec3f:
      case ValueType::Vec3h:
        if (r.size() != 3) return false;
        *out = freeusd::vt::Value::MakeVec3f(vec3f(0));
        return true;
      case ValueType::Vec3d: {
        if (r.size() != 3) return false;
        freeusd::gf::Vec3d d;
        d.set(r[0], r[1], r[2]);
        *out = freeusd::vt::Value::MakeVec3d(d);
        return true;
      }
      case ValueType::Quatf:
      case ValueType::Quath:
        if (r.size() != 4) return false;
        *out = freeusd::vt::Value::MakeQuatf(quatf(0));
        return true;
      case ValueType::Quatd: {
        if (r.size() != 4) return false;
        freeusd::gf::Quatd q;
        q.i = r[0];
        q.j = r[1];
        q.k = r[2];
        q.real = r[3];
        *out = freeusd::vt::Value::MakeQuatd(q);
        return true;
      }
      case ValueType::Matrix4d:
        if (r.size() != 16) return false;
        *out = freeusd::vt::Value::MakeMatrix4d(mat(0));
        return true;
      default:
        return false;
    }
  }
  switch (v.type) {
    case ValueType::Token: {
      std::vector<freeusd::tf::Token> toks;
      for (const auto& s : v.strings) toks.emplace_back(s);
      *out = freeusd::vt::Value::MakeTokenArray(std::move(toks));
      return true;
    }
    case ValueType::Int:
    case ValueType::Int64: {
      std::vector<std::int32_t> xs;
      for (auto x : n) xs.push_back(static_cast<std::int32_t>(x));
      *out = freeusd::vt::Value::MakeInt32Array(std::move(xs));
      return true;
    }
    case ValueType::Float:
    case ValueType::Half:
    case ValueType::Double:
    case ValueType::Vec2f:
    case ValueType::Vec2h:
    case ValueType::Vec2d: {
      std::vector<float> xs;
      for (double x : r) xs.push_back(static_cast<float>(x));
      *out = freeusd::vt::Value::MakeFloatArray(std::move(xs));
      return true;
    }
    case ValueType::Vec3f:
    case ValueType::Vec3h:
    case ValueType::Vec3d: {
      if (r.size() % 3) return false;
      std::vector<freeusd::gf::Vec3f> xs;
      for (std::size_t i = 0; i < r.size(); i += 3) xs.push_back(vec3f(i));
      *out = freeusd::vt::Value::MakeVec3fArray(std::move(xs));
      return true;
    }
    case ValueType::Quatf:
    case ValueType::Quath: {
      if (r.size() % 4) return false;
      std::vector<freeusd::gf::Quatf> xs;
      for (std::size_t i = 0; i < r.size(); i += 4) xs.push_back(quatf(i));
      *out = freeusd::vt::Value::MakeQuatfArray(std::move(xs));
      return true;
    }
    case ValueType::Matrix4d: {
      if (r.size() % 16) return false;
      std::vector<freeusd::gf::Matrix4d> xs;
      for (std::size_t i = 0; i < r.size(); i += 16) xs.push_back(mat(i));
      *out = freeusd::vt::Value::MakeMatrix4dArray(std::move(xs));
      return true;
    }
    default:
      return false;
  }
}


constexpr int kAttrConnectionHopLimit = 64;

bool map_composed_time_to_layer_time(const freeusd::sdf::LayerOffset& offset, double composed_time, double* out_layer_time) {
  if (!out_layer_time) {
    return false;
  }
  if (offset.scale == 0.0) {
    return false;
  }
  *out_layer_time = (composed_time - offset.offset) / offset.scale;
  return true;
}

double map_layer_time_to_composed_time(const freeusd::sdf::LayerOffset& offset, double layer_time) {
  return layer_time * offset.scale + offset.offset;
}

const freeusd::sdf::LayerOffset& layer_offset_for_index(const std::vector<freeusd::sdf::LayerOffset>& offsets, std::size_t index) {
  static const freeusd::sdf::LayerOffset kIdentity{};
  if (index >= offsets.size()) {
    return kIdentity;
  }
  return offsets[index];
}

std::vector<std::pair<freeusd::sdf::Path, freeusd::sdf::Path>> list_composed_relocates(
    const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose) {
  std::unordered_set<std::string> seen_from;
  std::vector<std::pair<freeusd::sdf::Path, freeusd::sdf::Path>> acc;
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose) {
    if (!L) {
      continue;
    }
    for (const auto& pr : L->ListRelocates()) {
      const std::string& fs = pr.first.GetString();
      if (seen_from.insert(fs).second) {
        acc.emplace_back(pr.first, pr.second);
      }
    }
  }
  std::sort(acc.begin(), acc.end(), [](const std::pair<freeusd::sdf::Path, freeusd::sdf::Path>& a,
                                       const std::pair<freeusd::sdf::Path, freeusd::sdf::Path>& b) {
    return a.first.GetString() < b.first.GetString();
  });
  return acc;
}

std::vector<std::pair<std::string, std::string>> list_composed_prefix_substitutions(
    const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose) {
  std::unordered_set<std::string> seen_from;
  std::vector<std::pair<std::string, std::string>> acc;
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose) {
    if (!L) {
      continue;
    }
    for (const auto& pr : L->ListPrefixSubstitutions()) {
      if (seen_from.insert(pr.first).second) {
        acc.emplace_back(pr.first, pr.second);
      }
    }
  }
  std::sort(acc.begin(), acc.end(), [](const std::pair<std::string, std::string>& a,
                                       const std::pair<std::string, std::string>& b) { return a.first < b.first; });
  return acc;
}

bool replace_path_prefix(const freeusd::sdf::Path& input, const freeusd::sdf::Path& from, const freeusd::sdf::Path& to,
                         freeusd::sdf::Path* out) {
  if (!out || !from.IsPrimPath() || !to.IsPrimPath()) {
    return false;
  }
  const freeusd::sdf::Path prim_path = input.IsPropertyPath() ? input.GetPrimPath() : input;
  if (!prim_path.IsPrimPath() || !prim_path.HasPrefix(from)) {
    return false;
  }
  const std::string suffix = prim_path.GetString().substr(from.GetString().size());
  const freeusd::sdf::Path mapped_prim = freeusd::sdf::Path::FromString(to.GetString() + suffix);
  if (!mapped_prim.IsPrimPath()) {
    return false;
  }
  if (input.IsPropertyPath()) {
    *out = freeusd::sdf::Path::FromString(mapped_prim.GetString() + "." + input.GetName());
    return out->IsPropertyPath();
  }
  *out = mapped_prim;
  return true;
}

freeusd::sdf::Path relocate_path_best_match(const std::vector<std::pair<freeusd::sdf::Path, freeusd::sdf::Path>>& pairs,
                                            const freeusd::sdf::Path& input, bool reverse) {
  freeusd::sdf::Path best = input;
  std::size_t best_len = 0;
  for (const auto& pr : pairs) {
    const freeusd::sdf::Path& from = reverse ? pr.second : pr.first;
    const freeusd::sdf::Path& to = reverse ? pr.first : pr.second;
    freeusd::sdf::Path candidate;
    if (!replace_path_prefix(input, from, to, &candidate)) {
      continue;
    }
    const std::size_t cur_len = from.GetString().size();
    if (cur_len >= best_len) {
      best = candidate;
      best_len = cur_len;
    }
  }
  return best;
}

freeusd::sdf::Path map_authored_to_composed_path(const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose,
                                                 const freeusd::sdf::Path& authored) {
  return relocate_path_best_match(list_composed_relocates(compose), authored, false);
}

freeusd::sdf::Path map_composed_to_authored_path(const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose,
                                                 const freeusd::sdf::Path& composed) {
  return relocate_path_best_match(list_composed_relocates(compose), composed, true);
}

std::string apply_composed_prefix_substitutions(const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose,
                                                std::string asset_path) {
  std::size_t best_len = 0;
  std::string best_to;
  for (const auto& pr : list_composed_prefix_substitutions(compose)) {
    if (pr.first.empty() || asset_path.rfind(pr.first, 0) != 0) {
      continue;
    }
    if (pr.first.size() >= best_len) {
      best_len = pr.first.size();
      best_to = pr.second;
    }
  }
  if (best_len == 0) {
    return asset_path;
  }
  return best_to + asset_path.substr(best_len);
}

std::vector<freeusd::sdf::Path> map_authored_targets_to_composed(
    const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose, std::vector<freeusd::sdf::Path> paths) {
  for (auto& p : paths) {
    p = map_authored_to_composed_path(compose, p);
  }
  return paths;
}

std::vector<freeusd::sdf::PrimReference> apply_composed_prefix_substitutions_to_refs(
    const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose, std::vector<freeusd::sdf::PrimReference> refs) {
  for (auto& ref : refs) {
    if (!ref.asset_path.empty()) {
      ref.asset_path = apply_composed_prefix_substitutions(compose, std::move(ref.asset_path));
    }
  }
  return refs;
}

bool ResolveAttributeConnectionStrongestFirst(const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& strongest_first,
                                              const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name,
                                              freeusd::sdf::Path* target_prop_path) {
  if (!target_prop_path || name.IsEmpty()) {
    return false;
  }
  const freeusd::sdf::Path relocated =
      map_composed_to_authored_path(strongest_first, prim_path);
  for (const freeusd::sdf::Path& candidate : {prim_path, relocated}) {
    for (const std::shared_ptr<freeusd::sdf::Layer>& L : strongest_first) {
      if (!L) {
        continue;
      }
      if (L->HasAttributeConnection(candidate, name)) {
        return L->GetAttributeConnectionTarget(candidate, name, target_prop_path);
      }
    }
    if (candidate == relocated) {
      break;
    }
  }
  return false;
}

std::vector<freeusd::sdf::Path> prim_ancestors_deepest_first(const freeusd::sdf::Path& prim_path) {
  std::vector<freeusd::sdf::Path> out;
  if (!prim_path.IsPrimPath()) {
    return out;
  }
  for (freeusd::sdf::Path cur = prim_path; cur.IsPrimPath(); cur = cur.GetParentPath()) {
    out.push_back(cur);
    if (cur.GetParentPath().IsAbsoluteRootPath()) {
      break;
    }
  }
  return out;
}

bool map_subtree_query_path(const freeusd::sdf::Path& query_path, const freeusd::sdf::Path& source_root,
                            const freeusd::sdf::Path& target_root, freeusd::sdf::Path* out) {
  if (!out || !query_path.IsPrimPath() || !source_root.IsPrimPath()) {
    return false;
  }
  if (query_path != source_root && !query_path.HasPrefix(source_root)) {
    return false;
  }
  const std::string suffix = query_path.GetString().substr(source_root.GetString().size());
  if (target_root.IsAbsoluteRootPath()) {
    *out = suffix.empty() ? target_root : freeusd::sdf::Path::FromString(suffix);
    return out->IsAbsoluteRootPath() || out->IsPrimPath();
  }
  if (!target_root.IsPrimPath()) {
    return false;
  }
  *out = freeusd::sdf::Path::FromString(target_root.GetString() + suffix);
  return out->IsPrimPath();
}

std::string resolve_asset_relative_to_layer_identifier(const std::string& layer_identifier, const std::string& asset_path) {
  if (asset_path.empty()) {
    return {};
  }
  namespace fs = std::filesystem;
  std::string anchor;
  if (!layer_identifier.empty()) {
    const fs::path base(layer_identifier);
    if (base.has_parent_path()) {
      anchor = base.parent_path().string();
    }
  }
  if (anchor.empty()) {
    anchor = fs::current_path().string();
  }
  return freeusd::ar::ResolvePathUnderAnchor(anchor, asset_path);
}

std::shared_ptr<freeusd::usd::Stage> open_asset_stage_from_reference(
    const freeusd::sdf::Layer& source_layer, const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose,
    const freeusd::sdf::PrimReference& ref) {
  if (ref.asset_path.empty()) {
    return {};
  }
  const std::string resolved_asset =
      resolve_asset_relative_to_layer_identifier(source_layer.GetIdentifier(),
                                                apply_composed_prefix_substitutions(compose, ref.asset_path));
  if (resolved_asset.empty()) {
    return {};
  }
  return freeusd::usd::Stage::OpenFromRootFile(resolved_asset, freeusd::usd::RootLayerSublayersPolicy::DepthFirst, nullptr);
}

freeusd::sdf::Path reference_target_root(const freeusd::usd::Stage& target_stage, const freeusd::sdf::PrimReference& ref) {
  if (ref.prim_path.has_value() && ref.prim_path->IsPrimPath()) {
    return *ref.prim_path;
  }
  if (target_stage.HasDefaultPrim()) {
    return freeusd::sdf::Path::AbsoluteRootPath().AppendChild(freeusd::tf::Token(target_stage.GetDefaultPrimName()));
  }
  const std::vector<freeusd::usd::Prim> roots = target_stage.GetChildren(freeusd::sdf::Path::AbsoluteRootPath());
  if (!roots.empty()) {
    return roots.front().GetPath();
  }
  return freeusd::sdf::Path::AbsoluteRootPath();
}

/// Variant payloads are embedded inside a synthetic Scope; reject ``}`` that would close it early (USDA injection).
bool variant_payload_stays_within_wrapper(std::string_view body) {
  int depth = 1;
  bool in_double = false;
  bool in_single = false;
  for (std::size_t i = 0; i < body.size(); ++i) {
    const char c = body[i];
    if (!in_single && c == '"' && (i == 0 || body[i - 1] != '\\')) {
      in_double = !in_double;
      continue;
    }
    if (!in_double && c == '\'' && (i == 0 || body[i - 1] != '\\')) {
      in_single = !in_single;
      continue;
    }
    if (in_double || in_single) {
      continue;
    }
    if (c == '{') {
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth < 1) {
        return false;
      }
    }
  }
  return depth == 1;
}

/// Splits a payload into its leading `(...)` variant metadata (may be empty) and its body.
std::pair<std::string_view, std::string_view> split_variant_payload(std::string_view payload) {
  if (payload.empty() || payload.front() != '(') {
    return {std::string_view{}, payload};
  }
  int depth = 0;
  char quote = 0;
  for (std::size_t i = 0; i < payload.size(); ++i) {
    const char c = payload[i];
    if (quote) {
      if (c == quote && payload[i - 1] != '\\') {
        quote = 0;
      }
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == '(') {
      ++depth;
    } else if (c == ')' && --depth == 0) {
      return {payload.substr(0, i + 1), payload.substr(i + 1)};
    }
  }
  return {std::string_view{}, payload};
}

/// \p source_layer owns the variant; asset paths inside the payload resolve relative to it.
std::shared_ptr<freeusd::usd::Stage> build_variant_stage_from_payload(const freeusd::sdf::Layer& source_layer,
                                                                      const std::string& payload) {
  const auto [metadata, body] = split_variant_payload(payload);
  if (!variant_payload_stays_within_wrapper(body)) {
    return {};
  }
  auto layer = freeusd::sdf::Layer::NewAnonymous(source_layer.GetIdentifier());
  std::string wrapped = "#usda 1.0\n(\n)\ndef Scope \"__VariantRoot\"\n";
  wrapped.append(metadata).append("\n{\n").append(body).append("\n}\n");
  const auto parsed = freeusd::io::usda::LoadFromString(wrapped, layer);
  if (!parsed.ok) {
    return {};
  }
  return freeusd::usd::Stage::AttachRootLayer(std::move(layer));
}

struct ActiveQueryGuard {
  std::unordered_set<std::string>* set = nullptr;
  std::string key;
  ~ActiveQueryGuard() {
    if (set) {
      set->erase(key);
    }
  }
};

/// Arcs being followed by the composed queries running on this thread, outermost first.
///
/// Composed queries recurse along arcs: a query for `site + suffix` continues at `target + suffix`, possibly on another
/// stage. When a prim's arcs lead back to the prim itself, to one of its descendants or to one of its ancestors, that
/// recursion never ends: the path grows on every round, or every round opens the referenced file as a new stage, so a
/// set of active paths alone cannot detect it. Such an arc is a composition cycle and is ignored, as in OpenUSD.
struct ArcFrame {
  const char* query = nullptr;  ///< Which query follows the arc; different queries do not see each other's frames.
  const freeusd::usd::Stage* stage = nullptr;
  std::string site;    ///< Prim that authors the arc.
  std::string suffix;  ///< Rest of the queried path below `site`, empty or starting with '/'.
  bool connection = false;
};

std::vector<ArcFrame>& arc_frames() {
  static thread_local std::vector<ArcFrame> frames;
  return frames;
}

std::string root_layer_identifier(const freeusd::usd::Stage& stage) {
  const std::shared_ptr<freeusd::sdf::Layer> root = stage.GetRootLayerPtr();
  return root ? root->GetIdentifier() : std::string{};
}

/// Pushes a frame while alive. Tests false, and pushes nothing, when following the arc would close a cycle.
class ArcScope {
 public:
  /// The arc authored on \p site, an ancestor of or the same as the queried prim \p path, to \p target.
  ArcScope(const char* query, const freeusd::usd::Stage& stage, const freeusd::sdf::Path& site,
           const freeusd::sdf::Path& path, const freeusd::usd::Stage& target_stage, const freeusd::sdf::Path& target) {
    std::string suffix = path.GetString().substr(site.GetString().size());
    ArcFrame frame{query, &stage, site.GetString(), std::move(suffix)};
    const std::string reached = (target.IsAbsoluteRootPath() ? std::string{} : target.GetString()) + frame.suffix;
    if (!closes_cycle(frame, target_stage, reached)) {
      push(std::move(frame));
    }
  }

  /// A query that moves on to the connected attribute \p property. The path below the arcs followed so far no longer
  /// applies from here on, so only the connection itself is checked.
  ArcScope(const char* query, const freeusd::usd::Stage& stage, const std::string& property) {
    ArcFrame frame{query, &stage, property, {}, true};
    const std::vector<ArcFrame>& frames = arc_frames();
    const freeusd::usd::Stage* outermost = outermost_stage(query, stage);
    for (const ArcFrame& f : frames) {
      if (std::strcmp(f.query, query) == 0 && f.connection && f.site == property && same_stack(f, stage, outermost)) {
        return;
      }
    }
    push(std::move(frame));
  }

  ~ArcScope() {
    if (pushed_) {
      arc_frames().pop_back();
    }
  }
  ArcScope(const ArcScope&) = delete;
  ArcScope& operator=(const ArcScope&) = delete;

  explicit operator bool() const { return pushed_; }

 private:
  void push(ArcFrame frame) {
    arc_frames().push_back(std::move(frame));
    pushed_ = true;
  }

  static const freeusd::usd::Stage* outermost_stage(const char* query, const freeusd::usd::Stage& fallback) {
    for (const ArcFrame& f : arc_frames()) {
      if (std::strcmp(f.query, query) == 0) {
        return f.stage;
      }
    }
    return &fallback;
  }

  /// Referenced files are opened as a new stage each time, so they compare by file. The stage the query started on is
  /// not the same layer stack as a reference to its own root file, which OpenUSD also lets compose once.
  static bool same_stack(const ArcFrame& f, const freeusd::usd::Stage& stage, const freeusd::usd::Stage* outermost) {
    if (f.stage == &stage) {
      return true;
    }
    if (f.stage == outermost || &stage == outermost) {
      return false;
    }
    const std::string id = root_layer_identifier(stage);
    return !id.empty() && root_layer_identifier(*f.stage) == id;
  }

  static bool same_or_nested(const std::string& a, const std::string& b) {
    const std::string& outer = a.size() <= b.size() ? a : b;
    const std::string& inner = a.size() <= b.size() ? b : a;
    return inner.compare(0, outer.size(), outer) == 0 && (inner.size() == outer.size() || inner[outer.size()] == '/');
  }

  /// Walks back over the arcs followed so far. While the end of the queried path that an earlier frame started with is
  /// still untouched, that frame's site now composes from `reached` without that end; if that is the site itself, a
  /// descendant or an ancestor of it, the arc closes a cycle.
  static bool closes_cycle(const ArcFrame& arc, const freeusd::usd::Stage& target_stage, const std::string& reached) {
    const std::vector<ArcFrame>& frames = arc_frames();
    const freeusd::usd::Stage* outermost = outermost_stage(arc.query, *arc.stage);
    std::size_t untouched = arc.suffix.size();
    const auto check = [&](const ArcFrame& f) {
      if (f.suffix.size() > untouched) {
        return false;  // an arc below this site was followed since; a shorter path composes here
      }
      untouched = f.suffix.size();
      if (reached.size() < untouched || reached.compare(reached.size() - untouched, untouched, f.suffix) != 0) {
        return false;
      }
      return f.site.rfind("/__VariantRoot", 0) != 0 && same_stack(f, target_stage, outermost) &&
             same_or_nested(reached.substr(0, reached.size() - untouched), f.site);
    };
    if (check(arc)) {
      return true;
    }
    for (auto f = frames.rbegin(); f != frames.rend(); ++f) {
      if (std::strcmp(f->query, arc.query) != 0) {
        continue;
      }
      if (f->connection) {
        break;
      }
      if (check(*f)) {
        return true;
      }
    }
    return false;
  }

  bool pushed_ = false;
};

bool visit_composition_arc_prim_paths(
    const char* query, const freeusd::usd::Stage& self, const std::vector<std::shared_ptr<freeusd::sdf::Layer>>& compose,
    const freeusd::sdf::Path& authored,
    const std::function<bool(const freeusd::usd::Stage& stage, const freeusd::sdf::Path& prim_path)>& visitor) {
  if (!visitor) {
    return false;
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key =
      std::to_string(reinterpret_cast<std::uintptr_t>(&self)) + "|primMetaArc|" + query + "|" + authored.GetString();
  if (!active_queries.insert(active_key).second) {
    return false;
  }
  ActiveQueryGuard active_guard{&active_queries, active_key};
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(authored)) {
      freeusd::sdf::Path mapped_query;
      const auto try_reference_list = [&](const std::vector<freeusd::sdf::PrimReference>& refs) -> bool {
        for (const freeusd::sdf::PrimReference& ref : refs) {
          std::shared_ptr<freeusd::usd::Stage> target_stage = open_asset_stage_from_reference(*layer, compose, ref);
          if (!target_stage) {
            continue;
          }
          const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const ArcScope arc(query, self, ancestor, authored, *target_stage, target_root);
          if (arc && visitor(*target_stage, mapped_query)) {
            return true;
          }
        }
        return false;
      };
      const auto try_internal_arcs = [&](const std::vector<freeusd::sdf::Path>& targets) -> bool {
        for (const freeusd::sdf::Path& target_root : targets) {
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const freeusd::sdf::Path mapped_composed = map_authored_to_composed_path(compose, mapped_query);
          const ArcScope arc(query, self, ancestor, authored, self, target_root);
          if (arc && visitor(self, mapped_composed)) {
            return true;
          }
        }
        return false;
      };
      if (try_reference_list(layer->ListPrimReferences(ancestor)) ||
          try_reference_list(layer->ListPrimPayloads(ancestor)) ||
          try_internal_arcs(layer->ListPrimInherits(ancestor)) ||
          try_internal_arcs(layer->ListPrimSpecializes(ancestor))) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

Stage::Stage(std::vector<std::shared_ptr<freeusd::sdf::Layer>> compose,
             std::vector<freeusd::sdf::LayerOffset> compose_offsets)
    : compose_(std::move(compose)),
      compose_offsets_(std::move(compose_offsets)),
      resolver_(std::make_unique<freeusd::ar::DefaultResolver>()) {}

std::shared_ptr<Stage> Stage::AttachRootLayer(std::shared_ptr<freeusd::sdf::Layer> root) {
  if (!root) {
    return {};
  }
  std::vector<std::shared_ptr<freeusd::sdf::Layer>> one;
  one.push_back(std::move(root));
  return std::shared_ptr<Stage>(new Stage(std::move(one), std::vector<freeusd::sdf::LayerOffset>(1)));
}

std::shared_ptr<Stage> Stage::AttachLayerStack(freeusd::pcp::LayerStack stack) {
  std::vector<std::shared_ptr<freeusd::sdf::Layer>> lys;
  std::vector<freeusd::sdf::LayerOffset> offsets;
  lys.reserve(stack.GetEntries().size());
  offsets.reserve(stack.GetEntries().size());
  for (const freeusd::pcp::LayerStackEntry& entry : stack.GetEntries()) {
    lys.push_back(entry.layer);
    offsets.push_back(entry.offset);
  }
  if (lys.empty()) {
    return {};
  }
  return std::shared_ptr<Stage>(new Stage(std::move(lys), std::move(offsets)));
}

std::shared_ptr<Stage> Stage::OpenFromRootFile(const std::string& layer_path, RootLayerSublayersPolicy sublayers,
                                               std::string* err_detail) {
  if (err_detail) {
    err_detail->clear();
  }
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path raw{layer_path};
  if (!fs::exists(raw, ec) || ec) {
    if (err_detail) {
      *err_detail = "layer file not found: " + layer_path;
    }
    return {};
  }
  const fs::path lp = fs::weakly_canonical(raw, ec);
  if (ec) {
    if (err_detail) {
      *err_detail = ec.message();
    }
    return {};
  }
  std::string anchor;
  if (lp.has_parent_path()) {
    anchor = lp.parent_path().string();
  } else {
    anchor = fs::current_path().string();
  }

  auto root = freeusd::sdf::Layer::NewAnonymous(lp.filename().string());
  root->SetIdentifier(lp.string());
  freeusd::io::usda::ParseResult pr{};
  std::string embedded_usda;
  const freeusd::usd::crate::UsdFileKind kind = freeusd::usd::crate::DetectUsdFileKindFromPath(lp.string(), nullptr);
  if (kind == freeusd::usd::crate::UsdFileKind::UsdcCrate) {
    // Spec-conformant crate files decode through io::usda::LoadFromFile. Repo fixtures that
    // use the older synthetic layout with an embedded USDA section still open via the bridge.
    pr = freeusd::io::usda::LoadFromFile(lp.string(), root);
    if (!pr.ok) {
      std::string crate_err;
      if (!freeusd::usd::crate::ReadUsdCrateUsdaSectionFromPath(lp.string(), embedded_usda, 8u * 1024u * 1024u,
                                                                &crate_err)) {
        if (err_detail) *err_detail = pr.message;
        return {};
      }
      root = freeusd::sdf::Layer::NewAnonymous(lp.filename().string());
      root->SetIdentifier(lp.string());
      pr = freeusd::io::usda::LoadFromString(embedded_usda, root);
    }
  } else {
    pr = freeusd::io::usda::LoadFromFile(lp.string(), root);
  }
  if (!pr.ok) {
    if (err_detail) {
      *err_detail = "USDA parse error: " + pr.message + " (line " + std::to_string(pr.line) + ")";
    }
    return {};
  }

  if (sublayers == RootLayerSublayersPolicy::None) {
    return AttachRootLayer(std::move(root));
  }

  const std::string anchor_canon = freeusd::ar::CanonicalizeFilesystemPath(anchor);
  freeusd::ar::DefaultResolver resolver(anchor_canon);
  auto resolve = [resolver, anchor_canon](const std::string& authored) mutable -> std::shared_ptr<freeusd::sdf::Layer> {
    const std::string abs = resolver.Resolve(std::string_view{authored});
    if (abs.empty() || anchor_canon.empty() ||
        !freeusd::ar::PathIsWithinRootDirectory(abs, anchor_canon)) {
      return {};
    }
    std::error_code e2;
    const fs::path ap{abs};
    if (!fs::exists(ap, e2) || e2) {
      return {};
    }
    const fs::path canon = fs::weakly_canonical(ap, e2);
    if (e2 || !freeusd::ar::PathIsWithinRootDirectory(canon.string(), anchor_canon)) {
      return {};
    }
    auto L = freeusd::sdf::Layer::NewAnonymous(canon.filename().string());
    L->SetIdentifier(canon.string());
    const auto pr2 = freeusd::io::usda::LoadFromFile(canon.string(), L);
    if (!pr2.ok) {
      return {};
    }
    return L;
  };

  if (sublayers == RootLayerSublayersPolicy::Shallow) {
    return AttachLayerStack(freeusd::pcp::ComposeSublayers(root, resolve));
  }
  if (sublayers == RootLayerSublayersPolicy::DepthFirst) {
    auto stage = AttachLayerStack(freeusd::pcp::ComposeSublayersDepthFirst(root, resolve));
    if (stage) {
      std::error_code ec;
      const fs::path abs = fs::absolute(lp, ec);
      stage->engine_root_path_ = ec ? lp.string() : abs.string();
      stage->engine_state_ = std::make_shared<EngineState>();
    }
    return stage;
  }
  return AttachRootLayer(std::move(root));
}

struct Stage::EngineState {
  std::mutex mutex;
  bool built = false;
  bool disabled = false;
  std::unique_ptr<freeusd::compose::ComposedStage> stage;
  std::vector<const freeusd::sdf::Layer*> layers;
  std::vector<std::uint64_t> revisions;
};

const freeusd::compose::ComposedStage* Stage::Engine() const {
  if (engine_root_path_.empty() || !engine_state_) {
    return nullptr;
  }
  EngineState& st = *engine_state_;
  std::lock_guard<std::mutex> lock(st.mutex);
  if (st.disabled) {
    return nullptr;
  }
  if (!st.built) {
    st.built = true;
    std::string err;
    st.stage = freeusd::compose::ComposedStage::Open(engine_root_path_, {}, &err);
    if (!st.stage || !st.stage->Errors().empty()) {
      st.disabled = true;
      st.stage.reset();
      return nullptr;
    }
    for (const auto& L : compose_) {
      st.layers.push_back(L.get());
      st.revisions.push_back(L ? L->Revision() : 0);
    }
    return st.stage.get();
  }
  // The engine reads the files; once any layer is edited in memory it no longer matches.
  bool same = st.layers.size() == compose_.size();
  for (std::size_t i = 0; same && i < compose_.size(); ++i) {
    same = st.layers[i] == compose_[i].get() && st.revisions[i] == (compose_[i] ? compose_[i]->Revision() : 0);
  }
  if (!same) {
    st.disabled = true;
    st.stage.reset();
    return nullptr;
  }
  return st.stage.get();
}

bool Stage::ReadFieldAtEvaluatedTime(const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name, double time,
                                     freeusd::vt::Value* out) const {
  if (!out || name.IsEmpty()) {
    return false;
  }
  if (const auto* engine = Engine()) {
    const std::string attr = prim_path.GetString() + "." + name.GetText();
    // Connections are followed by the legacy path below.
    if (engine->PropertyKind(attr) == "attribute" && engine->ResolveTargets(attr, "connectionPaths").empty()) {
      freeusd::usdc::Value ev;
      if (engine->ResolveAtTime(attr, time, &ev) && EngineValueToVt(ev, out)) {
        return true;
      }
    }
  }
  const freeusd::sdf::Path relocated_authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, prim_path) != prim_path &&
      map_authored_to_composed_path(compose_, relocated_authored) != prim_path) {
    return false;
  }
  freeusd::sdf::Path cur_prim = prim_path;
  freeusd::tf::Token cur_name = name;
  std::unordered_set<std::string> seen;
  for (int hops = 0; hops <= kAttrConnectionHopLimit; ++hops) {
    const std::string step = cur_prim.GetString() + '\x1f' + cur_name.GetText();
    if (!seen.insert(step).second) {
      return false;
    }
    freeusd::sdf::Path conn_to;
    if (!ResolveAttributeConnectionStrongestFirst(compose_, cur_prim, cur_name, &conn_to)) {
      const auto try_field_on_prim = [&](const freeusd::sdf::Path& query_prim) -> bool {
        for (std::size_t i = 0; i < compose_.size(); ++i) {
          const std::shared_ptr<freeusd::sdf::Layer>& layer = compose_[i];
          if (!layer) {
            continue;
          }
          double layer_time = time;
          if (!map_composed_time_to_layer_time(layer_offset_for_index(compose_offsets_, i), time, &layer_time)) {
            continue;
          }
          if (layer->GetFieldAtTime(query_prim, cur_name, layer_time, out)) {
            return true;
          }
        }
        return false;
      };
      if (try_field_on_prim(cur_prim)) {
        return true;
      }
      if (relocated_authored != cur_prim && try_field_on_prim(relocated_authored)) {
        return true;
      }
      static thread_local std::unordered_set<std::string> active_queries;
      const std::string active_key = std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|" + cur_prim.GetString() +
                                     "|" + cur_name.GetText() + "|" + std::to_string(time);
      if (!active_queries.insert(active_key).second) {
        return false;
      }
      ActiveQueryGuard active_guard{&active_queries, active_key};
      std::optional<ArcScope> connection;
      if (hops > 0 && !connection.emplace("field", *this, step)) {
        return false;
      }
      const freeusd::sdf::Path variant_root = freeusd::sdf::Path::FromString("/__VariantRoot");
      freeusd::sdf::Path arc_query = cur_prim;
      {
        const freeusd::sdf::Path mapped = map_composed_to_authored_path(compose_, cur_prim);
        if (map_authored_to_composed_path(compose_, mapped) == cur_prim) {
          arc_query = mapped;
        }
      }
      for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
        if (!layer) {
          continue;
        }
        for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(arc_query)) {
          freeusd::sdf::Path mapped_query;
          const auto try_reference_list = [&](const std::vector<freeusd::sdf::PrimReference>& refs) -> bool {
            for (const freeusd::sdf::PrimReference& ref : refs) {
              std::shared_ptr<Stage> target_stage = open_asset_stage_from_reference(*layer, compose_, ref);
              if (!target_stage) {
                continue;
              }
              const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
              if (!map_subtree_query_path(arc_query, ancestor, target_root, &mapped_query)) {
                continue;
              }
              freeusd::vt::Value tmp;
              const ArcScope arc("field", *this, ancestor, arc_query, *target_stage, target_root);
              if (arc && target_stage->ReadFieldAtEvaluatedTime(mapped_query, cur_name, time, &tmp)) {
                *out = std::move(tmp);
                return true;
              }
            }
            return false;
          };
          const auto try_internal_arcs = [&](const std::vector<freeusd::sdf::Path>& targets) -> bool {
            for (const freeusd::sdf::Path& target_root : targets) {
              if (!map_subtree_query_path(arc_query, ancestor, target_root, &mapped_query)) {
                continue;
              }
              freeusd::vt::Value tmp;
              const ArcScope arc("field", *this, ancestor, arc_query, *this, target_root);
              if (arc && ReadFieldAtEvaluatedTime(map_authored_to_composed_path(compose_, mapped_query), cur_name, time, &tmp)) {
                *out = std::move(tmp);
                return true;
              }
            }
            return false;
          };
          for (const std::string& set_name : layer->ListPrimVariantSetNames(ancestor)) {
            std::string selected;
            if (!GetComposedPrimVariantSelection(map_authored_to_composed_path(compose_, ancestor), set_name, &selected)) {
              continue;
            }
            std::string payload_body;
            if (!layer->GetPrimVariantPayload(ancestor, set_name, selected, &payload_body)) {
              continue;
            }
            std::shared_ptr<Stage> variant_stage = build_variant_stage_from_payload(*layer, payload_body);
            if (!variant_stage || !map_subtree_query_path(arc_query, ancestor, variant_root, &mapped_query)) {
              continue;
            }
            freeusd::vt::Value tmp;
            const ArcScope arc("field", *this, ancestor, arc_query, *variant_stage, variant_root);
            if (arc && variant_stage->ReadFieldAtEvaluatedTime(mapped_query, cur_name, time, &tmp)) {
              *out = std::move(tmp);
              return true;
            }
          }
          if (try_reference_list(layer->ListPrimReferences(ancestor))) {
            return true;
          }
          if (try_reference_list(layer->ListPrimPayloads(ancestor))) {
            return true;
          }
          if (try_internal_arcs(layer->ListPrimInherits(ancestor))) {
            return true;
          }
          if (try_internal_arcs(layer->ListPrimSpecializes(ancestor))) {
            return true;
          }
        }
      }
      return false;
    }
    if (!conn_to.IsPropertyPath()) {
      return false;
    }
    cur_prim = conn_to.GetPrimPath();
    cur_name = freeusd::tf::Token{conn_to.GetName()};
    if (cur_name.IsEmpty()) {
      return false;
    }
  }
  return false;
}

bool Stage::HasFieldOpinion(const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name) const {
  if (name.IsEmpty()) {
    return false;
  }
  freeusd::vt::Value tmp;
  if (ReadFieldAtEvaluatedTime(prim_path, name, 1.0, &tmp)) {
    return true;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasAttributeConnection(authored, name)) {
      return true;
    }
  }
  return false;
}

bool Stage::HasAttributeConnection(const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& attr_name) const {
  if (attr_name.IsEmpty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasAttributeConnection(authored, attr_name)) {
      return true;
    }
  }
  return false;
}

bool Stage::GetComposedAttributeConnectionTarget(const freeusd::sdf::Path& prim_path,
                                                 const freeusd::tf::Token& attr_name,
                                                 freeusd::sdf::Path* out_target) const {
  if (!out_target || attr_name.IsEmpty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  freeusd::sdf::Path target;
  if (!ResolveAttributeConnectionStrongestFirst(compose_, authored, attr_name, &target)) {
    return false;
  }
  *out_target = map_authored_to_composed_path(compose_, target);
  return true;
}

bool Stage::PrimPathInUse(const freeusd::sdf::Path& path) const {
  if (!path.IsPrimPath()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, path);
  if (map_authored_to_composed_path(compose_, authored) != path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const auto& q : L->ListPrimPaths()) {
      if (q == authored) {
        return true;
      }
    }
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key =
      std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|prim|" + authored.GetString();
  if (!active_queries.insert(active_key).second) {
    return false;
  }
  ActiveQueryGuard active_guard{&active_queries, active_key};
  const freeusd::sdf::Path variant_root = freeusd::sdf::Path::FromString("/__VariantRoot");
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(authored)) {
      freeusd::sdf::Path mapped_query;
      for (const std::string& set_name : layer->ListPrimVariantSetNames(ancestor)) {
        std::string selected;
        std::string payload_body;
        if (!GetComposedPrimVariantSelection(map_authored_to_composed_path(compose_, ancestor), set_name, &selected) ||
            !layer->GetPrimVariantPayload(ancestor, set_name, selected, &payload_body) ||
            !map_subtree_query_path(authored, ancestor, variant_root, &mapped_query)) {
          continue;
        }
        std::shared_ptr<Stage> variant_stage = build_variant_stage_from_payload(*layer, payload_body);
        if (!variant_stage) {
          continue;
        }
        const ArcScope arc("prim", *this, ancestor, authored, *variant_stage, variant_root);
        if (arc && variant_stage->PrimPathInUse(mapped_query)) {
          return true;
        }
      }
      const auto try_reference_list = [&](const std::vector<freeusd::sdf::PrimReference>& refs) -> bool {
        for (const freeusd::sdf::PrimReference& ref : refs) {
          std::shared_ptr<Stage> target_stage = open_asset_stage_from_reference(*layer, compose_, ref);
          if (!target_stage) {
            continue;
          }
          const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const ArcScope arc("prim", *this, ancestor, authored, *target_stage, target_root);
          if (arc && target_stage->PrimPathInUse(mapped_query)) {
            return true;
          }
        }
        return false;
      };
      if (try_reference_list(layer->ListPrimReferences(ancestor)) || try_reference_list(layer->ListPrimPayloads(ancestor))) {
        return true;
      }
      const auto try_internal_arcs = [&](const std::vector<freeusd::sdf::Path>& targets) -> bool {
        for (const freeusd::sdf::Path& target_root : targets) {
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const ArcScope arc("prim", *this, ancestor, authored, *this, target_root);
          if (arc && PrimPathInUse(map_authored_to_composed_path(compose_, mapped_query))) {
            return true;
          }
        }
        return false;
      };
      if (try_internal_arcs(layer->ListPrimInherits(ancestor)) || try_internal_arcs(layer->ListPrimSpecializes(ancestor))) {
        return true;
      }
    }
  }
  return false;
}

bool Stage::ReadRelationship(const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& rel_name,
                             std::vector<freeusd::sdf::Path>* out_targets) const {
  if (!out_targets || rel_name.IsEmpty()) {
    return false;
  }
  out_targets->clear();
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  bool any = false;
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L || !L->HasRelationship(authored, rel_name)) {
      continue;
    }
    const std::vector<freeusd::sdf::Path> part = map_authored_targets_to_composed(compose_, L->GetRelationshipTargets(authored, rel_name));
    out_targets->insert(out_targets->end(), part.begin(), part.end());
    any = true;
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key = std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|rel|" + authored.GetString() +
                                 "|" + rel_name.GetText();
  if (!active_queries.insert(active_key).second) {
    return any;
  }
  ActiveQueryGuard active_guard{&active_queries, active_key};
  const freeusd::sdf::Path variant_root = freeusd::sdf::Path::FromString("/__VariantRoot");
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(authored)) {
      freeusd::sdf::Path mapped_query;
      for (const std::string& set_name : layer->ListPrimVariantSetNames(ancestor)) {
        std::string selected;
        std::string payload_body;
        if (!GetComposedPrimVariantSelection(map_authored_to_composed_path(compose_, ancestor), set_name, &selected) ||
            !layer->GetPrimVariantPayload(ancestor, set_name, selected, &payload_body) ||
            !map_subtree_query_path(authored, ancestor, variant_root, &mapped_query)) {
          continue;
        }
        std::shared_ptr<Stage> variant_stage = build_variant_stage_from_payload(*layer, payload_body);
        if (!variant_stage) {
          continue;
        }
        std::vector<freeusd::sdf::Path> part;
        const ArcScope arc("relationship", *this, ancestor, authored, *variant_stage, variant_root);
        if (arc && variant_stage->ReadRelationship(mapped_query, rel_name, &part)) {
          out_targets->insert(out_targets->end(), part.begin(), part.end());
          any = true;
        }
      }
      const auto pull_reference_targets = [&](const std::vector<freeusd::sdf::PrimReference>& refs) {
        for (const freeusd::sdf::PrimReference& ref : refs) {
          std::shared_ptr<Stage> target_stage = open_asset_stage_from_reference(*layer, compose_, ref);
          if (!target_stage) {
            continue;
          }
          const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          std::vector<freeusd::sdf::Path> part;
          const ArcScope arc("relationship", *this, ancestor, authored, *target_stage, target_root);
          if (arc && target_stage->ReadRelationship(mapped_query, rel_name, &part)) {
            out_targets->insert(out_targets->end(), part.begin(), part.end());
            any = true;
          }
        }
      };
      pull_reference_targets(layer->ListPrimReferences(ancestor));
      pull_reference_targets(layer->ListPrimPayloads(ancestor));
      const auto pull_internal_targets = [&](const std::vector<freeusd::sdf::Path>& targets) {
        for (const freeusd::sdf::Path& target_root : targets) {
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          std::vector<freeusd::sdf::Path> part;
          const ArcScope arc("relationship", *this, ancestor, authored, *this, target_root);
          if (arc && ReadRelationship(map_authored_to_composed_path(compose_, mapped_query), rel_name, &part)) {
            out_targets->insert(out_targets->end(), part.begin(), part.end());
            any = true;
          }
        }
      };
      pull_internal_targets(layer->ListPrimInherits(ancestor));
      pull_internal_targets(layer->ListPrimSpecializes(ancestor));
    }
  }
  return any;
}

bool Stage::HasRelationship(const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& rel_name) const {
  std::vector<freeusd::sdf::Path> targets;
  return ReadRelationship(prim_path, rel_name, &targets);
}

std::vector<freeusd::sdf::PrimReference> Stage::ReadPrimReferences(const freeusd::sdf::Path& prim_path) const {
  std::vector<freeusd::sdf::PrimReference> out;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return out;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::vector<freeusd::sdf::PrimReference> part =
        apply_composed_prefix_substitutions_to_refs(compose_, L->ListPrimReferences(authored));
    out.insert(out.end(), part.begin(), part.end());
  }
  return out;
}

bool Stage::HasPrimReferences(const freeusd::sdf::Path& prim_path) const {
  return !ReadPrimReferences(prim_path).empty();
}

std::vector<freeusd::sdf::Path> Stage::ReadPrimInherits(const freeusd::sdf::Path& prim_path) const {
  std::vector<freeusd::sdf::Path> out;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return out;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::vector<freeusd::sdf::Path> part = map_authored_targets_to_composed(compose_, L->ListPrimInherits(authored));
    out.insert(out.end(), part.begin(), part.end());
  }
  return out;
}

bool Stage::HasPrimInherits(const freeusd::sdf::Path& prim_path) const {
  return !ReadPrimInherits(prim_path).empty();
}

std::vector<freeusd::sdf::Path> Stage::ReadPrimSpecializes(const freeusd::sdf::Path& prim_path) const {
  std::vector<freeusd::sdf::Path> out;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return out;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::vector<freeusd::sdf::Path> part =
        map_authored_targets_to_composed(compose_, L->ListPrimSpecializes(authored));
    out.insert(out.end(), part.begin(), part.end());
  }
  return out;
}

bool Stage::HasPrimSpecializes(const freeusd::sdf::Path& prim_path) const {
  return !ReadPrimSpecializes(prim_path).empty();
}

std::vector<freeusd::sdf::PrimReference> Stage::ReadPrimPayloads(const freeusd::sdf::Path& prim_path) const {
  std::vector<freeusd::sdf::PrimReference> out;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return out;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::vector<freeusd::sdf::PrimReference> part =
        apply_composed_prefix_substitutions_to_refs(compose_, L->ListPrimPayloads(authored));
    out.insert(out.end(), part.begin(), part.end());
  }
  return out;
}

bool Stage::HasPrimPayloads(const freeusd::sdf::Path& prim_path) const {
  return !ReadPrimPayloads(prim_path).empty();
}

namespace {

// The prim's kind, or else its type name, from the composition engine ("" when neither is set).
std::string EnginePrimKind(const freeusd::compose::ComposedStage& engine, const std::string& path) {
  freeusd::usdc::Value v;
  if (engine.ResolveField(path, "kind", &v) && !v.strings.empty() && !v.strings[0].empty()) return v.strings[0];
  if (engine.ResolveField(path, "typeName", &v) && !v.strings.empty()) return v.strings[0];
  return {};
}

}  // namespace

freeusd::tf::Token Stage::ResolvePrimKind(const freeusd::sdf::Path& prim_path) const {
  if (const auto* engine = Engine()) {
    // The engine composes every arc, variants included (prims that only exist inside a variant
    // or below a reference a variant adds keep their type).
    if (engine->GetPrim(prim_path.GetString())) {
      const std::string k = EnginePrimKind(*engine, prim_path.GetString());
      if (!k.empty()) return freeusd::tf::Token{k};
    }
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    if (L->HasPrimKind(authored)) {
      return L->GetPrimKind(authored);
    }
    freeusd::vt::Value kv;
    if (L->GetField(authored, freeusd::tf::Token{"kind"}, &kv)) {
      freeusd::tf::Token t;
      if (kv.GetToken(&t) && !t.IsEmpty()) {
        return t;
      }
      std::string s;
      if (kv.GetString(&s) && !s.empty()) {
        return freeusd::tf::Token{s};
      }
    }
  }
  freeusd::tf::Token arc_kind;
  visit_composition_arc_prim_paths("ResolvePrimKind", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    const freeusd::tf::Token k = stage.ResolvePrimKind(p);
    if (!k.IsEmpty()) {
      arc_kind = k;
      return true;
    }
    return false;
  });
  return arc_kind;
}

bool Stage::ResolveHasPrimKind(const freeusd::sdf::Path& prim_path) const {
  if (const auto* engine = Engine()) {
    if (engine->GetPrim(prim_path.GetString()) && !EnginePrimKind(*engine, prim_path.GetString()).empty()) return true;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    if (L->HasPrimKind(authored)) {
      return true;
    }
    freeusd::vt::Value kv;
    if (L->GetField(authored, freeusd::tf::Token{"kind"}, &kv)) {
      freeusd::tf::Token t;
      if (kv.GetToken(&t) && !t.IsEmpty()) {
        return true;
      }
      std::string s;
      if (kv.GetString(&s) && !s.empty()) {
        return true;
      }
    }
  }
  return visit_composition_arc_prim_paths("ResolveHasPrimKind", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.ResolveHasPrimKind(p);
  });
}

freeusd::sdf::Layer::PrimSpecifierKind Stage::GetAuthoredPrimSpecifierKind(const freeusd::sdf::Path& prim_path) const {
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimSpecifierOpinion(authored)) {
      return L->GetPrimSpecifier(authored);
    }
  }
  return freeusd::sdf::Layer::PrimSpecifierKind::Default;
}

freeusd::sdf::Layer::PrimSpecifierKind Stage::ResolvePrimSpecifierKind(const freeusd::sdf::Path& prim_path) const {
  if (const auto* engine = Engine()) {
    if (engine->GetPrim(prim_path.GetString())) {
      switch (engine->ResolveSpecifier(prim_path.GetString())) {
        case 1:
          return freeusd::sdf::Layer::PrimSpecifierKind::Over;
        case 2:
          return freeusd::sdf::Layer::PrimSpecifierKind::Class;
        default:
          return freeusd::sdf::Layer::PrimSpecifierKind::Default;
      }
    }
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return freeusd::sdf::Layer::PrimSpecifierKind::Default;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimSpecifierOpinion(authored)) {
      return L->GetPrimSpecifier(authored);
    }
  }
  freeusd::sdf::Layer::PrimSpecifierKind inherited = freeusd::sdf::Layer::PrimSpecifierKind::Default;
  VisitInternalArcMappedPrimPaths(authored, [&](const freeusd::sdf::Path& mapped_composed) {
    const freeusd::sdf::Layer::PrimSpecifierKind kind = ResolvePrimSpecifierKind(mapped_composed);
    if (kind != freeusd::sdf::Layer::PrimSpecifierKind::Default) {
      inherited = kind;
      return true;
    }
    return false;
  });
  return inherited;
}

bool Stage::ResolvePrimActive(const freeusd::sdf::Path& prim_path) const {
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return true;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimActiveOpinion(authored)) {
      return L->IsPrimActive(authored);
    }
  }
  bool arc_active = true;
  if (visit_composition_arc_prim_paths("ResolvePrimActive", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
        if (stage.ResolveHasPrimActiveOpinion(p)) {
          arc_active = stage.ResolvePrimActive(p);
          return true;
        }
        return false;
      })) {
    return arc_active;
  }
  return true;
}

bool Stage::ResolveHasPrimActiveOpinion(const freeusd::sdf::Path& prim_path) const {
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimActiveOpinion(authored)) {
      return true;
    }
  }
  return visit_composition_arc_prim_paths("ResolvePrimActive", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.ResolveHasPrimActiveOpinion(p);
  });
}

bool Stage::VisitInternalArcMappedPrimPaths(
    const freeusd::sdf::Path& authored,
    const std::function<bool(const freeusd::sdf::Path& mapped_composed)>& visitor) const {
  if (!visitor) {
    return false;
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key =
      std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|customDataArc|" + authored.GetString();
  if (!active_queries.insert(active_key).second) {
    return false;
  }
  ActiveQueryGuard active_guard{&active_queries, active_key};
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(authored)) {
      freeusd::sdf::Path mapped_query;
      const auto try_internal_arcs = [&](const std::vector<freeusd::sdf::Path>& targets) -> bool {
        for (const freeusd::sdf::Path& target_root : targets) {
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const freeusd::sdf::Path mapped_composed = map_authored_to_composed_path(compose_, mapped_query);
          const ArcScope arc("specifier", *this, ancestor, authored, *this, target_root);
          if (arc && visitor(mapped_composed)) {
            return true;
          }
        }
        return false;
      };
      if (try_internal_arcs(layer->ListPrimInherits(ancestor)) ||
          try_internal_arcs(layer->ListPrimSpecializes(ancestor))) {
        return true;
      }
    }
  }
  return false;
}

bool Stage::GetComposedPrimCustomData(const freeusd::sdf::Path& prim_path, const std::string& key,
                                      freeusd::vt::Value* out) const {
  if (!out || key.empty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimCustomDataKey(authored, key)) {
      return L->GetPrimCustomDataEntry(authored, key, out);
    }
  }
  freeusd::vt::Value tmp;
  const bool found = visit_composition_arc_prim_paths("GetComposedPrimCustomData", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.GetComposedPrimCustomData(p, key, &tmp);
  });
  if (found) {
    *out = std::move(tmp);
  }
  return found;
}

bool Stage::PrimCustomDataKeyInAnyLayer(const freeusd::sdf::Path& prim_path, const std::string& key) const {
  if (key.empty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimCustomDataKey(authored, key)) {
      return true;
    }
  }
  return visit_composition_arc_prim_paths("PrimCustomDataKeyInAnyLayer", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.PrimCustomDataKeyInAnyLayer(p, key);
  });
}

std::vector<std::string> Stage::ListComposedPrimCustomDataKeys(const freeusd::sdf::Path& prim_path) const {
  std::set<std::string> keys;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& k : L->ListPrimCustomDataKeys(authored)) {
      keys.insert(k);
    }
  }
  visit_composition_arc_prim_paths("ListComposedPrimCustomDataKeys", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    for (const std::string& k : stage.ListComposedPrimCustomDataKeys(p)) {
      keys.insert(k);
    }
    return false;
  });
  return std::vector<std::string>(keys.begin(), keys.end());
}

bool Stage::GetComposedCustomLayerData(const std::string& key, freeusd::vt::Value* out) const {
  if (!out || key.empty()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasCustomLayerDataKey(key)) {
      return L->GetCustomLayerDataEntry(key, out);
    }
  }
  return false;
}

bool Stage::CustomLayerDataKeyInAnyLayer(const std::string& key) const {
  if (key.empty()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasCustomLayerDataKey(key)) {
      return true;
    }
  }
  return false;
}

std::vector<std::string> Stage::ListComposedCustomLayerDataKeys() const {
  std::set<std::string> keys;
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& k : L->ListCustomLayerDataKeys()) {
      keys.insert(k);
    }
  }
  return std::vector<std::string>(keys.begin(), keys.end());
}

bool Stage::GetComposedPrimVariantSelection(const freeusd::sdf::Path& prim_path, const std::string& variantSet,
                                            std::string* outName) const {
  if (!outName || variantSet.empty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimVariantSelectionKey(authored, variantSet)) {
      return L->GetPrimVariantSelectionEntry(authored, variantSet, outName);
    }
  }
  std::string tmp;
  const bool found = visit_composition_arc_prim_paths("GetComposedPrimVariantSelection", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.GetComposedPrimVariantSelection(p, variantSet, &tmp);
  });
  if (found) {
    *outName = std::move(tmp);
  }
  return found;
}

bool Stage::PrimVariantSelectionSetInAnyLayer(const freeusd::sdf::Path& prim_path,
                                              const std::string& variantSet) const {
  if (variantSet.empty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimVariantSelectionKey(authored, variantSet)) {
      return true;
    }
  }
  return visit_composition_arc_prim_paths("PrimVariantSelectionSetInAnyLayer", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.PrimVariantSelectionSetInAnyLayer(p, variantSet);
  });
}

std::vector<std::string> Stage::ListComposedPrimVariantSelectionSets(const freeusd::sdf::Path& prim_path) const {
  std::set<std::string> keys;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& k : L->ListPrimVariantSelectionSets(authored)) {
      keys.insert(k);
    }
  }
  visit_composition_arc_prim_paths("ListComposedPrimVariantSelectionSets", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    for (const std::string& k : stage.ListComposedPrimVariantSelectionSets(p)) {
      keys.insert(k);
    }
    return false;
  });
  return std::vector<std::string>(keys.begin(), keys.end());
}

std::vector<std::string> Stage::ListComposedPrimVariantSetNames(const freeusd::sdf::Path& prim_path) const {
  std::set<std::string> names;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& n : L->ListPrimVariantSetNames(authored)) {
      names.insert(n);
    }
  }
  visit_composition_arc_prim_paths("ListComposedPrimVariantSetNames", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    for (const std::string& n : stage.ListComposedPrimVariantSetNames(p)) {
      names.insert(n);
    }
    return false;
  });
  return std::vector<std::string>(names.begin(), names.end());
}

bool Stage::PrimVariantSetDeclaredInAnyLayer(const freeusd::sdf::Path& prim_path,
                                             const std::string& variantSetName) const {
  if (variantSetName.empty()) {
    return false;
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimVariantSet(authored, variantSetName)) {
      return true;
    }
  }
  return visit_composition_arc_prim_paths("PrimVariantSetDeclaredInAnyLayer", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    return stage.PrimVariantSetDeclaredInAnyLayer(p, variantSetName);
  });
}

std::vector<std::string> Stage::GetComposedPrimVariantNames(const freeusd::sdf::Path& prim_path,
                                                            const std::string& variantSetName) const {
  if (variantSetName.empty()) {
    return {};
  }
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrimVariantSet(authored, variantSetName)) {
      return L->ListPrimVariantNames(authored, variantSetName);
    }
  }
  std::vector<std::string> arc_names;
  visit_composition_arc_prim_paths("GetComposedPrimVariantNames", *this, compose_, authored, [&](const Stage& stage, const freeusd::sdf::Path& p) {
    arc_names = stage.GetComposedPrimVariantNames(p, variantSetName);
    return !arc_names.empty();
  });
  return arc_names;
}

std::vector<std::string> Stage::ListComposedFieldNames(const freeusd::sdf::Path& prim_path) const {
  std::set<std::string> keys;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& k : L->ListFieldNames(authored)) {
      keys.insert(k);
    }
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key =
      std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|fields|" + authored.GetString();
  if (!active_queries.insert(active_key).second) {
    return std::vector<std::string>(keys.begin(), keys.end());
  }
  ActiveQueryGuard active_guard{&active_queries, active_key};
  const freeusd::sdf::Path variant_root = freeusd::sdf::Path::FromString("/__VariantRoot");
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& ancestor : prim_ancestors_deepest_first(authored)) {
      freeusd::sdf::Path mapped_query;
      for (const std::string& set_name : layer->ListPrimVariantSetNames(ancestor)) {
        std::string selected;
        std::string payload_body;
        if (!GetComposedPrimVariantSelection(map_authored_to_composed_path(compose_, ancestor), set_name, &selected) ||
            !layer->GetPrimVariantPayload(ancestor, set_name, selected, &payload_body) ||
            !map_subtree_query_path(authored, ancestor, variant_root, &mapped_query)) {
          continue;
        }
        std::shared_ptr<Stage> variant_stage = build_variant_stage_from_payload(*layer, payload_body);
        if (!variant_stage) {
          continue;
        }
        const ArcScope arc("fields", *this, ancestor, authored, *variant_stage, variant_root);
        if (!arc) {
          continue;
        }
        for (const std::string& k : variant_stage->ListComposedFieldNames(mapped_query)) {
          keys.insert(k);
        }
      }
      const auto pull_reference_fields = [&](const std::vector<freeusd::sdf::PrimReference>& refs) {
        for (const freeusd::sdf::PrimReference& ref : refs) {
          std::shared_ptr<Stage> target_stage = open_asset_stage_from_reference(*layer, compose_, ref);
          if (!target_stage) {
            continue;
          }
          const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const ArcScope arc("fields", *this, ancestor, authored, *target_stage, target_root);
          if (!arc) {
            continue;
          }
          for (const std::string& k : target_stage->ListComposedFieldNames(mapped_query)) {
            keys.insert(k);
          }
        }
      };
      pull_reference_fields(layer->ListPrimReferences(ancestor));
      pull_reference_fields(layer->ListPrimPayloads(ancestor));
      const auto pull_internal_fields = [&](const std::vector<freeusd::sdf::Path>& targets) {
        for (const freeusd::sdf::Path& target_root : targets) {
          if (!map_subtree_query_path(authored, ancestor, target_root, &mapped_query)) {
            continue;
          }
          const ArcScope arc("fields", *this, ancestor, authored, *this, target_root);
          if (!arc) {
            continue;
          }
          for (const std::string& k : ListComposedFieldNames(map_authored_to_composed_path(compose_, mapped_query))) {
            keys.insert(k);
          }
        }
      };
      pull_internal_fields(layer->ListPrimInherits(ancestor));
      pull_internal_fields(layer->ListPrimSpecializes(ancestor));
    }
  }
  return std::vector<std::string>(keys.begin(), keys.end());
}

std::vector<double> Stage::ListComposedFieldSampleTimes(const freeusd::sdf::Path& prim_path,
                                                         const freeusd::tf::Token& name) const {
  std::set<double> times;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  if (!name.IsEmpty()) {
    for (std::size_t i = 0; i < compose_.size(); ++i) {
      const std::shared_ptr<freeusd::sdf::Layer>& L = compose_[i];
      if (!L) {
        continue;
      }
      const freeusd::sdf::LayerOffset& offset = layer_offset_for_index(compose_offsets_, i);
      for (const double t : L->ListSampleTimes(authored, name)) {
        times.insert(map_layer_time_to_composed_time(offset, t));
      }
    }
  }
  return std::vector<double>(times.begin(), times.end());
}

std::vector<std::string> Stage::ListComposedRelationshipNames(const freeusd::sdf::Path& prim_path) const {
  std::set<std::string> keys;
  const freeusd::sdf::Path authored = map_composed_to_authored_path(compose_, prim_path);
  if (map_authored_to_composed_path(compose_, authored) != prim_path) {
    return {};
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    for (const std::string& k : L->ListRelationshipNames(authored)) {
      keys.insert(k);
    }
  }
  return std::vector<std::string>(keys.begin(), keys.end());
}

std::vector<freeusd::sdf::Path> Stage::ListComposedPrimPaths() const {
  std::vector<freeusd::sdf::Path> out;
  std::unordered_set<std::string> seen;
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& p : layer->ListPrimPaths()) {
      const freeusd::sdf::Path composed = map_authored_to_composed_path(compose_, p);
      if ((composed.IsPrimPath() || composed.IsAbsoluteRootPath()) && seen.insert(composed.GetString()).second) {
        out.push_back(composed);
      }
    }
  }
  const std::function<void(const freeusd::sdf::Path&)> descend = [&](const freeusd::sdf::Path& parent) {
    for (const Prim& child : GetChildren(parent)) {
      // Prims authored in a layer are listed already, but arcs and variants can still add children below them.
      if (seen.insert(child.GetPath().GetString()).second) {
        out.push_back(child.GetPath());
      }
      descend(child.GetPath());
    }
  };
  descend(freeusd::sdf::Path::AbsoluteRootPath());
  std::sort(out.begin(), out.end(), [](const freeusd::sdf::Path& a, const freeusd::sdf::Path& b) {
    return a.GetString() < b.GetString();
  });
  return out;
}

bool Stage::GetComposedRelocateTarget(const freeusd::sdf::Path& fromPrimPath, freeusd::sdf::Path* outToPrimPath) const {
  if (!outToPrimPath || !fromPrimPath.IsPrimPath()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasRelocate(fromPrimPath)) {
      return L->GetRelocateTarget(fromPrimPath, outToPrimPath);
    }
  }
  return false;
}

bool Stage::RelocateSourceInAnyLayer(const freeusd::sdf::Path& fromPrimPath) const {
  if (!fromPrimPath.IsPrimPath()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasRelocate(fromPrimPath)) {
      return true;
    }
  }
  return false;
}

std::vector<std::pair<freeusd::sdf::Path, freeusd::sdf::Path>> Stage::ListComposedRelocates() const {
  return list_composed_relocates(compose_);
}

bool Stage::GetComposedPrefixSubstitution(const std::string& fromPrefix, std::string* outToPrefix) const {
  if (!outToPrefix || fromPrefix.empty()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrefixSubstitution(fromPrefix)) {
      return L->GetPrefixSubstitution(fromPrefix, outToPrefix);
    }
  }
  return false;
}

bool Stage::PrefixSubstitutionKeyInAnyLayer(const std::string& fromPrefix) const {
  if (fromPrefix.empty()) {
    return false;
  }
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (L && L->HasPrefixSubstitution(fromPrefix)) {
      return true;
    }
  }
  return false;
}

std::vector<std::pair<std::string, std::string>> Stage::ListComposedPrefixSubstitutions() const {
  return list_composed_prefix_substitutions(compose_);
}

bool Stage::HasDefaultPrim() const {
  const std::shared_ptr<freeusd::sdf::Layer> r = GetRootLayerPtr();
  return static_cast<bool>(r && r->HasDefaultPrim());
}

std::string Stage::GetDefaultPrimName() const {
  const std::shared_ptr<freeusd::sdf::Layer> r = GetRootLayerPtr();
  if (!r || !r->HasDefaultPrim()) {
    return {};
  }
  const std::optional<std::string_view> dp = r->GetDefaultPrim();
  if (!dp.has_value()) {
    return {};
  }
  return std::string{*dp};
}

Prim Stage::GetDefaultPrim() const {
  if (!HasDefaultPrim()) {
    return {};
  }
  const std::string n = GetDefaultPrimName();
  if (n.empty()) {
    return {};
  }
  const freeusd::sdf::Path p =
      freeusd::sdf::Path::AbsoluteRootPath().AppendChild(freeusd::tf::Token(n));
  return GetPrimAtPath(map_authored_to_composed_path(compose_, p));
}

std::optional<double> Stage::GetStartTimeCode() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<double> v = L->GetStartTimeCode();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<double> Stage::GetEndTimeCode() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<double> v = L->GetEndTimeCode();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<double> Stage::GetTimeCodesPerSecond() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<double> v = L->GetTimeCodesPerSecond();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<double> Stage::GetFramesPerSecond() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<double> v = L->GetFramesPerSecond();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<int> Stage::GetFramePrecision() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<int> v = L->GetFramePrecision();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<double> Stage::GetMetersPerUnit() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<double> v = L->GetMetersPerUnit();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::optional<std::string> Stage::GetUpAxis() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::optional<std::string> v = L->GetUpAxis();
    if (v.has_value()) {
      return v;
    }
  }
  return std::nullopt;
}

std::vector<freeusd::sdf::Path> Stage::GetPrimOrder() const {
  for (const std::shared_ptr<freeusd::sdf::Layer>& L : compose_) {
    if (!L) {
      continue;
    }
    const std::vector<freeusd::sdf::Path>& po = L->GetPrimOrder();
    if (!po.empty()) {
      return po;
    }
  }
  return {};
}

freeusd::sdf::Path Stage::GetPseudoRootPath() const { return freeusd::sdf::Path::AbsoluteRootPath(); }

Prim Stage::GetPrimAtPath(const freeusd::sdf::Path& path) const {
  if (!path.IsPrimPath()) {
    return {};
  }
  return Prim{weak_from_this(), path};
}

void Stage::TraversePreorder(const std::function<bool(const Prim& prim)>& visitor) const {
  if (!visitor) {
    return;
  }
  const std::weak_ptr<const Stage> wp = weak_from_this();
  const std::function<void(const freeusd::sdf::Path&)> descend = [&](const freeusd::sdf::Path& path) {
    const Prim prim{wp, path};
    if (!prim.IsValid()) {
      return;
    }
    if (!visitor(prim)) {
      return;
    }
    for (const Prim& ch : GetChildren(path)) {
      descend(ch.GetPath());
    }
  };
  for (const Prim& root : GetChildren(freeusd::sdf::Path::AbsoluteRootPath())) {
    descend(root.GetPath());
  }
}

std::vector<Prim> Stage::GetChildren(const freeusd::sdf::Path& primPath) const {
  std::vector<Prim> out;
  if (!primPath.IsPrimPath() && !primPath.IsAbsoluteRootPath()) {
    return out;
  }
  std::unordered_map<std::string, freeusd::sdf::Path> unique;
  const auto add_child = [&](const freeusd::sdf::Path& child_path) {
    if (child_path.IsPrimPath() && child_path.GetParentPath() == primPath) {
      unique[child_path.GetString()] = child_path;
    }
  };
  for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
    if (!layer) {
      continue;
    }
    for (const freeusd::sdf::Path& p : layer->ListPrimPaths()) {
      add_child(map_authored_to_composed_path(compose_, p));
    }
  }
  static thread_local std::unordered_set<std::string> active_queries;
  const std::string active_key =
      std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "|children|" + primPath.GetString();
  if (active_queries.insert(active_key).second) {
    ActiveQueryGuard active_guard{&active_queries, active_key};
    const freeusd::sdf::Path authored_parent =
        primPath.IsAbsoluteRootPath() ? primPath : map_composed_to_authored_path(compose_, primPath);
    const freeusd::sdf::Path variant_root = freeusd::sdf::Path::FromString("/__VariantRoot");
    for (const std::shared_ptr<freeusd::sdf::Layer>& layer : compose_) {
      if (!layer) {
        continue;
      }
      const std::vector<freeusd::sdf::Path> ancestors =
          authored_parent.IsPrimPath() ? prim_ancestors_deepest_first(authored_parent) : std::vector<freeusd::sdf::Path>{};
      for (const freeusd::sdf::Path& ancestor : ancestors) {
        freeusd::sdf::Path mapped_parent;
        for (const std::string& set_name : layer->ListPrimVariantSetNames(ancestor)) {
          std::string selected;
          std::string payload_body;
          if (!GetComposedPrimVariantSelection(map_authored_to_composed_path(compose_, ancestor), set_name, &selected) ||
              !layer->GetPrimVariantPayload(ancestor, set_name, selected, &payload_body) ||
              !map_subtree_query_path(authored_parent, ancestor, variant_root, &mapped_parent)) {
            continue;
          }
          std::shared_ptr<Stage> variant_stage = build_variant_stage_from_payload(*layer, payload_body);
          if (!variant_stage) {
            continue;
          }
          const ArcScope arc("children", *this, ancestor, authored_parent, *variant_stage, variant_root);
          if (!arc) {
            continue;
          }
          for (const Prim& child : variant_stage->GetChildren(mapped_parent)) {
            freeusd::sdf::Path mapped_back;
            if (map_subtree_query_path(child.GetPath(), mapped_parent, authored_parent, &mapped_back)) {
              add_child(map_authored_to_composed_path(compose_, mapped_back));
            }
          }
        }
        const auto pull_reference_children = [&](const std::vector<freeusd::sdf::PrimReference>& refs) {
          for (const freeusd::sdf::PrimReference& ref : refs) {
            std::shared_ptr<Stage> target_stage = open_asset_stage_from_reference(*layer, compose_, ref);
            if (!target_stage) {
              continue;
            }
            const freeusd::sdf::Path target_root = reference_target_root(*target_stage, ref);
            if (!map_subtree_query_path(authored_parent, ancestor, target_root, &mapped_parent)) {
              continue;
            }
            const ArcScope arc("children", *this, ancestor, authored_parent, *target_stage, target_root);
            if (!arc) {
              continue;
            }
            for (const Prim& child : target_stage->GetChildren(mapped_parent)) {
              freeusd::sdf::Path mapped_back;
              if (map_subtree_query_path(child.GetPath(), mapped_parent, authored_parent, &mapped_back)) {
                add_child(map_authored_to_composed_path(compose_, mapped_back));
              }
            }
          }
        };
        pull_reference_children(layer->ListPrimReferences(ancestor));
        pull_reference_children(layer->ListPrimPayloads(ancestor));
        const auto pull_internal_children = [&](const std::vector<freeusd::sdf::Path>& targets) {
          for (const freeusd::sdf::Path& target_root : targets) {
            if (!map_subtree_query_path(authored_parent, ancestor, target_root, &mapped_parent)) {
              continue;
            }
            const ArcScope arc("children", *this, ancestor, authored_parent, *this, target_root);
            if (!arc) {
              continue;
            }
            for (const Prim& child : GetChildren(map_authored_to_composed_path(compose_, mapped_parent))) {
              freeusd::sdf::Path mapped_back;
              if (map_subtree_query_path(map_composed_to_authored_path(compose_, child.GetPath()), mapped_parent, ancestor, &mapped_back)) {
                add_child(map_authored_to_composed_path(compose_, mapped_back));
              }
            }
          }
        };
        pull_internal_children(layer->ListPrimInherits(ancestor));
        pull_internal_children(layer->ListPrimSpecializes(ancestor));
      }
    }
  }
  out.reserve(unique.size());
  for (const auto& e : unique) {
    out.emplace_back(weak_from_this(), e.second);
  }
  std::sort(out.begin(), out.end(), [](const Prim& a, const Prim& b) {
    return a.GetPath().GetString() < b.GetPath().GetString();
  });
  return out;
}

void Stage::SetResolver(std::unique_ptr<freeusd::ar::Resolver> resolver) {
  if (resolver) {
    resolver_ = std::move(resolver);
  }
}

}  // namespace freeusd::usd

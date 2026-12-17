#pragma once
/* SPDX-License-Identifier: MIT */

// Spec-driven composition engine (clean-room; AOUSD Core Specification 1.0 chapters 10 to 12).
//
// Layers are held in the format-neutral document model shared by the USDA, USDC and USDZ
// readers (freeusd::usdc::CrateDocument). A ComposedStage builds layer stacks, computes a prim
// index (strength-ordered opinions) for every prim, populates the prim hierarchy, and resolves
// metadata, attribute values (with time offsets and interpolation), relationship targets and
// connections.
//
// This engine is new and runs beside the older freeusd::usd::Stage; see
// docs/composition-engine.md for its status.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "freeusd/compose/variableExpression.hpp"
#include "freeusd/export.hpp"
#include "freeusd/usdc/reader.hpp"

namespace freeusd::compose {

using LayerData = freeusd::usdc::CrateDocument;
using freeusd::usdc::Value;

/// One opened layer and an index of its specs by path.
class FREEUSD_API Layer {
 public:
  Layer(std::string identifier, LayerData data);

  const std::string& Identifier() const noexcept { return identifier_; }
  const LayerData& Data() const noexcept { return data_; }
  const freeusd::usdc::Spec* FindSpec(const std::string& path) const noexcept;
  const Value* FindField(const std::string& path, const std::string& field) const noexcept;

 private:
  std::string identifier_;
  LayerData data_;
  std::unordered_map<std::string, std::size_t> index_;
};

/// Opens layers by asset path and caches them. Relative asset paths are anchored at the
/// directory of the layer that names them. In-memory layers can be registered by identifier.
class FREEUSD_API LayerCache {
 public:
  /// Register an in-memory layer under \p identifier (used before any file lookup).
  void Add(const std::string& identifier, LayerData data);

  /// Resolve \p asset_path against \p anchor_identifier (may be empty) and open it.
  std::shared_ptr<const Layer> Open(const std::string& asset_path, const std::string& anchor_identifier,
                                    std::string* err = nullptr);

  /// Resolved identifier for an asset path (no file access).
  static std::string Resolve(const std::string& asset_path, const std::string& anchor_identifier);

 private:
  std::map<std::string, std::shared_ptr<const Layer>> layers_;
  std::map<std::string, std::string> failures_;
};

/// Dictionary order used for property names: case-insensitive, digit runs by value, then case.
FREEUSD_API bool DictionaryLess(const std::string& a, const std::string& b);

struct LayerOffset {
  double offset = 0.0;
  double scale = 1.0;

  /// Stage time for a time in the layer.
  double Apply(double layer_time) const noexcept { return layer_time * scale + offset; }
  /// Layer time for a stage time.
  double Invert(double stage_time) const noexcept { return (stage_time - offset) / scale; }
  /// This offset applied after \p inner (inner maps a nested layer into this one).
  LayerOffset Compose(const LayerOffset& inner) const noexcept {
    return LayerOffset{offset + scale * inner.offset, scale * inner.scale};
  }
};

/// Strong-to-weak layers of a layer stack with their effective offsets.
struct LayerStack {
  struct Entry {
    std::shared_ptr<const Layer> layer;
    LayerOffset offset;
  };
  std::string root_identifier;
  /// Identity of the stack: the root layer plus the expression variables it was opened with.
  std::string key;
  /// Composed expressionVariables: the root layer's, overridden by the referencing stack's.
  ExprVariables expression_variables;
  std::vector<Entry> layers;
  /// Relocates authored in the stack: source -> target and target -> source.
  std::map<std::string, std::string> relocates;
  std::map<std::string, std::string> relocates_by_target;
};

enum class ArcType : std::uint8_t { Root, Inherit, Variant, Relocate, Reference, Payload, Specialize };

FREEUSD_API const char* ArcTypeName(ArcType type) noexcept;

/// One node of a prim index: a site (layer stack + path) and how it was reached.
struct PrimIndexNode {
  const LayerStack* stack = nullptr;
  std::string path;
  ArcType arc = ArcType::Root;
  int parent = -1;
  std::vector<int> children;  ///< Strong to weak.
  /// Namespace pairs (source prefix in this node's namespace, target prefix in the parent's).
  std::vector<std::pair<std::string, std::string>> map_to_parent;
  /// Extra pairs used only to carry implied class arcs (e.g. "/" -> "/" for references).
  std::vector<std::pair<std::string, std::string>> class_map_to_parent;
  LayerOffset offset;  ///< Cumulative: this node's layer time to stage time, excluding the stack's own sublayer offsets.
  int namespace_depth = 0;  ///< Path depth of the prim where the arc was authored.
  int sibling_order = 0;    ///< Position within the authored list.
  bool implied = false;
  bool inert = false;       ///< Contributes no opinions (e.g. relocation source in the relocating stack).
  bool culled = false;      ///< Cut off: a cycle found once grafted under its parent.
  bool implies_nothing = false;  ///< Its implied class arc was a cycle; propagate no further.
  bool ancestral = false;   ///< Copied from the parent prim's index.
  /// Specializes arcs live at the root of the index. For a node moved or copied there (and for
  /// an implied specialize), the node it stands for; -1 otherwise.
  int origin = -1;
  /// For an inert specializes placeholder: the copy at the root that took its subtree.
  int propagated_copy = -1;
  /// For a class arc already implied across a layer stack boundary: the implied node.
  int implied_to = -1;
};

struct PrimIndex {
  std::vector<PrimIndexNode> nodes;
  std::vector<int> strength_order;  ///< Node indices, strong to weak.
  std::vector<std::string> errors;
  /// Payload arcs introduced at this namespace level were composed.
  bool payloads_included = true;
  /// Payload arcs are authored at this namespace level (included or not).
  bool has_payload = false;
};

/// An opinion: one spec in one layer, with the node that brought it in.
struct Opinion {
  const Layer* layer = nullptr;
  std::string path;
  int node = 0;
  LayerOffset offset;  ///< Layer time to stage time.
};

/// Payload load rules, as in OpenUSD's UsdStageLoadRules: ``All`` loads a prim and its
/// descendants, ``Only`` the prim but not its descendants, ``None`` neither.
enum class LoadRule { All, Only, None };

struct StageOptions {
  /// Used when \p load_rules is empty: true loads every payload, false none.
  bool load_payloads = true;
  /// Load rules by prim path. The rule at the nearest path at or above a prim applies; a prim
  /// with a loading rule below it is loaded too (as ``Only``). Paths without any rule load.
  std::vector<std::pair<std::string, LoadRule>> load_rules;
  /// Population mask: when not empty, only prims at, above or below these paths are populated.
  std::vector<std::string> population_mask;
  /// Variant selections used when no opinion selects one: set name -> ordered fallbacks.
  std::map<std::string, std::vector<std::string>> variant_fallbacks;
};

class ComposedStage;

/// The effective load rule for \p path under \p options.
FREEUSD_API LoadRule EffectiveLoadRule(const StageOptions& options, const std::string& path);

/// Parse load rules written as "/A:all,/A/B:none,/C:only" (comma or newline separated) into
/// \p options->load_rules, and a mask written as "/A,/B" into \p options->population_mask.
/// Either text may be empty. Returns false with \p err set on a malformed entry.
FREEUSD_API bool ParseLoadRulesAndMask(const std::string& load_rules, const std::string& mask, StageOptions* options,
                                       std::string* err = nullptr);

/// A composed prim.
struct ComposedPrim {
  std::string path;
  std::string name;
  PrimIndex index;
  std::vector<Opinion> opinions;  ///< Strong to weak.
  std::vector<std::string> children;
  std::vector<std::string> properties;
  bool active = true;
  /// An instance: instanceable with composition arcs. Its children are not populated on the
  /// stage; they live under \ref prototype and are reached through instance proxy paths.
  bool instance = false;
  std::string prototype;  ///< For an instance: its prototype's path ("/__Prototype_N").
  /// For a prim in a prototype: the instance path the prototype was built from ("" otherwise).
  std::string prototype_source;
  /// The prim has a payload arc (directly or through a reference), loaded or not.
  bool has_payload = false;
  /// False when this prim or an ancestor has a payload that the load rules leave unloaded.
  bool loaded = true;
  int parent = -1;
};

class FREEUSD_API ComposedStage {
 public:
  /// Open \p root_path (a .usda, .usdc or .usdz file, or an identifier added to \p cache).
  static std::unique_ptr<ComposedStage> Open(const std::string& root_path, const StageOptions& options = {},
                                             std::string* err = nullptr,
                                             std::shared_ptr<LayerCache> cache = nullptr);

  const LayerStack& RootLayerStack() const noexcept { return *root_stack_; }

  /// All populated prims in depth-first order (the pseudo-root "/" first). Inactive prims are
  /// listed; their descendants are not.
  /// Prototypes follow, each with its descendants.
  const std::vector<ComposedPrim>& Prims() const noexcept { return prims_; }
  /// A populated prim, a prototype prim, or (for a path below an instance) the prototype prim
  /// that the instance proxy at \p path stands for.
  const ComposedPrim* GetPrim(const std::string& path) const noexcept;

  /// Prototype root paths ("/__Prototype_1", ...), in the order they were created.
  const std::vector<std::string>& Prototypes() const noexcept { return prototypes_; }

  /// For a path below an instance (an instance proxy), the same path in the prototype;
  /// otherwise \p path unchanged.
  std::string ProxyToPrototype(const std::string& path) const;

  /// Composition errors found while composing.
  const std::vector<std::string>& Errors() const noexcept { return errors_; }

  // ---- value resolution ----

  /// Strongest opinion for a metadata field of a prim or property path; dictionaries are
  /// merged key by key and list-op fields are composed into an explicit list.
  bool ResolveField(const std::string& path, const std::string& field, Value* out) const;

  /// Resolved specifier of a prim (0 def, 1 over, 2 class).
  int ResolveSpecifier(const std::string& prim_path) const;

  /// Attribute value at the default time.
  bool ResolveDefault(const std::string& attr_path, Value* out) const;

  /// Evaluate variable expressions in an asset-valued \p value resolved for \p attr_path,
  /// using the expression variables of the layer stack that authored the attribute's value.
  /// Expressions that fail evaluate to "". Non-asset values are left unchanged.
  void EvaluateAssetPaths(const std::string& attr_path, Value* value) const;

  /// Attribute value at a stage time (time samples, then defaults, strongest first).
  bool ResolveAtTime(const std::string& attr_path, double time, Value* out) const;

  /// Authored sample times of the strongest opinion with samples, in stage time.
  std::vector<double> ResolveTimeSamples(const std::string& attr_path) const;

  /// Composed relationship targets or attribute connections, mapped to stage namespace.
  std::vector<std::string> ResolveTargets(const std::string& prop_path, const std::string& field) const;

  /// Resolved variant selections of a prim (set -> selection).
  std::map<std::string, std::string> ResolveVariantSelections(const std::string& prim_path) const;

  /// Property spec form at a path ("attribute", "relationship" or empty).
  std::string PropertyKind(const std::string& prop_path) const;

  // ---- schemas (see schemaRegistry.hpp) ----

  /// Composed apiSchemas of a prim ("Name" or "Name:instance"), authored order.
  std::vector<std::string> AppliedApiSchemas(const std::string& prim_path) const;

  /// True when the prim's type name is \p schema or derives from it.
  bool IsA(const std::string& prim_path, const std::string& schema) const;

  /// True when \p api (optionally "Name:instance") is applied, directly or as a built-in API
  /// schema of the prim's type or of another applied schema.
  bool HasAPI(const std::string& prim_path, const std::string& api) const;

  /// Property names: authored ones plus those the prim's schemas define, dictionary-sorted.
  std::vector<std::string> PropertyNames(const std::string& prim_path) const;

  /// Value at a stage time, falling back to the schema's fallback value when nothing is
  /// authored (what OpenUSD's attribute Get returns).
  bool ResolveAtTimeOrFallback(const std::string& attr_path, double time, Value* out) const;

  /// Opinions for any path (prim or property), strong to weak.
  std::vector<Opinion> OpinionsFor(const std::string& path) const;

  /// Map a path authored in a node's namespace to the stage namespace; empty when it maps
  /// outside the arc's scope.
  std::string MapToStage(const ComposedPrim& prim, int node, const std::string& path) const;

  /// Paths at which the prim index needs to be computed are composed lazily; this is the
  /// index for any prim path (populated or not).
  const PrimIndex& IndexFor(const std::string& prim_path) const;

 private:
  ComposedStage() = default;
  struct Impl;
  friend struct Impl;
  std::shared_ptr<LayerCache> cache_;
  StageOptions options_;
  const LayerStack* root_stack_ = nullptr;
  std::vector<ComposedPrim> prims_;
  std::unordered_map<std::string, std::size_t> prim_index_;
  std::vector<std::string> prototypes_;
  std::vector<std::string> errors_;
  std::shared_ptr<Impl> impl_;
};

}  // namespace freeusd::compose

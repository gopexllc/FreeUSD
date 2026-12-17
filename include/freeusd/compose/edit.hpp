#pragma once
/* SPDX-License-Identifier: MIT */

// Authoring: layer edits (LayerEditor, the Sdf level) and a stage with an edit target
// (StageEditor, the Usd level) that writes edits into layers, recomposes, and saves.
//
// Values, metadata and list items are given as USDA text (for example "(1, 2, 3)" for a
// double3, "@./asset.usda@</Prim> (offset = 1)" for a reference), so that every language
// binding can author any value type the USDA grammar can express. Behavior follows OpenUSD
// v26.11 (UsdStage, UsdPrim, UsdAttribute, UsdReferences ...), checked by
// scripts/edit_openusd_conformance.py. See docs/authoring.md.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

/// Where a list edit puts an item (OpenUSD's UsdListPosition).
enum class ListPosition { FrontOfPrepend, BackOfPrepend, FrontOfAppend, BackOfAppend };

/// Parse a USDA value literal of a type, for example ("double3", "(1, 2, 3)").
FREEUSD_API bool ParseUsdaValue(const std::string& type_name, const std::string& literal, Value* out,
                                std::string* err = nullptr);

/// Spec-level edits on one layer document.
class FREEUSD_API LayerEditor {
 public:
  explicit LayerEditor(LayerData* doc);

  freeusd::usdc::Spec* Find(const std::string& path);
  const Value* GetField(const std::string& path, const std::string& field) const;

  /// Create a prim spec (and missing ancestors, as "over") with \p specifier 0 def, 1 over, 2
  /// class. An existing spec is returned unchanged. Paths may hold variant selections
  /// ("/A{set=sel}B").
  freeusd::usdc::Spec* CreatePrimSpec(const std::string& path, int specifier, std::string* err = nullptr);
  /// Create an attribute or relationship spec on an existing prim spec.
  freeusd::usdc::Spec* CreatePropertySpec(const std::string& path, bool relationship, std::string* err = nullptr);
  /// Remove a spec and everything below it, and its name from its parent's child list.
  bool RemoveSpec(const std::string& path);

  void SetField(const std::string& path, const std::string& field, const Value& value);
  void ClearField(const std::string& path, const std::string& field);
  /// Set one time sample of an attribute spec.
  void SetTimeSample(const std::string& path, double time, const Value& value);
  /// Add list items (a Value of the list's item type) to a list op field at \p position. Items
  /// already in that list are moved. When the list op is explicit, items go to its explicit list.
  void AddListItems(const std::string& path, const std::string& field, freeusd::usdc::ValueType list_type, const Value& items,
                    ListPosition position);
  /// Replace a list op field with an explicit list.
  void SetExplicitList(const std::string& path, const std::string& field, freeusd::usdc::ValueType list_type, const Value& items);
  /// Add a variant (and its variant set) to a prim spec; the set name is prepended to
  /// variantSets like OpenUSD's default list position.
  bool AddVariant(const std::string& prim_path, const std::string& set, const std::string& variant,
                  std::string* err = nullptr);

 private:
  freeusd::usdc::Spec* Make(const std::string& path, freeusd::usdc::SpecForm form);
  LayerData* doc_;
};

/// A stage open for editing: a root layer, an edit target in its layer stack, and the composed
/// stage, recomposed after edits.
class FREEUSD_API StageEditor {
 public:
  static std::unique_ptr<StageEditor> Open(const std::string& root_path, std::string* err = nullptr,
                                           const StageOptions& options = {});
  /// A new empty root layer at \p root_path (written by Save).
  static std::unique_ptr<StageEditor> CreateNew(const std::string& root_path, std::string* err = nullptr);

  /// The composed stage after all edits so far.
  const ComposedStage& Stage();
  const std::string& RootIdentifier() const noexcept { return root_; }
  /// Identifiers of the root layer stack, strong to weak.
  std::vector<std::string> LayerStack();

  /// Edit target: a layer of the root layer stack (by identifier as LayerStack() lists it, or
  /// by an asset path that resolves to one).
  bool SetEditTarget(const std::string& layer, std::string* err = nullptr);
  const std::string& EditTarget() const noexcept { return target_; }
  /// Edits to \p prim_path and below go into the variant \p set = \p variant of that prim (an
  /// empty \p prim_path ends the variant context).
  void SetEditVariant(const std::string& prim_path, const std::string& set, const std::string& variant);

  // Prims (UsdStage::DefinePrim, OverridePrim, CreateClassPrim, RemovePrim).
  bool DefinePrim(const std::string& path, const std::string& type_name = "", std::string* err = nullptr);
  bool OverridePrim(const std::string& path, std::string* err = nullptr);
  bool CreateClassPrim(const std::string& path, std::string* err = nullptr);
  bool RemovePrim(const std::string& path, std::string* err = nullptr);

  // Properties.
  bool CreateAttribute(const std::string& attr_path, const std::string& type_name, bool custom = true,
                       bool uniform = false, std::string* err = nullptr);
  /// Set a value (USDA literal) at the default time, or at \p time.
  bool SetAttribute(const std::string& attr_path, const std::string& literal, std::optional<double> time = {},
                    std::string* err = nullptr);
  bool ClearAttribute(const std::string& attr_path, std::string* err = nullptr);
  bool CreateRelationship(const std::string& rel_path, bool custom = true, std::string* err = nullptr);
  /// Explicit targets (relationship) or connections (attribute), as paths.
  bool SetTargets(const std::string& property_path, const std::vector<std::string>& targets,
                  std::string* err = nullptr);
  bool AddTarget(const std::string& property_path, const std::string& target,
                 ListPosition position = ListPosition::BackOfPrepend, std::string* err = nullptr);

  // Metadata (USDA metadata syntax, for example field "kind" with literal "\"component\"").
  bool SetMetadata(const std::string& path, const std::string& field, const std::string& literal,
                   std::string* err = nullptr);
  bool ClearMetadata(const std::string& path, const std::string& field, std::string* err = nullptr);

  // Composition arcs. \p kind is "references", "payload", "inherits" or "specializes"; \p item
  // is one USDA list item, for example "@./a.usda@</B> (offset = 1; scale = 2)" or "</Class>".
  bool AddArc(const std::string& prim_path, const std::string& kind, const std::string& item,
              ListPosition position = ListPosition::BackOfPrepend, std::string* err = nullptr);
  bool ApplyApiSchema(const std::string& prim_path, const std::string& schema, std::string* err = nullptr);
  bool AddVariant(const std::string& prim_path, const std::string& set, const std::string& variant,
                  std::string* err = nullptr);
  bool SetVariantSelection(const std::string& prim_path, const std::string& set, const std::string& variant,
                           std::string* err = nullptr);
  bool AddSublayer(const std::string& asset_path, std::string* err = nullptr);

  /// Write every edited layer to its file (.usda as text, .usdc as crate, .usd in the format it
  /// was read in, text for a new one).
  bool Save(std::string* err = nullptr);

  /// Run one edit command given as words (the freeusd_edit script language, minus open/new):
  ///   target <layer> | variant <prim> <set> <name> | novariant
  ///   define <path> [type] | over <path> | class <path> | remove <path>
  ///   attr <path> <type> <custom 0|1> <uniform 0|1> | set <path> <literal> | setat <path> <time> <literal>
  ///   clear <path> | rel <path> <custom 0|1> | targets <path> [target ...] | addtarget <path> <target> <pos>
  ///   meta <path> <field> <literal> | arc <prim> <kind> <item> <pos> | api <prim> <schema>
  ///   addvariant <prim> <set> <name> | select <prim> <set> <name> | sublayer <asset> | save
  /// <pos> is 0 front of prepend, 1 back of prepend, 2 front of append, 3 back of append.
  /// This is the form every language binding uses.
  bool Apply(const std::vector<std::string>& command, std::string* err = nullptr);
  /// The root layer (or the layer-stack layer \p identifier, a path as for SetEditTarget) as USDA text.
  std::string ExportUsda(const std::string& identifier = "");
  /// Write the edit target layer to another file (format by extension).
  bool Export(const std::string& path, std::string* err = nullptr);

 private:
  bool ComposedCustom(const std::string& prop_path);
  bool IsDefinedChain(const std::string& path);
  bool ComposedDefinition(const std::string& attr_path, std::string* type_name, bool* custom, bool* uniform);
  StageEditor() = default;
  LayerEditor Target();
  std::string Map(const std::string& path) const;  // stage path to edit target path
  bool EnsurePrimSpec(const std::string& path, std::string* err);
  void Touch();

  std::string root_;
  std::string target_;
  StageOptions options_;
  std::string variant_prim_, variant_set_, variant_name_;
  std::map<std::string, LayerData> edited_;
  std::map<std::string, bool> crate_format_;
  std::unique_ptr<ComposedStage> stage_;
  bool dirty_ = true;
};

}  // namespace freeusd::compose

/* SPDX-License-Identifier: MIT */
#pragma once

// Path expressions and collections on a composed stage.
//
// A path expression combines path patterns with set operators:
//
//   ~ complement, juxtaposition (implied union), + union, & intersection, - difference
//
// listed from tightest to loosest binding; parentheses group. A pattern is a prim path whose
// components may be glob patterns (*, ?, [abc], [a-z], [!a]) and may carry one predicate in
// braces; "//" stands for any number of intermediate prims, a trailing "//" also matches
// everything below (properties included), and ".name" matches properties. Relative patterns are
// anchored at the prim that owns the expression. "%/Prim:name" references another collection.
//
// Predicates (OpenUSD's object predicate library): abstract, defined, model, group,
// kind(kinds..., strict=false), specifier(def|over|class...), isa(types..., strict=false),
// hasAPI(apis...), variant(set=glob, ...). Arguments are written {name}, {name:arg} or
// {name(a, b, key=value)}; predicates combine with not, and, or and parentheses.
//
// Collections follow UsdCollectionAPI: "collection:<name>:includes" / ":excludes" relationships
// and ":includeRoot" select prims by the most specific rule (expandPrims,
// expandPrimsAndProperties, explicitOnly); without any of those, ":membershipExpression" decides.

#include <memory>
#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

class FREEUSD_API PathExpression {
 public:
  PathExpression();
  ~PathExpression();
  PathExpression(PathExpression&&) noexcept;
  PathExpression& operator=(PathExpression&&) noexcept;

  /// Parse \p text. Returns false (with a message in \p err) on a syntax error.
  static bool Parse(const std::string& text, PathExpression* out, std::string* err);

  bool Empty() const noexcept;

  /// True when \p path (a prim or property path) matches. Relative patterns are anchored at
  /// \p anchor (a prim path).
  bool Match(const ComposedStage& stage, const std::string& path, const std::string& anchor = "/") const;

  struct Node;

 private:
  std::unique_ptr<Node> root_;
};

/// Stage prims (and, with \p include_properties, their properties) that \p expression matches,
/// visiting the prims OpenUSD's default traversal visits: active, defined and not abstract,
/// instances included but not the prims below them. Sorted.
FREEUSD_API std::vector<std::string> MatchPathExpression(const ComposedStage& stage, const std::string& expression,
                                                         const std::string& anchor, bool include_properties,
                                                         std::string* err = nullptr);

/// The paths a collection includes ("/Prim.collection:name" or "/Prim" plus \p name), the way
/// UsdCollectionAPI::ComputeIncludedPaths reports them with the default traversal. Sorted.
FREEUSD_API std::vector<std::string> ComputeCollectionIncludedPaths(const ComposedStage& stage,
                                                                    const std::string& collection_path,
                                                                    std::string* err = nullptr);

/// True when \p path is a member of the collection at \p collection_path.
FREEUSD_API bool CollectionIncludesPath(const ComposedStage& stage, const std::string& collection_path,
                                        const std::string& path, std::string* err = nullptr);

}  // namespace freeusd::compose

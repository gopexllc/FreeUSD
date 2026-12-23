#pragma once
/* SPDX-License-Identifier: MIT */

// UsdLux light linking and light lists, and UsdPhysics collision groups, on a composed stage
// (freeusd::compose::ComposedStage), with the rules of OpenUSD v26.11. See docs/lights-physics.md.

#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

/// True when \p light_path (a prim with LightAPI) illuminates \p prim_path: membership in its
/// collection:lightLink, which includes everything when left unauthored.
FREEUSD_API bool LightIlluminates(const ComposedStage& stage, const std::string& light_path, const std::string& prim_path);

/// True when \p light_path casts shadows onto \p prim_path (collection:shadowLink).
FREEUSD_API bool LightShadows(const ComposedStage& stage, const std::string& light_path, const std::string& prim_path);

/// How ComputeLightList finds lights.
enum class LightListMode {
  kIgnoreCache,                 ///< Every light and light filter at or below the prim.
  kConsultModelHierarchyCache,  ///< Walk the model hierarchy and use authored lightList caches.
};

/// Lights (prims with LightAPI) and light filters at or below \p prim_path ("/" for the whole
/// stage), sorted. In kConsultModelHierarchyCache mode a prim's lightList targets count when
/// its lightList:cacheBehavior is consumeAndHalt (the walk stops there) or consumeAndContinue,
/// and the walk only descends into model children.
FREEUSD_API std::vector<std::string> ComputeLightList(const ComposedStage& stage, const std::string& prim_path,
                                                      LightListMode mode = LightListMode::kIgnoreCache);

/// Physics collision groups and whether each pair collides (UsdPhysicsCollisionGroupTable).
struct CollisionGroupTable {
  std::vector<std::string> groups;  ///< PhysicsCollisionGroup prims in stage order.
  std::vector<bool> enabled;        ///< groups.size() squared, row-major.
  /// Whether \p a and \p b collide; true when either is not a group.
  bool IsCollisionEnabled(const std::string& a, const std::string& b) const;
};

/// The collision table of every PhysicsCollisionGroup on the stage: a pair does not collide when
/// either group lists the other in physics:filteredGroups (or, with invertFilteredGroups, does not
/// list it). Groups sharing a physics:mergeGroup name act as one group.
FREEUSD_API CollisionGroupTable ComputeCollisionGroupTable(const ComposedStage& stage);

/// Light and shadow links of every light, light lists of every prim in both modes, and the
/// collision table, as JSON (the shape scripts/lux_openusd_conformance.py compares).
FREEUSD_API std::string LuxPhysicsToJson(const ComposedStage& stage);

}  // namespace freeusd::compose

#pragma once
/* SPDX-License-Identifier: MIT */

// UsdShade material binding resolution on a composed stage (freeusd::compose::ComposedStage):
// direct and collection-based bindings, material purposes and binding strength
// (bindMaterialAs), with the rules of OpenUSD v26.11. See docs/material-binding.md.

#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

/// The binding that decides a prim's material.
struct BoundMaterial {
  std::string material;  ///< Material prim path; empty when the winning binding targets no Material.
  std::string binding;   ///< The winning binding relationship ("/A.material:binding:collection:c").
};

/// The material bound to \p prim_path for \p purpose ("allPurpose" or "", "full", "preview", or
/// any other purpose name). Returns false when no binding applies.
FREEUSD_API bool ComputeBoundMaterial(const ComposedStage& stage, const std::string& prim_path,
                                      const std::string& purpose, BoundMaterial* out);

/// Bound material and binding of every prim for each purpose, as JSON:
/// {"prims":[{"path":...,"bindings":{"<purpose>":{"material":...,"binding":...}|null}}]}.
FREEUSD_API std::string MaterialBindingsToJson(const ComposedStage& stage, const std::vector<std::string>& purposes);

}  // namespace freeusd::compose

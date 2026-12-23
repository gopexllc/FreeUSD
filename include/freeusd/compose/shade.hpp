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

// ---- Shading networks (UsdShadeConnectableAPI, UsdShadeMaterial terminals, UsdShadeCoordSysAPI) ----

/// The attributes that produce the value of a shading input or output (\p attr_path, such as
/// "/Mat/Shader.inputs:diffuseColor"): connections are followed through node graph and material
/// interface inputs and outputs to shader outputs, or to an interface input that holds a value.
/// With \p shader_outputs_only only shader outputs are returned.
FREEUSD_API std::vector<std::string> ComputeValueProducingAttributes(const ComposedStage& stage,
                                                                     const std::string& attr_path,
                                                                     bool shader_outputs_only = false);

/// The shader output that drives a material terminal.
struct MaterialSource {
  std::string shader;       ///< Shader prim path.
  std::string output_name;  ///< Output base name ("surface" for "outputs:surface").
};

/// The source of a Material's \p terminal ("surface", "displacement" or "volume") for
/// \p render_context ("" for the universal one): outputs:<context>:<terminal> when it leads to a
/// shader output, else outputs:<terminal>. False when neither does.
FREEUSD_API bool ComputeMaterialSource(const ComposedStage& stage, const std::string& material_path,
                                       const std::string& terminal, const std::string& render_context,
                                       MaterialSource* out);

/// One coordinate system binding found on a prim or an ancestor.
struct CoordSysBinding {
  std::string name;     ///< As OpenUSD reports it: "<name>:binding".
  std::string binding;  ///< The relationship ("/A.coordSys:uv:binding").
  std::string target;   ///< Its first target; empty when it has none.
};

/// Coordinate system bindings that apply to \p prim_path: its own, then its ancestors' for names
/// it does not bind itself.
FREEUSD_API std::vector<CoordSysBinding> ComputeCoordSysBindings(const ComposedStage& stage,
                                                                 const std::string& prim_path);

/// Value-producing attributes of every shader / node graph / material input and output,
/// material terminal sources for \p render_contexts, and coordinate system bindings, as JSON
/// (the shape scripts/shadenet_openusd_conformance.py compares).
FREEUSD_API std::string ShadeNetworkToJson(const ComposedStage& stage, const std::vector<std::string>& render_contexts);

/// Bound material and binding of every prim for each purpose, as JSON:
/// {"prims":[{"path":...,"bindings":{"<purpose>":{"material":...,"binding":...}|null}}]}.
FREEUSD_API std::string MaterialBindingsToJson(const ComposedStage& stage, const std::vector<std::string>& purposes);

}  // namespace freeusd::compose

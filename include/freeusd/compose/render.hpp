#pragma once
/* SPDX-License-Identifier: MIT */
// UsdRender settings on a composed stage (freeusd::compose::ComposedStage): the render spec that
// a RenderSettings prim asks for, with its products and render vars, following the documented
// rules of OpenUSD v26.11 (UsdRenderComputeSpec). See docs/render-settings.md.

#include <string>
#include <utility>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"

namespace freeusd::compose {

/// One extra setting found on a render prim: the full property name and its value.
using RenderNamespacedSettings = std::vector<std::pair<std::string, freeusd::usdc::Value>>;

struct RenderSpecProduct {
  std::string render_product_path;
  std::string type;   ///< productType, e.g. "raster".
  std::string name;   ///< productName.
  std::string camera_path;
  bool disable_motion_blur = false;   ///< disableMotionBlur, or the deprecated instantaneousShutter.
  bool disable_depth_of_field = false;
  int resolution[2] = {0, 0};
  float pixel_aspect_ratio = 1.0f;    ///< After aspectRatioConformPolicy.
  std::string aspect_ratio_conform_policy;
  float aperture_size[2] = {0.0f, 0.0f};  ///< Camera aperture after the conform policy; 0 without a camera.
  float data_window_ndc[4] = {0.0f, 0.0f, 1.0f, 1.0f};  ///< xmin, ymin, xmax, ymax.
  std::vector<std::size_t> render_var_indices;  ///< Into RenderSpec::render_vars.
  RenderNamespacedSettings namespaced_settings;
};

struct RenderSpecVar {
  std::string render_var_path;
  std::string data_type;
  std::string source_name;
  std::string source_type;
  RenderNamespacedSettings namespaced_settings;
};

struct RenderSpec {
  std::vector<RenderSpecProduct> products;
  std::vector<RenderSpecVar> render_vars;  ///< Each var once, in the order products first use it.
  std::vector<std::string> included_purposes;
  std::vector<std::string> material_binding_purposes;
  RenderNamespacedSettings namespaced_settings;
};

/// The renderSettingsPrimPath layer metadata of the root layer, or "" when unset.
FREEUSD_API std::string StageRenderSettingsPath(const ComposedStage& stage);

/// The spec of the RenderSettings prim at \p settings_path. Products come from the settings'
/// products relationship (targets that are RenderProduct prims), and each takes a settings
/// attribute (resolution, pixelAspectRatio, aspectRatioConformPolicy, dataWindowNDC,
/// disableMotionBlur, disableDepthOfField, camera) from itself when it authors one, and from the
/// settings otherwise. \p namespaces selects the extra settings: authored attributes in those
/// namespaces, or, when empty, every namespaced attribute the prim's schema does not define.
FREEUSD_API RenderSpec ComputeRenderSpec(const ComposedStage& stage, const std::string& settings_path,
                                         const std::vector<std::string>& namespaces = {});

/// The RenderSettings prims on the stage, in stage order.
FREEUSD_API std::vector<std::string> ListRenderSettings(const ComposedStage& stage);

/// {"stageSettings": path, "specs": {settings path: spec}} for every RenderSettings prim (the
/// shape scripts/render_openusd_conformance.py compares).
FREEUSD_API std::string RenderSettingsToJson(const ComposedStage& stage, const std::vector<std::string>& namespaces = {});

}  // namespace freeusd::compose

# Render settings (usdRender)

`freeusd/compose/render.hpp` computes what a `RenderSettings` prim asks a renderer to produce,
on a composed stage (`freeusd::compose::ComposedStage`). It follows the behavior OpenUSD v26.11
documents for `UsdRenderComputeSpec` and the `usdRender` schemas.

## API

- `StageRenderSettingsPath(stage)`: the root layer's `renderSettingsPrimPath` metadata.
- `ListRenderSettings(stage)`: the active, defined `RenderSettings` prims in stage order.
- `ComputeRenderSpec(stage, settings_path, namespaces)`: the spec (below).
- `RenderSettingsToJson(stage, namespaces)`: every spec as JSON, also exposed as
  `freeusd_composed_stage_render_settings_json_utf8` (C), `ComposedStage.render_settings_json`
  (Python), `RenderSettingsJSON` (Go), `render_settings_json` (Rust) and `renderSettingsJson` (D),
  and as `freeusd_composedump --render ns1,ns2` (`-` for no namespaces).

## Rules

- **Products** come from the settings' `products` relationship, in target order. A target that
  isn't an active, defined `RenderProduct` is skipped.
- **Settings shared with products** are `camera`, `resolution`, `pixelAspectRatio`,
  `aspectRatioConformPolicy`, `dataWindowNDC`, `disableMotionBlur` and `disableDepthOfField`.
  A product uses its own value when it authors one (a value opinion, or targets for `camera`).
  Otherwise it uses the settings' value, or the schema fallback. The deprecated
  `instantaneousShutter` also turns on `disableMotionBlur`.
- **Render vars** come from each product's `orderedVars` relationship. A target that isn't an
  active, defined `RenderVar` is skipped. Each var is listed once in the spec, in the order
  products first use it, and products refer to vars by index.
- **Aperture and pixel aspect ratio.** When the product's camera is a `Camera`, its
  `horizontalAperture` and `verticalAperture` are conformed to the image aspect ratio
  (`resolution` x `pixelAspectRatio`):
  - `expandAperture` (the fallback) grows the aperture, and `cropAperture` shrinks it.
  - `adjustApertureWidth` and `adjustApertureHeight` change only that side.
  - `adjustPixelAspectRatio` keeps the aperture and sets the pixel aspect ratio to cover it.

  Without a camera, `apertureSize` stays (0, 0).
- **Extra settings** (`namespacedSettings`) are read on the settings, each product and each var,
  keyed by full attribute name. With namespaces given (for example `ri`), they are the authored
  attributes in those namespaces. With none given, they are every authored namespaced attribute
  that the prim's schema doesn't define. Relationships aren't included.
- Values are read at the default time.

## Checks

`scripts/render_openusd_conformance.py` generates random scenes. Settings, products and vars are
split over a root layer, a sublayer and a referenced asset. The scenes include:

- overriding and fallback attributes
- list-op edits to `products` and `orderedVars`
- cameras with and without apertures, targets of the wrong type, and inactive prims
- `renderSettingsPrimPath`

On the OpenUSD side, the spec is built with `pxr.UsdRender` from the rules above, because OpenUSD's
Python API doesn't expose `UsdRenderComputeSpec`. So the check covers every composed value,
fallback, authored-ness test and target, while the aspect-ratio arithmetic is the documented one
on both sides. The result is 500 of 500 seeds matching.

## Not yet done

- `RenderPass` (`passType`, `renderSource`, `inputPasses`, and its render and camera visibility
  collections) has no helper yet; its collections can already be evaluated with
  [collections.md](collections.md).
- Node-graph outputs as extra settings, which OpenUSD special-cases, are not handled.

// SPDX-License-Identifier: MIT
// UsdRender settings: the render spec of a RenderSettings prim. Follows the documented behavior
// of OpenUSD v26.11's UsdRenderComputeSpec; value resolution and targets are checked as a black
// box against OpenUSD (scripts/render_openusd_conformance.py). See docs/render-settings.md.

#include "freeusd/compose/render.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "freeusd/compose/json.hpp"
#include "freeusd/compose/schemaRegistry.hpp"

namespace freeusd::compose {
namespace {

using freeusd::usdc::Value;

std::string Parent(const std::string& path) {
  const std::size_t s = path.rfind('/');
  return s == 0 ? "/" : path.substr(0, s);
}

std::string TypeName(const ComposedStage& s, const std::string& p) {
  Value v;
  return s.ResolveField(p, "typeName", &v) && !v.strings.empty() ? v.strings[0] : std::string();
}

bool Traversable(const ComposedStage& s, const std::string& p) {
  for (std::string q = p; q != "/"; q = Parent(q)) {
    if (!s.GetPrim(q)) return false;
    Value v;
    if (s.ResolveField(q, "active", &v) && !v.ints.empty() && v.ints[0] == 0) return false;
    if (s.ResolveSpecifier(q) != 0) return false;  // def only
  }
  return true;
}

bool IsA(const ComposedStage& s, const std::string& p, const char* schema) {
  return s.GetPrim(p) && Traversable(s, p) && s.IsA(p, schema);
}

// The value OpenUSD reads at the default time: the strongest authored default, else the schema
// fallback.
bool Get(const ComposedStage& s, const std::string& prim, const std::string& name, Value* out) {
  const std::string path = prim + "." + name;
  for (const auto& op : s.OpinionsFor(path)) {
    if (op.layer->FindField(op.path, "default")) return s.ResolveDefault(path, out);
  }
  for (const auto& d : SchemaRegistry::Get().PrimDefinition(TypeName(s, prim), s.AppliedApiSchemas(prim))) {
    if (d.name == name && d.fallback) {
      *out = *d.fallback;
      return true;
    }
  }
  return false;
}

bool HasAuthoredValue(const ComposedStage& s, const std::string& prim, const std::string& name) {
  const std::string path = prim + "." + name;
  Value v;
  return s.ResolveDefault(path, &v) || !s.ResolveTimeSamples(path).empty();
}

bool HasAuthoredTargets(const ComposedStage& s, const std::string& prim, const std::string& name) {
  for (const auto& op : s.OpinionsFor(prim + "." + name)) {
    if (op.layer->FindField(op.path, "targetPaths")) return true;
  }
  return false;
}

std::string Token(const ComposedStage& s, const std::string& prim, const std::string& name) {
  Value v;
  return Get(s, prim, name, &v) && !v.strings.empty() ? v.strings[0] : std::string();
}

std::vector<std::string> Tokens(const ComposedStage& s, const std::string& prim, const std::string& name) {
  Value v;
  return Get(s, prim, name, &v) ? v.strings : std::vector<std::string>{};
}

bool Bool(const ComposedStage& s, const std::string& prim, const std::string& name) {
  Value v;
  return Get(s, prim, name, &v) && !v.ints.empty() && v.ints[0] != 0;
}

std::vector<std::string> Targets(const ComposedStage& s, const std::string& prim, const std::string& name) {
  if (s.PropertyKind(prim + "." + name) != "relationship") return {};
  return s.ResolveTargets(prim + "." + name, "targetPaths");
}

RenderNamespacedSettings Namespaced(const ComposedStage& s, const std::string& prim, const std::vector<std::string>& namespaces) {
  std::set<std::string> schema;
  for (const auto& d : SchemaRegistry::Get().PrimDefinition(TypeName(s, prim), s.AppliedApiSchemas(prim))) schema.insert(d.name);
  std::map<std::string, Value> found;
  for (const auto& name : s.PropertyNames(prim)) {
    if (name.find(':') == std::string::npos || s.PropertyKind(prim + "." + name) == "relationship") continue;
    if (namespaces.empty()) {
      if (schema.count(name)) continue;
    } else {
      bool in = false;
      for (const auto& ns : namespaces) in = in || name.compare(0, ns.size() + 1, ns + ":") == 0;
      if (!in) continue;
    }
    Value v;
    if (s.ResolveDefault(prim + "." + name, &v)) found.emplace(name, v);
  }
  return {found.begin(), found.end()};
}

// The settings attributes a product may override (UsdRenderSettingsBase).
struct BaseSettings {
  std::string camera;
  int resolution[2] = {0, 0};
  float pixel_aspect_ratio = 1.0f;
  std::string policy;
  float data_window[4] = {0, 0, 1, 1};
  bool disable_motion_blur = false;
  bool disable_depth_of_field = false;
};

void ReadBase(const ComposedStage& s, const std::string& prim, bool only_authored, BaseSettings* b) {
  auto want = [&](const char* name) { return !only_authored || HasAuthoredValue(s, prim, name); };
  Value v;
  if (!only_authored || HasAuthoredTargets(s, prim, "camera")) {
    const auto t = Targets(s, prim, "camera");
    b->camera = t.empty() ? std::string() : t[0];
  }
  if (want("resolution") && Get(s, prim, "resolution", &v) && v.ints.size() >= 2) {
    b->resolution[0] = static_cast<int>(v.ints[0]);
    b->resolution[1] = static_cast<int>(v.ints[1]);
  }
  if (want("pixelAspectRatio") && Get(s, prim, "pixelAspectRatio", &v) && !v.reals.empty()) {
    b->pixel_aspect_ratio = static_cast<float>(v.reals[0]);
  }
  if (want("aspectRatioConformPolicy")) b->policy = Token(s, prim, "aspectRatioConformPolicy");
  if (want("dataWindowNDC") && Get(s, prim, "dataWindowNDC", &v) && v.reals.size() >= 4) {
    for (int i = 0; i < 4; ++i) b->data_window[i] = static_cast<float>(v.reals[i]);
  }
  // instantaneousShutter is the deprecated spelling of disableMotionBlur.
  if (want("disableMotionBlur") || want("instantaneousShutter")) {
    b->disable_motion_blur = Bool(s, prim, "disableMotionBlur") || Bool(s, prim, "instantaneousShutter");
  }
  if (want("disableDepthOfField")) b->disable_depth_of_field = Bool(s, prim, "disableDepthOfField");
}

void Conform(const ComposedStage& s, RenderSpecProduct* p) {
  if (p->camera_path.empty() || !s.GetPrim(p->camera_path) || !s.IsA(p->camera_path, "Camera")) return;
  Value v;
  double w = Get(s, p->camera_path, "horizontalAperture", &v) && !v.reals.empty() ? v.reals[0] : 0.0;
  double h = Get(s, p->camera_path, "verticalAperture", &v) && !v.reals.empty() ? v.reals[0] : 0.0;
  const double rx = p->resolution[0], ry = p->resolution[1];
  double par = p->pixel_aspect_ratio;
  if (w > 0 && h > 0 && rx > 0 && ry > 0) {
    const double image = rx * par / ry;
    const double aperture = w / h;
    const std::string& policy = p->aspect_ratio_conform_policy;
    if (policy == "adjustApertureWidth") {
      w = h * image;
    } else if (policy == "adjustApertureHeight") {
      h = w / image;
    } else if (policy == "adjustPixelAspectRatio") {
      par = aperture * ry / rx;
    } else if (policy == "cropAperture") {
      if (aperture > image) w = h * image; else h = w / image;
    } else {  // expandAperture, the fallback
      if (aperture < image) w = h * image; else h = w / image;
    }
  }
  p->aperture_size[0] = static_cast<float>(w);
  p->aperture_size[1] = static_cast<float>(h);
  p->pixel_aspect_ratio = static_cast<float>(par);
}

std::string Q(const std::string& s) {
  Value v;
  v.type = freeusd::usdc::ValueType::String;
  v.strings = {s};
  return ValueToJson(v);
}

std::string List(const std::vector<std::string>& v) {
  std::string o = "[";
  for (std::size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + Q(v[i]);
  return o + "]";
}

std::string Num(double d) {
  Value v;
  v.type = freeusd::usdc::ValueType::Double;
  v.reals = {d};
  return ValueToJson(v);
}

std::string Dict(const RenderNamespacedSettings& d) {
  std::string o = "{";
  for (std::size_t i = 0; i < d.size(); ++i) o += (i ? "," : "") + Q(d[i].first) + ":" + ValueToJson(d[i].second);
  return o + "}";
}

}  // namespace

std::string StageRenderSettingsPath(const ComposedStage& stage) {
  Value v;
  return stage.ResolveField("/", "renderSettingsPrimPath", &v) && !v.strings.empty() ? v.strings[0] : std::string();
}

RenderSpec ComputeRenderSpec(const ComposedStage& stage, const std::string& settings_path, const std::vector<std::string>& namespaces) {
  RenderSpec spec;
  if (!IsA(stage, settings_path, "RenderSettings")) return spec;
  BaseSettings base;
  ReadBase(stage, settings_path, false, &base);
  spec.included_purposes = Tokens(stage, settings_path, "includedPurposes");
  spec.material_binding_purposes = Tokens(stage, settings_path, "materialBindingPurposes");
  spec.namespaced_settings = Namespaced(stage, settings_path, namespaces);
  std::map<std::string, std::size_t> var_index;
  for (const auto& product : Targets(stage, settings_path, "products")) {
    if (!IsA(stage, product, "RenderProduct")) continue;
    BaseSettings b = base;
    ReadBase(stage, product, true, &b);
    RenderSpecProduct p;
    p.render_product_path = product;
    p.type = Token(stage, product, "productType");
    p.name = Token(stage, product, "productName");
    p.camera_path = b.camera;
    p.disable_motion_blur = b.disable_motion_blur;
    p.disable_depth_of_field = b.disable_depth_of_field;
    p.resolution[0] = b.resolution[0];
    p.resolution[1] = b.resolution[1];
    p.pixel_aspect_ratio = b.pixel_aspect_ratio;
    p.aspect_ratio_conform_policy = b.policy;
    std::copy(b.data_window, b.data_window + 4, p.data_window_ndc);
    Conform(stage, &p);
    for (const auto& var : Targets(stage, product, "orderedVars")) {
      if (!IsA(stage, var, "RenderVar")) continue;
      auto it = var_index.find(var);
      if (it == var_index.end()) {
        RenderSpecVar rv;
        rv.render_var_path = var;
        rv.data_type = Token(stage, var, "dataType");
        Value v;
        rv.source_name = Get(stage, var, "sourceName", &v) && !v.strings.empty() ? v.strings[0] : std::string();
        rv.source_type = Token(stage, var, "sourceType");
        rv.namespaced_settings = Namespaced(stage, var, namespaces);
        it = var_index.emplace(var, spec.render_vars.size()).first;
        spec.render_vars.push_back(std::move(rv));
      }
      p.render_var_indices.push_back(it->second);
    }
    p.namespaced_settings = Namespaced(stage, product, namespaces);
    spec.products.push_back(std::move(p));
  }
  return spec;
}

std::vector<std::string> ListRenderSettings(const ComposedStage& stage) {
  std::vector<std::string> out;
  for (const auto& p : stage.Prims()) {
    if (p.path == "/" || p.path.compare(0, 12, "/__Prototype") == 0) continue;
    if (IsA(stage, p.path, "RenderSettings")) out.push_back(p.path);
  }
  return out;
}

std::string RenderSettingsToJson(const ComposedStage& stage, const std::vector<std::string>& namespaces) {
  std::string specs;
  for (const auto& path : ListRenderSettings(stage)) {
    const RenderSpec s = ComputeRenderSpec(stage, path, namespaces);
    std::string products, vars;
    for (const auto& p : s.products) {
      std::string idx = "[";
      for (std::size_t i = 0; i < p.render_var_indices.size(); ++i) idx += (i ? "," : "") + std::to_string(p.render_var_indices[i]);
      products += std::string(products.empty() ? "" : ",") + "{\"path\":" + Q(p.render_product_path) + ",\"type\":" + Q(p.type) +
                  ",\"name\":" + Q(p.name) + ",\"camera\":" + Q(p.camera_path) +
                  ",\"disableMotionBlur\":" + (p.disable_motion_blur ? "true" : "false") +
                  ",\"disableDepthOfField\":" + (p.disable_depth_of_field ? "true" : "false") + ",\"resolution\":[" +
                  std::to_string(p.resolution[0]) + "," + std::to_string(p.resolution[1]) + "],\"pixelAspectRatio\":" +
                  Num(p.pixel_aspect_ratio) + ",\"aspectRatioConformPolicy\":" + Q(p.aspect_ratio_conform_policy) +
                  ",\"apertureSize\":[" + Num(p.aperture_size[0]) + "," + Num(p.aperture_size[1]) + "],\"dataWindowNDC\":[" +
                  Num(p.data_window_ndc[0]) + "," + Num(p.data_window_ndc[1]) + "," + Num(p.data_window_ndc[2]) + "," +
                  Num(p.data_window_ndc[3]) + "],\"renderVarIndices\":" + idx + "],\"namespacedSettings\":" +
                  Dict(p.namespaced_settings) + "}";
    }
    for (const auto& v : s.render_vars) {
      vars += std::string(vars.empty() ? "" : ",") + "{\"path\":" + Q(v.render_var_path) + ",\"dataType\":" + Q(v.data_type) +
              ",\"sourceName\":" + Q(v.source_name) + ",\"sourceType\":" + Q(v.source_type) +
              ",\"namespacedSettings\":" + Dict(v.namespaced_settings) + "}";
    }
    specs += std::string(specs.empty() ? "" : ",\n") + Q(path) + ":{\"includedPurposes\":" + List(s.included_purposes) +
             ",\"materialBindingPurposes\":" + List(s.material_binding_purposes) +
             ",\"namespacedSettings\":" + Dict(s.namespaced_settings) + ",\"products\":[" + products +
             "],\"renderVars\":[" + vars + "]}";
  }
  return "{\"stageSettings\":" + Q(StageRenderSettingsPath(stage)) + ",\n\"specs\":{" + specs + "}}";
}

}  // namespace freeusd::compose

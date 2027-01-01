#include <pybind11/functional.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <cstdint>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>

#include "freeusd/usdc/spline.hpp"
#include "freeusd/ar/defaultResolver.hpp"
#include "freeusd/ar/packageUtils.hpp"
#include "freeusd/compose/geom.hpp"
#include "freeusd/compose/shade.hpp"
#include "freeusd/compose/lux.hpp"
#include "freeusd/compose/render.hpp"
#include "freeusd/compose/skel.hpp"
#include "freeusd/compose/collection.hpp"
#include "freeusd/ar/resolvedPath.hpp"
#include "freeusd/gf/bbox3d.hpp"
#include "freeusd/gf/matrix4d.hpp"
#include "freeusd/gf/quatd.hpp"
#include "freeusd/gf/quatf.hpp"
#include "freeusd/gf/range1d.hpp"
#include "freeusd/gf/vec3d.hpp"
#include "freeusd/gf/vec3f.hpp"
#include "freeusd/io/usda.hpp"
#include "freeusd/pcp/compose.hpp"
#include "freeusd/pcp/layerStack.hpp"
#include "freeusd/plug/registry.hpp"
#include "freeusd/sdf/assetPath.hpp"
#include "freeusd/sdf/layer.hpp"
#include "freeusd/sdf/layerOffset.hpp"
#include "freeusd/sdf/path.hpp"
#include "freeusd/sdf/primReference.hpp"
#include "freeusd/sdf/tokens.hpp"
#include "freeusd/tf/token.hpp"
#include "freeusd/trace/collector.hpp"
#include <cstdio>

#include "freeusd/compose/edit.hpp"
#include "freeusd/compose/json.hpp"
#include "freeusd/compose/schemaRegistry.hpp"
#include "freeusd/compose/stage.hpp"
#include "freeusd/compose/variableExpression.hpp"
#include "freeusd/usd/crateFile.hpp"
#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/writer.hpp"
#include "freeusd/usd/editTarget.hpp"
#include "freeusd/usd/kindTokens.hpp"
#include "freeusd/usd/schemaDataTokens.hpp"
#include "freeusd/usd/tokens.hpp"
#include "freeusd/usd/stage.hpp"
#include "freeusd/usd/timeCode.hpp"
#include "freeusd/usdUtils/engineScene.hpp"
#include "freeusd/usdUtils/pipeline.hpp"
#include "freeusd/usdGeom/boundable.hpp"
#include "freeusd/usdGeom/imageable.hpp"
#include "freeusd/usdGeom/mesh.hpp"
#include "freeusd/usdGeom/tokens.hpp"
#include "freeusd/usdGeom/xformable.hpp"
#include "freeusd/usdSkel/gltfMapping.hpp"
#include "freeusd/usdSkel/skelAnimation.hpp"
#include "freeusd/usdSkel/blendShape.hpp"
#include "freeusd/usdSkel/morphTargets.hpp"
#include "freeusd/usdSkel/skelBinding.hpp"
#include "freeusd/usdSkel/skelBlendShapes.hpp"
#include "freeusd/usdSkel/skelRoot.hpp"
#include "freeusd/usdSkel/skinning.hpp"
#include "freeusd/usdSkel/skeleton.hpp"
#include "freeusd/usdHydra/tokens.hpp"
#include "freeusd/usdLux/distantLight.hpp"
#include "freeusd/usdLux/cylinderLight.hpp"
#include "freeusd/usdLux/diskLight.hpp"
#include "freeusd/usdLux/domeLight.hpp"
#include "freeusd/usdLux/rectLight.hpp"
#include "freeusd/usdLux/sphereLight.hpp"
#include "freeusd/usdLux/tokens.hpp"
#include "freeusd/usdPhysics/physicsScene.hpp"
#include "freeusd/usdPhysics/collisionAPI.hpp"
#include "freeusd/usdPhysics/fixedJoint.hpp"
#include "freeusd/usdPhysics/massAPI.hpp"
#include "freeusd/usdPhysics/rigidBodyAPI.hpp"
#include "freeusd/usdMedia/tokens.hpp"
#include "freeusd/usdMtlx/tokens.hpp"
#include "freeusd/usdPhysics/tokens.hpp"
#include "freeusd/usdProc/tokens.hpp"
#include "freeusd/usdRender/tokens.hpp"
#include "freeusd/usdRi/tokens.hpp"
#include "freeusd/usdSemantics/labelsAPI.hpp"
#include "freeusd/usdSemantics/tokens.hpp"
#include "freeusd/usdShade/material.hpp"
#include "freeusd/usdShade/previewSurface.hpp"
#include "freeusd/usdShade/shader.hpp"
#include "freeusd/usdShade/tokens.hpp"
#include "freeusd/usdSkel/tokens.hpp"
#include "freeusd/usdUI/tokens.hpp"
#include "freeusd/usdVol/openVdbAsset.hpp"
#include "freeusd/usdVol/volume.hpp"
#include "freeusd/usdVol/tokens.hpp"
#include "freeusd/version.hpp"
#include "freeusd/vt/value.hpp"
#include "freeusd/work/dispatcher.hpp"

namespace py = pybind11;

/// Composed attribute reads at \p time (shared by `Stage.read_field_*` and `Prim.read_field_*`).
namespace freeusd_py_composed_read {

bool read_field_value(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                      double time, freeusd::vt::Value* out) {
  return out && st.ReadFieldAtEvaluatedTime(p, t, time, out);
}

bool value_to_float(const freeusd::vt::Value& v, float* out) {
  if (!out) {
    return false;
  }
  if (v.GetFloat(out)) {
    return true;
  }
  double d = 0.0;
  if (v.GetDouble(&d)) {
    *out = static_cast<float>(d);
    return true;
  }
  std::int32_t i32 = 0;
  if (v.GetInt32(&i32)) {
    *out = static_cast<float>(i32);
    return true;
  }
  std::int64_t i64 = 0;
  if (v.GetInt64(&i64)) {
    *out = static_cast<float>(i64);
    return true;
  }
  bool b = false;
  if (v.GetBool(&b)) {
    *out = b ? 1.0F : 0.0F;
    return true;
  }
  return false;
}

bool value_to_int64(const freeusd::vt::Value& v, std::int64_t* out) {
  if (!out) {
    return false;
  }
  bool b = false;
  if (v.GetBool(&b)) {
    *out = b ? 1 : 0;
    return true;
  }
  std::int32_t i32 = 0;
  if (v.GetInt32(&i32)) {
    *out = i32;
    return true;
  }
  if (v.GetInt64(out)) {
    return true;
  }
  float f = 0.0F;
  if (v.GetFloat(&f)) {
    *out = static_cast<std::int64_t>(f);
    return true;
  }
  double d = 0.0;
  if (v.GetDouble(&d)) {
    *out = static_cast<std::int64_t>(d);
    return true;
  }
  return false;
}

bool value_to_string(const freeusd::vt::Value& v, std::string* out) {
  if (!out) {
    return false;
  }
  if (v.GetString(out)) {
    return true;
  }
  freeusd::tf::Token tok;
  if (v.GetToken(&tok)) {
    *out = tok.GetText();
    return true;
  }
  return false;
}

bool value_to_vec3f(const freeusd::vt::Value& v, freeusd::gf::Vec3f* out) {
  if (!out) {
    return false;
  }
  if (v.GetVec3f(out)) {
    return true;
  }
  freeusd::gf::Vec3d vd{};
  if (v.GetVec3d(&vd)) {
    out->set(static_cast<float>(vd.x()), static_cast<float>(vd.y()), static_cast<float>(vd.z()));
    return true;
  }
  return false;
}

bool value_to_quatf(const freeusd::vt::Value& v, freeusd::gf::Quatf* out) {
  if (!out) {
    return false;
  }
  if (v.GetQuatf(out)) {
    return true;
  }
  freeusd::gf::Quatd qd{};
  if (v.GetQuatd(&qd)) {
    *out = freeusd::gf::Quatf(static_cast<float>(qd.real), static_cast<float>(qd.i), static_cast<float>(qd.j),
                              static_cast<float>(qd.k));
    return true;
  }
  return false;
}

py::object read_field_at_time(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p,
                              const freeusd::tf::Token& t, double time) {
  freeusd::vt::Value v;
  if (read_field_value(st, p, t, time, &v)) {
    return py::cast(v);
  }
  return py::none();
}

py::object read_field_double(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p,
                              const freeusd::tf::Token& t, double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  double d = 0.0;
  if (v.GetDouble(&d)) {
    return py::cast(d);
  }
  return py::none();
}

py::object read_field_float(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p,
                            const freeusd::tf::Token& t, double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  float f = 0.0F;
  if (value_to_float(v, &f)) {
    return py::cast(f);
  }
  return py::none();
}

py::object read_field_bool(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                           double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  bool b = false;
  if (v.GetBool(&b)) {
    return py::cast(b);
  }
  return py::none();
}

py::object read_field_int64(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  std::int64_t n = 0;
  if (value_to_int64(v, &n)) {
    return py::cast(n);
  }
  return py::none();
}

py::object read_field_string(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                             double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  std::string s;
  if (value_to_string(v, &s)) {
    return py::cast(s);
  }
  return py::none();
}

py::object read_field_vec3d(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::gf::Vec3d vec{};
  if (!v.GetVec3d(&vec)) {
    return py::none();
  }
  return py::make_tuple(vec.x(), vec.y(), vec.z());
}

py::object read_field_vec3f(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::gf::Vec3f vf{};
  if (value_to_vec3f(v, &vf)) {
    return py::make_tuple(static_cast<double>(vf.x()), static_cast<double>(vf.y()), static_cast<double>(vf.z()));
  }
  return py::none();
}

py::object read_field_matrix4d(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                               double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::gf::Matrix4d m{};
  if (!v.GetMatrix4d(&m)) {
    return py::none();
  }
  return py::cast(m);
}

py::object read_field_quatd(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::gf::Quatd q{};
  if (!v.GetQuatd(&q)) {
    return py::none();
  }
  return py::cast(q);
}

py::object read_field_quatf(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::gf::Quatf q{};
  if (!value_to_quatf(v, &q)) {
    return py::none();
  }
  return py::cast(q);
}

py::object read_field_token(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
                            double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  freeusd::tf::Token tok;
  if (!v.GetToken(&tok)) {
    return py::none();
  }
  return py::cast(tok);
}

py::object read_field_token_array(const freeusd::usd::Stage& st, const freeusd::sdf::Path& p,
                                  const freeusd::tf::Token& t, double time) {
  freeusd::vt::Value v;
  if (!read_field_value(st, p, t, time, &v)) {
    return py::none();
  }
  std::vector<freeusd::tf::Token> elems;
  if (!v.GetTokenArray(&elems)) {
    return py::none();
  }
  py::list lst;
  for (const freeusd::tf::Token& x : elems) {
    lst.append(py::cast(x));
  }
  return lst;
}

}  // namespace freeusd_py_composed_read

PYBIND11_MODULE(_native, m) {
  m.doc() = "FreeUSD native extension: modular OpenUSD-shaped runtime (clean-room).";

  m.def("version_string", [] { return freeusd::version_string(); });
  m.def("version_parts", [] {
    std::uint32_t maj{}, min{}, pat{};
    freeusd::version_parts(maj, min, pat);
    return py::make_tuple(maj, min, pat);
  });

  {
    namespace fc = freeusd::compose;
    auto compose = m.def_submodule("compose");
    compose.doc() = "Spec-driven composition engine (prim indexes, value resolution) and format conversion.";
    compose.def(
        "evaluate_variable_expression_json",
        [](const std::string& expr, const std::string& vars) { return fc::EvaluateVariableExpressionJson(expr, vars); },
        py::arg("expression"), py::arg("variables_usda") = std::string());
    compose.def(
        "evaluate_spline_json",
        [](const std::string& type_name, const std::string& text, const std::vector<double>& times) {
          return freeusd::usdc::EvaluateSplineJson(type_name, text, times);
        },
        py::arg("type_name"), py::arg("spline_usda"), py::arg("times"));
    py::class_<fc::ComposedStage>(compose, "ComposedStage")
        .def_static(
            "open",
            [](const std::string& path, bool load_payloads) {
              fc::StageOptions opt;
              opt.load_payloads = load_payloads;
              std::string err;
              auto s = fc::ComposedStage::Open(path, opt, &err);
              if (!s) throw std::runtime_error(err.empty() ? "cannot open stage" : err);
              return s;
            },
            py::arg("path"), py::arg("load_payloads") = true)
        .def_static(
            "open_with_load_rules",
            [](const std::string& path, const std::vector<std::pair<std::string, std::string>>& rules,
               const std::vector<std::string>& mask) {
              fc::StageOptions opt;
              std::string text, mtext, err;
              for (const auto& [p, r] : rules) text += (text.empty() ? "" : ",") + p + ":" + r;
              for (const auto& m : mask) mtext += (mtext.empty() ? "" : ",") + m;
              if (!fc::ParseLoadRulesAndMask(text, mtext, &opt, &err)) throw py::value_error(err);
              auto s = fc::ComposedStage::Open(path, opt, &err);
              if (!s) throw std::runtime_error(err.empty() ? "cannot open stage" : err);
              return s;
            },
            py::arg("path"), py::arg("load_rules") = std::vector<std::pair<std::string, std::string>>(),
            py::arg("population_mask") = std::vector<std::string>())
        .def(
            "local_transform",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              if (!s.GetPrim(path)) return py::none();
              freeusd::gf::Matrix4d m;
              bool resets = false;
              fc::ComputeLocalTransform(s, path, time, &m, &resets);
              return py::make_tuple(std::vector<double>(m.m.begin(), m.m.end()), resets);
            },
            py::arg("path"), py::arg("time") = 0.0)
        .def(
            "local_to_world",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              if (!s.GetPrim(path)) return py::none();
              const auto m = fc::ComputeLocalToWorldTransform(s, path, time);
              return py::cast(std::vector<double>(m.m.begin(), m.m.end()));
            },
            py::arg("path"), py::arg("time") = 0.0)
        .def(
            "world_bound",
            [](const fc::ComposedStage& s, const std::string& path, double time,
               const std::vector<std::string>& purposes) -> py::object {
              if (!s.GetPrim(path)) throw py::key_error(path);
              const auto b = fc::ComputeWorldBound(s, path, time, purposes).Aligned();
              if (b.IsEmpty()) return py::none();
              return py::make_tuple(py::make_tuple(b.min[0], b.min[1], b.min[2]), py::make_tuple(b.max[0], b.max[1], b.max[2]));
            },
            py::arg("path"), py::arg("time") = 0.0, py::arg("purposes") = std::vector<std::string>{"default"})
        .def(
            "geom_json",
            [](const fc::ComposedStage& s, double time, const std::vector<std::string>& purposes) {
              return fc::GeomToJson(s, time, purposes);
            },
            py::arg("time") = 0.0, py::arg("purposes") = std::vector<std::string>{"default"})
        .def("is_loaded",
             [](const fc::ComposedStage& s, const std::string& path) -> py::object {
               const auto* p = s.GetPrim(path);
               if (!p) return py::none();
               return py::bool_(p->loaded);
             })
        .def("has_payload",
             [](const fc::ComposedStage& s, const std::string& path) -> py::object {
               const auto* p = s.GetPrim(path);
               if (!p) return py::none();
               return py::bool_(p->has_payload);
             })
        .def(
            "to_json",
            [](const fc::ComposedStage& s, bool schema) {
              fc::JsonOptions o;
              o.schema = schema;
              return fc::ToJson(s, o);
            },
            py::arg("schema") = false)
        .def("is_a",
             [](const fc::ComposedStage& s, const std::string& path, const std::string& schema) -> py::object {
               if (!s.GetPrim(path)) return py::none();
               return py::bool_(s.IsA(path, schema));
             })
        .def("has_api",
             [](const fc::ComposedStage& s, const std::string& path, const std::string& api) -> py::object {
               if (!s.GetPrim(path)) return py::none();
               return py::bool_(s.HasAPI(path, api));
             })
        .def("applied_api_schemas", &fc::ComposedStage::AppliedApiSchemas)
        .def("property_names", &fc::ComposedStage::PropertyNames)
        .def("value_or_fallback_json",
             [](const fc::ComposedStage& s, const std::string& attr, double time) -> py::object {
               freeusd::usdc::Value v;
               if (!s.ResolveAtTimeOrFallback(attr, time, &v)) return py::none();
               return py::str(fc::ValueToJson(v));
             })
        .def("collection_paths",
             [](const fc::ComposedStage& s, const std::string& collection) {
               std::string err;
               auto out = fc::ComputeCollectionIncludedPaths(s, collection, &err);
               if (!err.empty()) throw py::value_error(err);
               return out;
             })
        .def("collection_includes",
             [](const fc::ComposedStage& s, const std::string& collection, const std::string& path) {
               std::string err;
               const bool in = fc::CollectionIncludesPath(s, collection, path, &err);
               if (!err.empty()) throw py::value_error(err);
               return in;
             })
        .def(
            "match_path_expression",
            [](const fc::ComposedStage& s, const std::string& expr, const std::string& anchor, bool props) {
              std::string err;
              auto out = fc::MatchPathExpression(s, expr, anchor, props, &err);
              if (!err.empty()) throw py::value_error(err);
              return out;
            },
            py::arg("expression"), py::arg("anchor") = "/", py::arg("include_properties") = false)
        .def(
            "bound_material",
            [](const fc::ComposedStage& s, const std::string& path, const std::string& purpose) -> py::object {
              if (!s.GetPrim(path) || path == "/") throw py::key_error(path);
              fc::BoundMaterial b;
              if (!fc::ComputeBoundMaterial(s, path, purpose, &b)) return py::none();
              return py::make_tuple(b.material.empty() ? py::object(py::none()) : py::object(py::str(b.material)),
                                    b.binding);
            },
            py::arg("prim_path"), py::arg("purpose") = "allPurpose",
            "(material path or None, winning binding relationship), or None when no binding applies.")
        .def(
            "skinned_points",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              std::vector<std::array<double, 3>> pts;
              std::string err;
              if (!fc::ComputeSkinnedPoints(s, path, time, &pts, &err)) return py::none();
              py::list out;
              for (const auto& p : pts) out.append(py::make_tuple(p[0], p[1], p[2]));
              return std::move(out);
            },
            py::arg("prim_path"), py::arg("time") = 0.0,
            "Points after blend shapes and skinning, in the prim's own space; None if not skinned.")
        .def(
            "skinned_normals",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              std::vector<std::array<double, 3>> v;
              if (!fc::ComputeSkinnedNormals(s, path, time, &v)) return py::none();
              py::list out;
              for (const auto& p : v) out.append(py::make_tuple(p[0], p[1], p[2]));
              return std::move(out);
            },
            py::arg("prim_path"), py::arg("time") = 0.0,
            "Skinned normals in the prim's own space (unit length); None if not skinned or no normals.")
        .def(
            "skinned_extent",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              std::array<double, 3> lo, hi;
              if (!fc::ComputeSkinnedExtent(s, path, time, &lo, &hi)) return py::none();
              return py::make_tuple(py::make_tuple(lo[0], lo[1], lo[2]), py::make_tuple(hi[0], hi[1], hi[2]));
            },
            py::arg("prim_path"), py::arg("time") = 0.0, "((min), (max)) of the skinned points; None if not skinned.")
        .def(
            "skinned_transform",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              freeusd::gf::Matrix4d m;
              if (!fc::ComputeSkinnedTransform(s, path, time, &m)) return py::none();
              return py::cast(std::vector<double>(m.m.begin(), m.m.end()));
            },
            py::arg("prim_path"), py::arg("time") = 0.0,
            "Skinned local-to-world (16 numbers) of a rigidly skinned prim; None otherwise.")
        .def("is_skinning_target", [](const fc::ComposedStage& s, const std::string& path) { return fc::IsSkinningTarget(s, path); },
             py::arg("prim_path"))
        .def(
            "skinned_json",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              const std::string j = fc::SkinnedPrimToJson(s, path, time);
              return j.empty() ? py::object(py::none()) : py::object(py::str(j));
            },
            py::arg("prim_path"), py::arg("time") = 0.0)
        .def(
            "skeleton_pose",
            [](const fc::ComposedStage& s, const std::string& path, double time) -> py::object {
              fc::SkeletonPose pose;
              std::string err;
              if (!fc::ComputeSkeletonPose(s, path, time, &pose, &err)) return py::none();
              auto mats = [](const std::vector<freeusd::gf::Matrix4d>& v) {
                py::list l;
                for (const auto& m : v) l.append(std::vector<double>(m.m.begin(), m.m.end()));
                return l;
              };
              py::dict d;
              d["joints"] = pose.joints;
              d["local"] = mats(pose.local);
              d["skel"] = mats(pose.skel);
              d["skinning"] = mats(pose.skinning);
              return std::move(d);
            },
            py::arg("skeleton_path"), py::arg("time") = 0.0)
        .def("skel_json", [](const fc::ComposedStage& s, const std::vector<double>& times) { return fc::SkelToJson(s, times); },
             py::arg("times"))
        .def(
            "value_producing_attributes",
            [](const fc::ComposedStage& s, const std::string& attr, bool outputs_only) {
              return fc::ComputeValueProducingAttributes(s, attr, outputs_only);
            },
            py::arg("attr_path"), py::arg("shader_outputs_only") = false,
            "Attributes producing a shading input's or output's value, through node graphs.")
        .def(
            "material_source",
            [](const fc::ComposedStage& s, const std::string& material, const std::string& terminal,
               const std::string& ctx) -> py::object {
              fc::MaterialSource src;
              if (!fc::ComputeMaterialSource(s, material, terminal, ctx, &src)) return py::none();
              return py::make_tuple(src.shader, src.output_name);
            },
            py::arg("material_path"), py::arg("terminal") = "surface", py::arg("render_context") = "",
            "(shader path, output name) driving a Material terminal, or None.")
        .def(
            "coord_sys_bindings",
            [](const fc::ComposedStage& s, const std::string& prim) {
              py::list out;
              for (const auto& b : fc::ComputeCoordSysBindings(s, prim)) out.append(py::make_tuple(b.name, b.binding, b.target));
              return out;
            },
            py::arg("prim_path"), "[(name, binding relationship, target)] that apply to a prim, own first.")
        .def(
            "shade_network_json",
            [](const fc::ComposedStage& s, const std::vector<std::string>& ctxs) { return fc::ShadeNetworkToJson(s, ctxs); },
            py::arg("render_contexts") = std::vector<std::string>{"", "ri", "mtlx"})
        .def("light_illuminates", &fc::LightIlluminates, py::arg("light_path"), py::arg("prim_path"),
             "Whether the light's lightLink collection includes the prim.")
        .def("light_shadows", &fc::LightShadows, py::arg("light_path"), py::arg("prim_path"),
             "Whether the light's shadowLink collection includes the prim.")
        .def(
            "light_list",
            [](const fc::ComposedStage& s, const std::string& prim, bool consult_cache) {
              return fc::ComputeLightList(s, prim,
                                          consult_cache ? fc::LightListMode::kConsultModelHierarchyCache
                                                        : fc::LightListMode::kIgnoreCache);
            },
            py::arg("prim_path") = "/", py::arg("consult_model_hierarchy_cache") = false,
            "Sorted lights and light filters found from a prim.")
        .def(
            "collision_group_table",
            [](const fc::ComposedStage& s) {
              auto t = fc::ComputeCollisionGroupTable(s);
              std::vector<std::vector<bool>> rows(t.groups.size());
              for (std::size_t i = 0; i < t.groups.size(); ++i)
                for (std::size_t j = 0; j < t.groups.size(); ++j) rows[i].push_back(t.enabled[i * t.groups.size() + j]);
              return py::make_tuple(t.groups, rows);
            },
            "(groups, enabled matrix) for the PhysicsCollisionGroup prims in stage order.")
        .def(
            "is_collision_enabled",
            [](const fc::ComposedStage& s, const std::string& a, const std::string& b) {
              return fc::ComputeCollisionGroupTable(s).IsCollisionEnabled(a, b);
            },
            py::arg("group_a"), py::arg("group_b"))
        .def("lux_physics_json", &fc::LuxPhysicsToJson)
        .def(
            "render_settings_json",
            [](const fc::ComposedStage& s, const std::vector<std::string>& namespaces) {
              return fc::RenderSettingsToJson(s, namespaces);
            },
            py::arg("namespaces") = std::vector<std::string>{},
            "Render spec of every RenderSettings prim as JSON (products, render vars, extra settings).")
        .def("render_settings_path", &fc::StageRenderSettingsPath,
             "The root layer's renderSettingsPrimPath metadata, or an empty string.")
        .def(
            "material_bindings_json",
            [](const fc::ComposedStage& s, const std::vector<std::string>& purposes) {
              return fc::MaterialBindingsToJson(s, purposes);
            },
            py::arg("purposes") = std::vector<std::string>{"allPurpose", "full", "preview"})
        .def("errors", [](const fc::ComposedStage& s) { return s.Errors(); })
        .def("prim_paths",
             [](const fc::ComposedStage& s) {
               std::vector<std::string> out;
               for (const auto& p : s.Prims()) {
                 if (p.path != "/") out.push_back(p.path);
               }
               return out;
             })
        .def("specifier",
             [](const fc::ComposedStage& s, const std::string& path) {
               return s.GetPrim(path) ? s.ResolveSpecifier(path) : -1;
             })
        .def(
            "evaluated_value_at_time_json",
            [](const fc::ComposedStage& s, const std::string& attr, double time) -> py::object {
              freeusd::usdc::Value v;
              if (!s.ResolveAtTime(attr, time, &v)) return py::none();
              s.EvaluateAssetPaths(attr, &v);
              return py::str(fc::ValueToJson(v));
            },
            py::arg("attr_path"), py::arg("time") = 0.0)
        .def("value_at_time_json",
             [](const fc::ComposedStage& s, const std::string& attr, double time) -> py::object {
               freeusd::usdc::Value v;
               if (!s.ResolveAtTime(attr, time, &v)) return py::none();
               return py::str(fc::ValueToJson(v));
             });
    {
      // Stage authoring (docs/authoring.md). Every method maps to one StageEditor::Apply command.
      auto run = [](fc::StageEditor& e, const std::vector<std::string>& words) {
        std::string err;
        if (!e.Apply(words, &err)) throw py::value_error(err);
      };
      auto pos = [](const std::string& p) -> std::string {
        if (p == "front_of_prepend") return "0";
        if (p == "back_of_prepend") return "1";
        if (p == "front_of_append") return "2";
        if (p == "back_of_append") return "3";
        throw py::value_error("position must be front_of_prepend, back_of_prepend, front_of_append or back_of_append");
      };
      auto num = [](double t) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.17g", t);
        return std::string(buf);
      };
      py::class_<fc::StageEditor>(compose, "StageEditor")
          .def_static(
              "open",
              [](const std::string& path) {
                std::string err;
                auto e = fc::StageEditor::Open(path, &err);
                if (!e) throw std::runtime_error(err.empty() ? "cannot open stage" : err);
                return e;
              },
              py::arg("path"))
          .def_static(
              "create_new",
              [](const std::string& path) {
                std::string err;
                auto e = fc::StageEditor::CreateNew(path, &err);
                if (!e) throw std::runtime_error(err.empty() ? "cannot create stage" : err);
                return e;
              },
              py::arg("path"))
          .def("apply", run, py::arg("words"))
          .def("set_edit_target", [run](fc::StageEditor& e, const std::string& l) { run(e, {"target", l}); }, py::arg("layer"))
          .def(
              "set_edit_variant",
              [run](fc::StageEditor& e, const std::string& prim, const std::string& set, const std::string& v) {
                if (prim.empty()) run(e, {"novariant"});
                else run(e, {"variant", prim, set, v});
              },
              py::arg("prim_path") = "", py::arg("variant_set") = "", py::arg("variant") = "")
          .def("define_prim", [run](fc::StageEditor& e, const std::string& p, const std::string& t) { run(e, {"define", p, t}); },
               py::arg("path"), py::arg("type_name") = "")
          .def("override_prim", [run](fc::StageEditor& e, const std::string& p) { run(e, {"over", p}); }, py::arg("path"))
          .def("create_class_prim", [run](fc::StageEditor& e, const std::string& p) { run(e, {"class", p}); }, py::arg("path"))
          .def("remove_prim", [run](fc::StageEditor& e, const std::string& p) { run(e, {"remove", p}); }, py::arg("path"))
          .def(
              "create_attribute",
              [run](fc::StageEditor& e, const std::string& p, const std::string& t, bool custom, bool uniform) {
                run(e, {"attr", p, t, custom ? "1" : "0", uniform ? "1" : "0"});
              },
              py::arg("path"), py::arg("type_name"), py::arg("custom") = true, py::arg("uniform") = false)
          .def(
              "set",
              [run, num](fc::StageEditor& e, const std::string& p, const std::string& lit, py::object time) {
                if (time.is_none()) run(e, {"set", p, lit});
                else run(e, {"setat", p, num(time.cast<double>()), lit});
              },
              py::arg("attr_path"), py::arg("usda_value"), py::arg("time") = py::none())
          .def("clear", [run](fc::StageEditor& e, const std::string& p) { run(e, {"clear", p}); }, py::arg("attr_path"))
          .def("create_relationship",
               [run](fc::StageEditor& e, const std::string& p, bool custom) { run(e, {"rel", p, custom ? "1" : "0"}); },
               py::arg("path"), py::arg("custom") = true)
          .def(
              "set_targets",
              [run](fc::StageEditor& e, const std::string& p, const std::vector<std::string>& targets) {
                std::vector<std::string> w{"targets", p};
                w.insert(w.end(), targets.begin(), targets.end());
                run(e, w);
              },
              py::arg("path"), py::arg("targets"))
          .def(
              "add_target",
              [run, pos](fc::StageEditor& e, const std::string& p, const std::string& target, const std::string& at) {
                run(e, {"addtarget", p, target, pos(at)});
              },
              py::arg("path"), py::arg("target"), py::arg("position") = "back_of_prepend")
          .def(
              "set_metadata",
              [run](fc::StageEditor& e, const std::string& p, const std::string& f, const std::string& lit) {
                run(e, {"meta", p, f, lit});
              },
              py::arg("path"), py::arg("field"), py::arg("usda_value"))
          .def(
              "add_arc",
              [run, pos](fc::StageEditor& e, const std::string& prim, const std::string& kind, const std::string& item,
                         const std::string& at) { run(e, {"arc", prim, kind, item, pos(at)}); },
              py::arg("prim_path"), py::arg("kind"), py::arg("usda_item"), py::arg("position") = "back_of_prepend")
          .def("apply_api_schema",
               [run](fc::StageEditor& e, const std::string& p, const std::string& s) { run(e, {"api", p, s}); },
               py::arg("prim_path"), py::arg("schema"))
          .def(
              "add_variant",
              [run](fc::StageEditor& e, const std::string& p, const std::string& s, const std::string& v) {
                run(e, {"addvariant", p, s, v});
              },
              py::arg("prim_path"), py::arg("variant_set"), py::arg("variant"))
          .def(
              "set_variant_selection",
              [run](fc::StageEditor& e, const std::string& p, const std::string& s, const std::string& v) {
                run(e, {"select", p, s, v});
              },
              py::arg("prim_path"), py::arg("variant_set"), py::arg("variant"))
          .def("add_sublayer", [run](fc::StageEditor& e, const std::string& a) { run(e, {"sublayer", a}); }, py::arg("asset_path"))
          .def("export_usda", [](fc::StageEditor& e, const std::string& id) { return e.ExportUsda(id); },
               py::arg("layer_identifier") = "")
          .def("to_json", [](fc::StageEditor& e) { return fc::ToJson(e.Stage()); })
          .def("save", [run](fc::StageEditor& e) { run(e, {"save"}); });
    }
    compose.def("schema_registry_json", []() { return fc::SchemaRegistryToJson(); });
    compose.attr("SCHEMA_REGISTRY_VERSION") = fc::SchemaRegistry::SourceVersion();
    compose.def(
        "convert_layer_file",
        [](const std::string& in, const std::string& out, const std::string& crate_version) {
          freeusd::usdc::WriteOptions wopts;
          if (!crate_version.empty() && !freeusd::usdc::ParseCrateVersion(crate_version, &wopts.version)) {
            throw std::invalid_argument("bad crate version '" + crate_version + "'");
          }
          auto ends = [&](const std::string& e) {
            return out.size() >= e.size() && out.compare(out.size() - e.size(), e.size(), e) == 0;
          };
          if (!ends(".usda") && !ends(".usdc")) throw std::invalid_argument("output must end in .usda or .usdc");
          fc::LayerCache cache;
          std::string err;
          auto layer = cache.Open(in, "", &err);
          if (!layer) throw std::runtime_error(err.empty() ? "cannot read layer" : err);
          if (ends(".usdc")) {
            if (!freeusd::usdc::WriteCrateFile(layer->Data(), out, &err, wopts)) throw std::runtime_error(err);
          } else {
            std::ofstream f(out, std::ios::binary);
            f << freeusd::usdc::ExportToUsda(layer->Data());
            if (!f) throw std::runtime_error("cannot write " + out);
          }
        },
        py::arg("in_path"), py::arg("out_path"), py::arg("crate_version") = "",
        "Convert a layer by extension; crate_version (\"0.4.0\" to \"0.15.0\") picks the lowest .usdc version.");
    compose.def(
        "usdc_file_version",
        [](const std::string& path) -> py::object {
          std::ifstream f(path, std::ios::binary);
          char head[11] = {0};
          if (!f.read(head, sizeof head) || std::string(head, 8) != "PXR-USDC") return py::none();
          return py::str(std::to_string(static_cast<unsigned char>(head[8])) + "." +
                         std::to_string(static_cast<unsigned char>(head[9])) + "." +
                         std::to_string(static_cast<unsigned char>(head[10])));
        },
        py::arg("path"), "Crate version of a .usdc file (\"0.8.0\"), or None when it is not one.");
  }

  {
    auto tf = m.def_submodule("tf");
    py::class_<freeusd::tf::Token>(tf, "Token")
        .def(py::init<>())
        .def(py::init<std::string>())
        .def("is_empty", &freeusd::tf::Token::IsEmpty)
        .def("text", &freeusd::tf::Token::GetText)
        .def("__repr__", [](const freeusd::tf::Token& t) { return "<freeusd.tf.Token '" + t.GetText() + "'>"; });
  }

  {
    auto gf = m.def_submodule("gf");
    py::class_<freeusd::gf::BBox3d>(gf, "BBox3d")
        .def(py::init<>())
        .def_readwrite("min", &freeusd::gf::BBox3d::min)
        .def_readwrite("max", &freeusd::gf::BBox3d::max)
        .def("is_empty", &freeusd::gf::BBox3d::IsEmpty)
        .def_static("empty", &freeusd::gf::BBox3d::Empty)
        .def_static(
            "from_min_max",
            [](const freeusd::gf::Vec3d& a, const freeusd::gf::Vec3d& b) {
              return freeusd::gf::BBox3d::FromMinMax(a, b);
            },
            py::arg("a"),
            py::arg("b"))
        .def("__eq__", [](const freeusd::gf::BBox3d& u, const freeusd::gf::BBox3d& v) { return u == v; })
        .def("__repr__", [](const freeusd::gf::BBox3d&) { return "<freeusd.gf.BBox3d>"; });

    py::class_<freeusd::gf::Vec3d>(gf, "Vec3d")
        .def(py::init<>())
        .def(py::init<double, double, double>(), py::arg("x") = 0.0, py::arg("y") = 0.0, py::arg("z") = 0.0)
        .def_static("Zero", &freeusd::gf::Vec3d::Zero)
        .def("x", &freeusd::gf::Vec3d::x)
        .def("y", &freeusd::gf::Vec3d::y)
        .def("z", &freeusd::gf::Vec3d::z)
        .def("set", [](freeusd::gf::Vec3d& v, double x, double y, double z) { v.set(x, y, z); })
        .def("as_array", &freeusd::gf::Vec3d::as_array)
        .def("__eq__", [](const freeusd::gf::Vec3d& a, const freeusd::gf::Vec3d& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Vec3d& v) {
          return "<freeusd.gf.Vec3d " + std::to_string(v.x()) + ", " + std::to_string(v.y()) + ", " +
                 std::to_string(v.z()) + ">";
        });

    py::class_<freeusd::gf::Vec3f>(gf, "Vec3f")
        .def(py::init<>())
        .def(py::init<float, float, float>(), py::arg("x") = 0.0F, py::arg("y") = 0.0F, py::arg("z") = 0.0F)
        .def_static("Zero", &freeusd::gf::Vec3f::Zero)
        .def("x", &freeusd::gf::Vec3f::x)
        .def("y", &freeusd::gf::Vec3f::y)
        .def("z", &freeusd::gf::Vec3f::z)
        .def("set", [](freeusd::gf::Vec3f& v, float x, float y, float z) { v.set(x, y, z); })
        .def("as_array", &freeusd::gf::Vec3f::as_array)
        .def("__eq__", [](const freeusd::gf::Vec3f& a, const freeusd::gf::Vec3f& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Vec3f& v) {
          return "<freeusd.gf.Vec3f " + std::to_string(v.x()) + ", " + std::to_string(v.y()) + ", " +
                 std::to_string(v.z()) + ">";
        });

    py::class_<freeusd::gf::Matrix4d>(gf, "Matrix4d")
        .def(py::init<>())
        .def_static("Identity", &freeusd::gf::Matrix4d::Identity)
        .def_static(
            "Translate",
            static_cast<freeusd::gf::Matrix4d (*)(double, double, double)>(&freeusd::gf::Matrix4d::Translate),
            py::arg("tx"),
            py::arg("ty"),
            py::arg("tz"))
        .def_static("Shear", &freeusd::gf::Matrix4d::Shear, py::arg("h_xy"), py::arg("h_xz"), py::arg("h_yz"))
        .def_static("Scale", &freeusd::gf::Matrix4d::Scale, py::arg("sx"), py::arg("sy"), py::arg("sz"))
        .def_static("RotateDegreesX", &freeusd::gf::Matrix4d::RotateDegreesX, py::arg("degrees"))
        .def_static("RotateDegreesY", &freeusd::gf::Matrix4d::RotateDegreesY, py::arg("degrees"))
        .def_static("RotateDegreesZ", &freeusd::gf::Matrix4d::RotateDegreesZ, py::arg("degrees"))
        .def_static("RotateDegreesXYZ", &freeusd::gf::Matrix4d::RotateDegreesXYZ, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("RotateDegreesXZY", &freeusd::gf::Matrix4d::RotateDegreesXZY, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("RotateDegreesYXZ", &freeusd::gf::Matrix4d::RotateDegreesYXZ, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("RotateDegreesYZX", &freeusd::gf::Matrix4d::RotateDegreesYZX, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("RotateDegreesZXY", &freeusd::gf::Matrix4d::RotateDegreesZXY, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("RotateDegreesZYX", &freeusd::gf::Matrix4d::RotateDegreesZYX, py::arg("ax"), py::arg("ay"), py::arg("az"))
        .def_static("FromUnitQuaternion", &freeusd::gf::Matrix4d::FromUnitQuaternion, py::arg("q"))
        .def_static("Multiply", &freeusd::gf::Matrix4d::Multiply, py::arg("a"), py::arg("b"))
        .def(
            "get_inverse",
            [](const freeusd::gf::Matrix4d& m) -> py::object {
              freeusd::gf::Matrix4d inv;
              if (m.GetInverse(&inv)) {
                return py::cast(inv);
              }
              return py::none();
            },
            "Returns inverse matrix or None if singular.")
        .def(
            "as_list",
            [](const freeusd::gf::Matrix4d& m) {
              return std::vector<double>(m.m.begin(), m.m.end());
            },
            "Row-major 16 doubles (host-defined layout; matches C++ `m` storage).")
        .def("__eq__", [](const freeusd::gf::Matrix4d& a, const freeusd::gf::Matrix4d& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Matrix4d&) { return "<freeusd.gf.Matrix4d>"; });

    py::class_<freeusd::gf::Quatd>(gf, "Quatd")
        .def(py::init<>())
        .def(py::init<double, double, double, double>(), py::arg("real"), py::arg("i"), py::arg("j"), py::arg("k"))
        .def("normalized", &freeusd::gf::Quatd::Normalized)
        .def_readwrite("real", &freeusd::gf::Quatd::real)
        .def_readwrite("i", &freeusd::gf::Quatd::i)
        .def_readwrite("j", &freeusd::gf::Quatd::j)
        .def_readwrite("k", &freeusd::gf::Quatd::k)
        .def_static("Identity", &freeusd::gf::Quatd::Identity)
        .def("__eq__", [](const freeusd::gf::Quatd& a, const freeusd::gf::Quatd& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Quatd& q) {
          return std::string{"<freeusd.gf.Quatd real="} + std::to_string(q.real) + " i=" + std::to_string(q.i) +
                 " j=" + std::to_string(q.j) + " k=" + std::to_string(q.k) + ">";
        });

    py::class_<freeusd::gf::Quatf>(gf, "Quatf")
        .def(py::init<>())
        .def(py::init<float, float, float, float>(), py::arg("real"), py::arg("i"), py::arg("j"), py::arg("k"))
        .def("normalized", &freeusd::gf::Quatf::Normalized)
        .def_readwrite("real", &freeusd::gf::Quatf::real)
        .def_readwrite("i", &freeusd::gf::Quatf::i)
        .def_readwrite("j", &freeusd::gf::Quatf::j)
        .def_readwrite("k", &freeusd::gf::Quatf::k)
        .def_static("Identity", &freeusd::gf::Quatf::Identity)
        .def("__eq__", [](const freeusd::gf::Quatf& a, const freeusd::gf::Quatf& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Quatf& q) {
          return std::string{"<freeusd.gf.Quatf real="} + std::to_string(q.real) + " i=" + std::to_string(q.i) +
                 " j=" + std::to_string(q.j) + " k=" + std::to_string(q.k) + ">";
        });

    py::class_<freeusd::gf::Range1d>(gf, "Range1d")
        .def(py::init<>())
        .def(py::init<double, double>(), py::arg("min"), py::arg("max"))
        .def_readwrite("min", &freeusd::gf::Range1d::min)
        .def_readwrite("max", &freeusd::gf::Range1d::max)
        .def("is_empty", &freeusd::gf::Range1d::IsEmpty)
        .def_static("unit_interval", &freeusd::gf::Range1d::UnitInterval)
        .def("__eq__", [](const freeusd::gf::Range1d& a, const freeusd::gf::Range1d& b) { return a == b; })
        .def("__repr__", [](const freeusd::gf::Range1d& r) {
          return std::string{"<freeusd.gf.Range1d min="} + std::to_string(r.min) + " max=" + std::to_string(r.max) + ">";
        });
  }

  {
    auto vt = m.def_submodule("vt");
    py::class_<freeusd::vt::Value>(vt, "Value")
        .def(py::init<>())
        .def_static("make_bool", &freeusd::vt::Value::MakeBool)
        .def_static("make_int32", &freeusd::vt::Value::MakeInt32)
        .def_static("make_int64", &freeusd::vt::Value::MakeInt64)
        .def_static("make_float", &freeusd::vt::Value::MakeFloat)
        .def_static("make_double", &freeusd::vt::Value::MakeDouble)
        .def_static("make_string", &freeusd::vt::Value::MakeString)
        .def_static("make_token", &freeusd::vt::Value::MakeToken)
        .def_static(
            "make_vec3d",
            [](double x, double y, double z) {
              freeusd::gf::Vec3d v;
              v.set(x, y, z);
              return freeusd::vt::Value::MakeVec3d(v);
            },
            py::arg("x"),
            py::arg("y"),
            py::arg("z"))
        .def_static("make_vec3d_vec", [](const freeusd::gf::Vec3d& v) { return freeusd::vt::Value::MakeVec3d(v); }, py::arg("v"))
        .def_static(
            "make_vec3f",
            [](float x, float y, float z) {
              freeusd::gf::Vec3f v;
              v.set(x, y, z);
              return freeusd::vt::Value::MakeVec3f(v);
            },
            py::arg("x"),
            py::arg("y"),
            py::arg("z"))
        .def_static("make_vec3f_vec", [](const freeusd::gf::Vec3f& v) { return freeusd::vt::Value::MakeVec3f(v); }, py::arg("v"))
        .def_static("make_matrix4d", [](const freeusd::gf::Matrix4d& m) { return freeusd::vt::Value::MakeMatrix4d(m); }, py::arg("m"))
        .def_static(
            "make_quatd",
            [](double w, double i, double j, double k) { return freeusd::vt::Value::MakeQuatd(freeusd::gf::Quatd{w, i, j, k}); },
            py::arg("real"),
            py::arg("i"),
            py::arg("j"),
            py::arg("k"))
        .def_static(
            "make_quatf",
            [](float w, float i, float j, float k) { return freeusd::vt::Value::MakeQuatf(freeusd::gf::Quatf{w, i, j, k}); },
            py::arg("real"),
            py::arg("i"),
            py::arg("j"),
            py::arg("k"))
        .def_static(
            "make_token_array",
            [](const std::vector<std::string>& items) {
              std::vector<freeusd::tf::Token> v;
              v.reserve(items.size());
              for (const std::string& s : items) {
                v.emplace_back(freeusd::tf::Token{s});
              }
              return freeusd::vt::Value::MakeTokenArray(std::move(v));
            },
            py::arg("tokens"))
        .def("is_empty", &freeusd::vt::Value::IsEmpty)
        .def("holds_bool", &freeusd::vt::Value::HoldsBool)
        .def("holds_int32", &freeusd::vt::Value::HoldsInt32)
        .def("holds_int64", &freeusd::vt::Value::HoldsInt64)
        .def("holds_float", &freeusd::vt::Value::HoldsFloat)
        .def("holds_double", &freeusd::vt::Value::HoldsDouble)
        .def("holds_string", &freeusd::vt::Value::HoldsString)
        .def("holds_token", &freeusd::vt::Value::HoldsToken)
        .def("holds_token_array", &freeusd::vt::Value::HoldsTokenArray)
        .def("holds_quatd", &freeusd::vt::Value::HoldsQuatd)
        .def("holds_quatf", &freeusd::vt::Value::HoldsQuatf)
        .def("holds_matrix4d", &freeusd::vt::Value::HoldsMatrix4d)
        .def("holds_vec3d", &freeusd::vt::Value::HoldsVec3d)
        .def("holds_vec3f", &freeusd::vt::Value::HoldsVec3f)
        .def("as_bool", [](const freeusd::vt::Value& v) -> py::object {
          bool b{};
          if (v.GetBool(&b)) {
            return py::cast(b);
          }
          return py::none();
        })
        .def("as_int32", [](const freeusd::vt::Value& v) -> py::object {
          std::int32_t i{};
          if (v.GetInt32(&i)) {
            return py::cast(i);
          }
          return py::none();
        })
        .def("as_int64", [](const freeusd::vt::Value& v) -> py::object {
          std::int64_t i{};
          if (v.GetInt64(&i)) {
            return py::cast(i);
          }
          return py::none();
        })
        .def("as_float", [](const freeusd::vt::Value& v) -> py::object {
          float f{};
          if (v.GetFloat(&f)) {
            return py::cast(f);
          }
          return py::none();
        })
        .def("as_double", [](const freeusd::vt::Value& v) -> py::object {
          double d{};
          if (v.GetDouble(&d)) {
            return py::cast(d);
          }
          return py::none();
        })
        .def("as_string", [](const freeusd::vt::Value& v) -> py::object {
          std::string s;
          if (v.GetString(&s)) {
            return py::cast(s);
          }
          return py::none();
        })
        .def("as_token", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::tf::Token t;
          if (v.GetToken(&t)) {
            return py::cast(t);
          }
          return py::none();
        })
        .def("as_token_array", [](const freeusd::vt::Value& v) -> py::object {
          std::vector<freeusd::tf::Token> t;
          if (v.GetTokenArray(&t)) {
            py::list lst;
            for (const freeusd::tf::Token& x : t) {
              lst.append(py::cast(x.GetText()));
            }
            return lst;
          }
          return py::none();
        })
        .def("as_quatd", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::gf::Quatd q;
          if (v.GetQuatd(&q)) {
            return py::cast(q);
          }
          return py::none();
        })
        .def("as_quatf", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::gf::Quatf q;
          if (v.GetQuatf(&q)) {
            return py::cast(q);
          }
          return py::none();
        })
        .def("as_matrix4d", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::gf::Matrix4d m;
          if (v.GetMatrix4d(&m)) {
            return py::cast(m);
          }
          return py::none();
        })
        .def("as_vec3d", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::gf::Vec3d out;
          if (v.GetVec3d(&out)) {
            return py::cast(out);
          }
          return py::none();
        })
        .def("as_vec3f", [](const freeusd::vt::Value& v) -> py::object {
          freeusd::gf::Vec3f out;
          if (v.GetVec3f(&out)) {
            return py::cast(out);
          }
          return py::none();
        })
        .def("__repr__", [](const freeusd::vt::Value& v) {
          std::ostringstream oss;
          oss << v;
          return oss.str();
        });
  }

  {
    auto sdf = m.def_submodule("sdf");
    py::class_<freeusd::sdf::Path>(sdf, "Path")
        .def(py::init<>())
        .def_static("from_string", [](std::string s) { return freeusd::sdf::Path::FromString(s); })
        .def_static("absolute_root", &freeusd::sdf::Path::AbsoluteRootPath)
        .def("is_empty", &freeusd::sdf::Path::IsEmpty)
        .def("is_absolute", &freeusd::sdf::Path::IsAbsolutePath)
        .def("is_absolute_root", &freeusd::sdf::Path::IsAbsoluteRootPath)
        .def("is_prim_path", &freeusd::sdf::Path::IsPrimPath)
        .def("is_property_path", &freeusd::sdf::Path::IsPropertyPath)
        .def("text", &freeusd::sdf::Path::GetText)
        .def("name", &freeusd::sdf::Path::GetName)
        .def("parent", &freeusd::sdf::Path::GetParentPath)
        .def("prim_path", &freeusd::sdf::Path::GetPrimPath)
        .def("element_count", &freeusd::sdf::Path::GetPathElementCount)
        .def("has_prefix", &freeusd::sdf::Path::HasPrefix)
        .def("variant_selections", [](const freeusd::sdf::Path& p) {
          py::list out;
          for (const auto& sel : p.GetVariantSelections()) {
            out.append(py::make_tuple(sel.variant_set, sel.variant_name));
          }
          return out;
        })
        .def("append_child", [](const freeusd::sdf::Path& p, const freeusd::tf::Token& n) { return p.AppendChild(n); })
        .def("__eq__", [](const freeusd::sdf::Path& a, const freeusd::sdf::Path& b) { return a == b; })
        .def("__repr__", [](const freeusd::sdf::Path& p) { return "<freeusd.sdf.Path '" + p.GetText() + "'>"; });

    py::class_<freeusd::sdf::PrimReference>(sdf, "PrimReference")
        .def(py::init<>())
        .def(py::init<std::string, std::optional<freeusd::sdf::Path>>(), py::arg("asset_path"),
             py::arg("prim_path") = std::nullopt)
        .def_readwrite("asset_path", &freeusd::sdf::PrimReference::asset_path)
        .def_readwrite("prim_path", &freeusd::sdf::PrimReference::prim_path)
        .def("is_empty", &freeusd::sdf::PrimReference::IsEmpty)
        .def("format_authored_for_usda", &freeusd::sdf::PrimReference::FormatAuthoredForUsda)
        .def_static("parse_authored", [](std::string text) -> py::object {
          freeusd::sdf::PrimReference r;
          if (!freeusd::sdf::PrimReference::ParseAuthored(text, &r)) {
            return py::none();
          }
          return py::cast(r);
        });

    py::class_<freeusd::sdf::AssetPath>(sdf, "AssetPath")
        .def(py::init<>())
        .def(py::init<std::string>(), py::arg("path"))
        .def("is_empty", &freeusd::sdf::AssetPath::IsEmpty)
        .def("path", &freeusd::sdf::AssetPath::GetPath)
        .def(
            "set_path",
            [](freeusd::sdf::AssetPath& a, std::string p) { a.SetPath(std::move(p)); },
            py::arg("path"))
        .def("__eq__", [](const freeusd::sdf::AssetPath& a, const freeusd::sdf::AssetPath& b) { return a == b; })
        .def("__repr__", [](const freeusd::sdf::AssetPath& a) {
          return std::string{"<freeusd.sdf.AssetPath '"} + a.GetPath() + "'>";
        });

    py::class_<freeusd::sdf::LayerOffset>(sdf, "LayerOffset")
        .def(py::init<>())
        .def(py::init<double, double>(), py::arg("offset") = 0.0, py::arg("scale") = 1.0)
        .def_readwrite("offset", &freeusd::sdf::LayerOffset::offset)
        .def_readwrite("scale", &freeusd::sdf::LayerOffset::scale)
        .def("is_identity", &freeusd::sdf::LayerOffset::IsIdentity);

    py::enum_<freeusd::sdf::Layer::PrimSpecifierKind>(sdf, "PrimSpecifierKind")
        .value("default_", freeusd::sdf::Layer::PrimSpecifierKind::Default)
        .value("def_", freeusd::sdf::Layer::PrimSpecifierKind::Def)
        .value("class_", freeusd::sdf::Layer::PrimSpecifierKind::Class)
        .value("over", freeusd::sdf::Layer::PrimSpecifierKind::Over)
        .export_values();

    py::class_<freeusd::sdf::Layer, std::shared_ptr<freeusd::sdf::Layer>>(sdf, "Layer")
        .def_static("new_anonymous", &freeusd::sdf::Layer::NewAnonymous, py::arg("identifier") = std::string{})
        .def("documentation", [](const freeusd::sdf::Layer& layer) { return layer.GetDocumentation(); })
        .def(
            "set_documentation",
            [](freeusd::sdf::Layer& layer, std::string d) { layer.SetDocumentation(std::move(d)); })
        .def("comment", [](const freeusd::sdf::Layer& layer) { return layer.GetComment(); })
        .def("set_comment", [](freeusd::sdf::Layer& layer, std::string c) { layer.SetComment(std::move(c)); })
        .def("clear_comment", &freeusd::sdf::Layer::ClearComment)
        .def("clear_sub_layer_offsets", &freeusd::sdf::Layer::ClearSubLayerOffsets)
        .def(
            "set_sub_layer_offset",
            [](freeusd::sdf::Layer& layer, std::string path, const freeusd::sdf::LayerOffset& off) {
              layer.SetSubLayerOffset(std::move(path), off);
            })
        .def("erase_sub_layer_offset", &freeusd::sdf::Layer::EraseSubLayerOffset)
        .def(
            "has_sub_layer_offset",
            [](const freeusd::sdf::Layer& layer, const std::string& path) { return layer.HasSubLayerOffset(path); })
        .def(
            "get_sub_layer_offset",
            [](const freeusd::sdf::Layer& layer, const std::string& path) -> py::object {
              freeusd::sdf::LayerOffset off{};
              if (layer.GetSubLayerOffset(path, &off)) {
                return py::cast(off);
              }
              return py::none();
            })
        .def(
            "list_sub_layer_offsets",
            [](const freeusd::sdf::Layer& layer) { return layer.ListSubLayerOffsets(); })
        .def(
            "default_prim",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto d = layer.GetDefaultPrim();
              return d.has_value() ? py::cast(std::string(*d)) : py::none();
            })
        .def("clear_default_prim", &freeusd::sdf::Layer::ClearDefaultPrim)
        .def(
            "set_default_prim",
            [](freeusd::sdf::Layer& layer, std::string n) {
              layer.SetDefaultPrim(n);
            })
        .def(
            "start_time_code",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetStartTimeCode();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_start_time_code", [](freeusd::sdf::Layer& layer, double v) { layer.SetStartTimeCode(v); })
        .def("clear_start_time_code", &freeusd::sdf::Layer::ClearStartTimeCode)
        .def(
            "end_time_code",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetEndTimeCode();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_end_time_code", [](freeusd::sdf::Layer& layer, double v) { layer.SetEndTimeCode(v); })
        .def("clear_end_time_code", &freeusd::sdf::Layer::ClearEndTimeCode)
        .def(
            "time_codes_per_second",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetTimeCodesPerSecond();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_time_codes_per_second", [](freeusd::sdf::Layer& layer, double v) { layer.SetTimeCodesPerSecond(v); })
        .def("clear_time_codes_per_second", &freeusd::sdf::Layer::ClearTimeCodesPerSecond)
        .def(
            "frames_per_second",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetFramesPerSecond();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_frames_per_second", [](freeusd::sdf::Layer& layer, double v) { layer.SetFramesPerSecond(v); })
        .def("clear_frames_per_second", &freeusd::sdf::Layer::ClearFramesPerSecond)
        .def(
            "frame_precision",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetFramePrecision();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_frame_precision", [](freeusd::sdf::Layer& layer, int v) { layer.SetFramePrecision(v); })
        .def("clear_frame_precision", &freeusd::sdf::Layer::ClearFramePrecision)
        .def(
            "meters_per_unit",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetMetersPerUnit();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_meters_per_unit", [](freeusd::sdf::Layer& layer, double v) { layer.SetMetersPerUnit(v); })
        .def("clear_meters_per_unit", &freeusd::sdf::Layer::ClearMetersPerUnit)
        .def(
            "up_axis",
            [](const freeusd::sdf::Layer& layer) -> py::object {
              const auto v = layer.GetUpAxis();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("set_up_axis", [](freeusd::sdf::Layer& layer, std::string a) { layer.SetUpAxis(std::move(a)); })
        .def("clear_up_axis", &freeusd::sdf::Layer::ClearUpAxis)
        .def("prim_order", [](const freeusd::sdf::Layer& layer) { return layer.GetPrimOrder(); })
        .def(
            "set_prim_order",
            [](freeusd::sdf::Layer& layer, std::vector<freeusd::sdf::Path> paths) {
              layer.SetPrimOrder(std::move(paths));
            })
        .def("clear_prim_order", &freeusd::sdf::Layer::ClearPrimOrder)
        .def(
            "set_sub_layers",
            [](freeusd::sdf::Layer& layer, std::vector<std::string> p) {
              layer.SetSubLayers(std::move(p));
            })
        .def("clear_sub_layers", &freeusd::sdf::Layer::ClearSubLayers)
        .def("has_default_prim", &freeusd::sdf::Layer::HasDefaultPrim)
        .def(
            "sub_layers",
            [](const freeusd::sdf::Layer& layer) { return layer.GetSubLayers(); })
        .def("clear_relocates", &freeusd::sdf::Layer::ClearRelocates)
        .def("set_relocate", &freeusd::sdf::Layer::SetRelocate)
        .def("erase_relocate", &freeusd::sdf::Layer::EraseRelocate)
        .def(
            "has_relocate",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& from) {
              return layer.HasRelocate(from);
            })
        .def(
            "get_relocate_target",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& from) -> py::object {
              freeusd::sdf::Path to;
              if (layer.GetRelocateTarget(from, &to)) {
                return py::cast(to);
              }
              return py::none();
            })
        .def(
            "list_relocates",
            [](const freeusd::sdf::Layer& layer) { return layer.ListRelocates(); })
        .def("clear_prefix_substitutions", &freeusd::sdf::Layer::ClearPrefixSubstitutions)
        .def(
            "set_prefix_substitution",
            [](freeusd::sdf::Layer& layer, std::string from_p, std::string to_p) {
              layer.SetPrefixSubstitution(std::move(from_p), std::move(to_p));
            })
        .def("erase_prefix_substitution", &freeusd::sdf::Layer::ErasePrefixSubstitution)
        .def(
            "has_prefix_substitution",
            [](const freeusd::sdf::Layer& layer, const std::string& from_p) {
              return layer.HasPrefixSubstitution(from_p);
            })
        .def(
            "get_prefix_substitution",
            [](const freeusd::sdf::Layer& layer, const std::string& from_p) -> py::object {
              std::string to;
              if (layer.GetPrefixSubstitution(from_p, &to)) {
                return py::cast(to);
              }
              return py::none();
            })
        .def(
            "list_prefix_substitutions",
            [](const freeusd::sdf::Layer& layer) { return layer.ListPrefixSubstitutions(); })
        .def("clear_custom_layer_data", &freeusd::sdf::Layer::ClearCustomLayerData)
        .def(
            "set_custom_layer_data_entry",
            [](freeusd::sdf::Layer& layer, std::string key, const freeusd::vt::Value& value) {
              layer.SetCustomLayerDataEntry(std::move(key), value);
            })
        .def("erase_custom_layer_data_entry", &freeusd::sdf::Layer::EraseCustomLayerDataEntry)
        .def(
            "has_custom_layer_data_key",
            [](const freeusd::sdf::Layer& layer, const std::string& key) {
              return layer.HasCustomLayerDataKey(key);
            })
        .def(
            "get_custom_layer_data_entry",
            [](const freeusd::sdf::Layer& layer, const std::string& key) -> py::object {
              freeusd::vt::Value v;
              if (layer.GetCustomLayerDataEntry(key, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def(
            "list_custom_layer_data_keys",
            [](const freeusd::sdf::Layer& layer) { return layer.ListCustomLayerDataKeys(); })
        .def("identifier", &freeusd::sdf::Layer::GetIdentifier, py::return_value_policy::copy)
        .def("set_field", &freeusd::sdf::Layer::SetField)
        .def("has_field", &freeusd::sdf::Layer::HasField)
        .def("get_field", [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& t) -> py::object {
          freeusd::vt::Value v;
          if (layer.GetField(p, t, &v)) {
            return py::cast(v);
          }
          return py::none();
        })
        .def("list_prim_paths", &freeusd::sdf::Layer::ListPrimPaths)
        .def("list_field_names", &freeusd::sdf::Layer::ListFieldNames)
        .def(
            "set_relationship_targets",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& rel,
               std::vector<freeusd::sdf::Path> targets) {
              layer.SetRelationshipTargets(p, rel, std::move(targets));
            })
        .def(
            "prepend_relationship_targets",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& rel,
               std::vector<freeusd::sdf::Path> extra) {
              layer.PrependRelationshipTargets(p, rel, std::move(extra));
            })
        .def(
            "append_relationship_targets",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& rel,
               std::vector<freeusd::sdf::Path> extra) {
              layer.AppendRelationshipTargets(p, rel, std::move(extra));
            })
        .def(
            "delete_relationship_targets",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& rel,
               std::vector<freeusd::sdf::Path> remove_targets) {
              layer.DeleteRelationshipTargets(p, rel, std::move(remove_targets));
            })
        .def("clear_relationship", &freeusd::sdf::Layer::ClearRelationship)
        .def("has_relationship", &freeusd::sdf::Layer::HasRelationship)
        .def("get_relationship_targets", &freeusd::sdf::Layer::GetRelationshipTargets)
        .def("list_relationship_names", &freeusd::sdf::Layer::ListRelationshipNames)
        .def("clear", &freeusd::sdf::Layer::Clear)
        .def("set_prim_kind", &freeusd::sdf::Layer::SetPrimKind)
        .def("has_prim_kind", &freeusd::sdf::Layer::HasPrimKind)
        .def("get_prim_kind", &freeusd::sdf::Layer::GetPrimKind)
        .def("clear_prim_custom_data", &freeusd::sdf::Layer::ClearPrimCustomData)
        .def(
            "set_prim_custom_data_entry",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, std::string key,
               const freeusd::vt::Value& value) { layer.SetPrimCustomDataEntry(prim_path, std::move(key), value); })
        .def(
            "erase_prim_custom_data_entry",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& key) {
              layer.ErasePrimCustomDataEntry(prim_path, key);
            })
        .def(
            "has_prim_custom_data_key",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& key) {
              return layer.HasPrimCustomDataKey(prim_path, key);
            })
        .def(
            "get_prim_custom_data_entry",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path,
               const std::string& key) -> py::object {
              freeusd::vt::Value v;
              if (layer.GetPrimCustomDataEntry(prim_path, key, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def(
            "list_prim_custom_data_keys",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path) {
              return layer.ListPrimCustomDataKeys(prim_path);
            })
        .def("clear_prim_variant_selection", &freeusd::sdf::Layer::ClearPrimVariantSelection)
        .def(
            "set_prim_variant_selection_entry",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, std::string variant_set,
               std::string variant_name) {
              layer.SetPrimVariantSelectionEntry(prim_path, std::move(variant_set), std::move(variant_name));
            })
        .def(
            "erase_prim_variant_selection_entry",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& variant_set) {
              layer.ErasePrimVariantSelectionEntry(prim_path, variant_set);
            })
        .def(
            "has_prim_variant_selection_key",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& variant_set) {
              return layer.HasPrimVariantSelectionKey(prim_path, variant_set);
            })
        .def(
            "get_prim_variant_selection_entry",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path,
               const std::string& variant_set) -> py::object {
              std::string name;
              if (layer.GetPrimVariantSelectionEntry(prim_path, variant_set, &name)) {
                return py::str(name);
              }
              return py::none();
            })
        .def(
            "list_prim_variant_selection_sets",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path) {
              return layer.ListPrimVariantSelectionSets(prim_path);
            })
        .def("clear_prim_variant_sets", &freeusd::sdf::Layer::ClearPrimVariantSets)
        .def(
            "set_prim_variant_set_variants",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, std::string set_name,
               std::vector<std::string> names) {
              layer.SetPrimVariantSetVariants(prim_path, std::move(set_name), std::move(names));
            })
        .def(
            "has_prim_variant_set",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& set_name) {
              return layer.HasPrimVariantSet(prim_path, set_name);
            })
        .def(
            "list_prim_variant_set_names",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path) {
              return layer.ListPrimVariantSetNames(prim_path);
            })
        .def(
            "list_prim_variant_names",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const std::string& set_name) {
              return layer.ListPrimVariantNames(prim_path, set_name);
            })
        .def(
            "set_attribute_connection",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name,
               const freeusd::sdf::Path& target_prop) {
              layer.SetAttributeConnection(prim_path, name, target_prop);
            })
        .def(
            "clear_attribute_connection",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name) {
              layer.ClearAttributeConnection(prim_path, name);
            })
        .def(
            "has_attribute_connection",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path, const freeusd::tf::Token& name) {
              return layer.HasAttributeConnection(prim_path, name);
            })
        .def(
            "get_attribute_connection_target",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path,
               const freeusd::tf::Token& name) -> py::object {
              freeusd::sdf::Path t;
              if (layer.GetAttributeConnectionTarget(prim_path, name, &t)) {
                return py::cast(t);
              }
              return py::none();
            })
        .def(
            "list_attribute_connections",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& prim_path) {
              return layer.ListAttributeConnections(prim_path);
            })
        .def(
            "add_reference",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::string a) {
              layer.AddReference(p, std::move(a));
            })
        .def(
            "set_references",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<std::string> assets) {
              layer.SetReferences(p, std::move(assets));
            })
        .def("clear_references", &freeusd::sdf::Layer::ClearReferences)
        .def(
            "list_references",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p) { return layer.ListReferences(p); })
        .def("add_prim_reference", &freeusd::sdf::Layer::AddPrimReference)
        .def(
            "set_prim_references",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p,
               std::vector<freeusd::sdf::PrimReference> refs) {
              layer.SetPrimReferences(p, std::move(refs));
            })
        .def(
            "list_prim_references",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p) {
              return layer.ListPrimReferences(p);
            })
        .def("clear_prim_inherits", &freeusd::sdf::Layer::ClearPrimInherits)
        .def("add_prim_inherit", &freeusd::sdf::Layer::AddPrimInherit)
        .def(
            "prepend_prim_inherits",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.PrependPrimInherits(p, std::move(paths));
            })
        .def(
            "append_prim_inherits",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.AppendPrimInherits(p, std::move(paths));
            })
        .def(
            "set_prim_inherits",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.SetPrimInherits(p, std::move(paths));
            })
        .def("list_prim_inherits", &freeusd::sdf::Layer::ListPrimInherits)
        .def("clear_prim_specializes", &freeusd::sdf::Layer::ClearPrimSpecializes)
        .def("add_prim_specializes", &freeusd::sdf::Layer::AddPrimSpecializes)
        .def(
            "prepend_prim_specializes",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.PrependPrimSpecializes(p, std::move(paths));
            })
        .def(
            "append_prim_specializes",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.AppendPrimSpecializes(p, std::move(paths));
            })
        .def(
            "set_prim_specializes",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, std::vector<freeusd::sdf::Path> paths) {
              layer.SetPrimSpecializes(p, std::move(paths));
            })
        .def("list_prim_specializes", &freeusd::sdf::Layer::ListPrimSpecializes)
        .def("clear_prim_payloads", &freeusd::sdf::Layer::ClearPrimPayloads)
        .def("add_prim_payload", &freeusd::sdf::Layer::AddPrimPayload)
        .def(
            "set_prim_payloads",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p,
               std::vector<freeusd::sdf::PrimReference> refs) {
              layer.SetPrimPayloads(p, std::move(refs));
            })
        .def("list_prim_payloads", &freeusd::sdf::Layer::ListPrimPayloads)
        .def("list_payloads", [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p) {
          return layer.ListPayloads(p);
        })
        .def(
            "is_prim_active",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p) {
              return layer.IsPrimActive(p);
            })
        .def(
            "set_prim_active",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, bool active) {
              layer.SetPrimActive(p, active);
            })
        .def("has_prim_active_opinion", &freeusd::sdf::Layer::HasPrimActiveOpinion)
        .def(
            "get_prim_specifier",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p) {
              return layer.GetPrimSpecifier(p);
            })
        .def("has_prim_specifier_opinion", &freeusd::sdf::Layer::HasPrimSpecifierOpinion)
        .def(
            "set_prim_specifier",
            [](freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p,
               freeusd::sdf::Layer::PrimSpecifierKind sk) {
              layer.SetPrimSpecifier(p, sk);
            })
        .def(
            "get_field_at_time",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& t, double time) -> py::object {
              freeusd::vt::Value v;
              if (layer.GetFieldAtTime(p, t, time, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def("set_time_sample", &freeusd::sdf::Layer::SetTimeSample)
        .def("list_sample_times", &freeusd::sdf::Layer::ListSampleTimes)
        .def(
            "get_time_sample",
            [](const freeusd::sdf::Layer& layer, const freeusd::sdf::Path& p, const freeusd::tf::Token& t, double time) -> py::object {
              freeusd::vt::Value v;
              if (layer.GetTimeSample(p, t, time, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def("clear_time_samples", &freeusd::sdf::Layer::ClearTimeSamples);

    {
      auto bt = sdf.def_submodule("builtin_tokens");
      bt.def("SubLayers", [] { return freeusd::sdf::tokens::SubLayers(); });
      bt.def("SubLayerOffsets", [] { return freeusd::sdf::tokens::SubLayerOffsets(); });
      bt.def("DefaultPrim", [] { return freeusd::sdf::tokens::DefaultPrim(); });
      bt.def("Documentation", [] { return freeusd::sdf::tokens::Documentation(); });
      bt.def("Comment", [] { return freeusd::sdf::tokens::Comment(); });
      bt.def("PrimOrder", [] { return freeusd::sdf::tokens::PrimOrder(); });
      bt.def("MetersPerUnit", [] { return freeusd::sdf::tokens::MetersPerUnit(); });
      bt.def("UpAxis", [] { return freeusd::sdf::tokens::UpAxis(); });
      bt.def("StartTimeCode", [] { return freeusd::sdf::tokens::StartTimeCode(); });
      bt.def("EndTimeCode", [] { return freeusd::sdf::tokens::EndTimeCode(); });
      bt.def("TimeCodesPerSecond", [] { return freeusd::sdf::tokens::TimeCodesPerSecond(); });
      bt.def("FramesPerSecond", [] { return freeusd::sdf::tokens::FramesPerSecond(); });
      bt.def("FramePrecision", [] { return freeusd::sdf::tokens::FramePrecision(); });
      bt.def("Kind", [] { return freeusd::sdf::tokens::Kind(); });
      bt.def("Active", [] { return freeusd::sdf::tokens::Active(); });
      bt.def("CustomData", [] { return freeusd::sdf::tokens::CustomData(); });
      bt.def("CustomLayerData", [] { return freeusd::sdf::tokens::CustomLayerData(); });
      bt.def("VariantSetNames", [] { return freeusd::sdf::tokens::VariantSetNames(); });
    }
  }

  {
    auto io = m.def_submodule("io");
    py::class_<freeusd::io::usda::ParseResult>(io, "ParseResult")
        .def_readonly("ok", &freeusd::io::usda::ParseResult::ok)
        .def_readonly("line", &freeusd::io::usda::ParseResult::line)
        .def_readonly("message", &freeusd::io::usda::ParseResult::message);

    io.def("load_from_string", [](std::string text, std::shared_ptr<freeusd::sdf::Layer> layer) {
      return freeusd::io::usda::LoadFromString(text, layer);
    });
    io.def("save_to_string", [](const freeusd::sdf::Layer& layer) { return freeusd::io::usda::SaveToString(layer); });
    io.def("load_from_file", [](const std::string& path, std::shared_ptr<freeusd::sdf::Layer> layer) {
      return freeusd::io::usda::LoadFromFile(path, layer);
    });
    io.def("save_to_file", [](const std::string& path, const freeusd::sdf::Layer& layer) {
      return freeusd::io::usda::SaveToFile(path, layer);
    });
    io.def("save_to_crate", [](const freeusd::sdf::Layer& layer) {
      std::vector<std::uint8_t> bytes;
      const auto r = freeusd::io::usda::SaveToCrate(layer, &bytes);
      if (!r.ok) throw std::runtime_error(r.message);
      return py::bytes(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    });
  }

  {
    auto ar = m.def_submodule("ar");
    py::class_<freeusd::ar::ResolvedPath>(ar, "ResolvedPath")
        .def(py::init<>())
        .def(py::init<std::string>(), py::arg("path"))
        .def("is_empty", &freeusd::ar::ResolvedPath::IsEmpty)
        .def("path", &freeusd::ar::ResolvedPath::GetPath)
        .def(
            "set_path",
            [](freeusd::ar::ResolvedPath& rp, std::string p) { rp.SetPath(std::move(p)); },
            py::arg("path"))
        .def("__eq__", [](const freeusd::ar::ResolvedPath& a, const freeusd::ar::ResolvedPath& b) { return a == b; })
        .def("__repr__", [](const freeusd::ar::ResolvedPath& r) {
          return std::string{"<freeusd.ar.ResolvedPath '"} + r.GetPath() + "'>";
        });

    ar.def("is_package_relative_path", [](const std::string& p) { return freeusd::ar::IsPackageRelativePath(p); });
    ar.def(
        "join_package_relative_path",
        [](const std::string& package, const std::string& packaged) {
          return freeusd::ar::JoinPackageRelativePath(package, packaged);
        },
        py::arg("package_path"), py::arg("packaged_path"));
    ar.def("split_package_relative_path_outer",
           [](const std::string& p) { return freeusd::ar::SplitPackageRelativePathOuter(p); });
    ar.def("split_package_relative_path_inner",
           [](const std::string& p) { return freeusd::ar::SplitPackageRelativePathInner(p); });
    ar.def(
        "anchor_asset_path",
        [](const std::string& asset, const std::string& anchor) { return freeusd::ar::AnchorAssetPath(asset, anchor); },
        py::arg("asset_path"), py::arg("anchor"));
    ar.def("asset_exists", [](const std::string& p) { return freeusd::ar::AssetExists(p); });
    ar.def("read_asset", [](const std::string& p) {
      std::vector<std::uint8_t> bytes;
      std::string err;
      if (!freeusd::ar::ReadAsset(p, &bytes, &err)) throw std::runtime_error(err);
      return py::bytes(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    });

    py::class_<freeusd::ar::DefaultResolver>(ar, "DefaultResolver")
        .def(py::init<std::string>(), py::arg("anchor_directory") = std::string{})
        .def("resolve", [](freeusd::ar::DefaultResolver& r, const std::string& p) { return r.Resolve(p); })
        .def(
            "resolve_path",
            [](freeusd::ar::DefaultResolver& r, const std::string& p) {
              return freeusd::ar::ResolvedPath{r.Resolve(p)};
            },
            py::arg("asset_path"));
  }

  {
    auto pcp = m.def_submodule("pcp");
    py::class_<freeusd::pcp::LayerStack>(pcp, "LayerStack")
        .def(py::init<>())
        .def(
            "append",
            [](freeusd::pcp::LayerStack& stack, const std::shared_ptr<freeusd::sdf::Layer>& layer,
               freeusd::sdf::LayerOffset offset) { stack.Append(layer, offset); },
            py::arg("layer"),
            py::arg("offset") = freeusd::sdf::LayerOffset())
        .def("clear", &freeusd::pcp::LayerStack::Clear)
        .def("is_empty", &freeusd::pcp::LayerStack::IsEmpty)
        .def(
            "layers",
            [](const freeusd::pcp::LayerStack& s) { return s.GetLayers(); },
            py::return_value_policy::reference_internal);

    pcp.def(
        "compose_sublayers",
        [](const std::shared_ptr<freeusd::sdf::Layer>& root,
           const std::function<std::shared_ptr<freeusd::sdf::Layer>(const std::string&)>& resolve) {
          return freeusd::pcp::ComposeSublayers(root, resolve);
        },
        py::arg("root"), py::arg("resolve"),
        R"pbdoc(
Compose root plus direct sublayers. ``resolve(authored_path)`` may return ``None`` to skip a path.
Order: root strongest, then authored ``subLayers`` entries (early entries stronger among sublayers).)pbdoc");

    pcp.def(
        "compose_sublayers_depth_first",
        [](const std::shared_ptr<freeusd::sdf::Layer>& root,
           const std::function<std::shared_ptr<freeusd::sdf::Layer>(const std::string&)>& resolve) {
          return freeusd::pcp::ComposeSublayersDepthFirst(root, resolve);
        },
        py::arg("root"), py::arg("resolve"),
        R"pbdoc(
Recursively compose sublayers depth-first under each resolved layer before the next sibling ordered
reference; breaks cycles encountered along the DFS stack.)pbdoc");
  }

  {
    auto usd = m.def_submodule("usd");
    {
      auto kind_tokens = usd.def_submodule("kind_tokens");
      kind_tokens.def("Component", [] { return freeusd::usd::kindTokens::Component(); });
      kind_tokens.def("Group", [] { return freeusd::usd::kindTokens::Group(); });
      kind_tokens.def("Assembly", [] { return freeusd::usd::kindTokens::Assembly(); });
      kind_tokens.def("Subcomponent", [] { return freeusd::usd::kindTokens::Subcomponent(); });
    }

    {
      auto ut = usd.def_submodule("builtin_tokens");
      ut.def("References", [] { return freeusd::usd::tokens::References(); });
      ut.def("Payload", [] { return freeusd::usd::tokens::Payload(); });
      ut.def("Inherits", [] { return freeusd::usd::tokens::Inherits(); });
      ut.def("Specializes", [] { return freeusd::usd::tokens::Specializes(); });
      ut.def("VariantSets", [] { return freeusd::usd::tokens::VariantSets(); });
      ut.def("VariantSelection", [] { return freeusd::usd::tokens::VariantSelection(); });
      ut.def("PrefixSubstitutions", [] { return freeusd::usd::tokens::PrefixSubstitutions(); });
      ut.def("Relocates", [] { return freeusd::usd::tokens::Relocates(); });
    }

    {
      auto usd_schema_data_tokens = usd.def_submodule("schema_data_tokens");
#include "generated/usd_schema_data_tokens.inc"
    }

    py::class_<freeusd::usd::TimeCode>(usd, "TimeCode")
        .def_static("Default", &freeusd::usd::TimeCode::Default)
        .def_static("EarliestTime", &freeusd::usd::TimeCode::EarliestTime)
        .def_static("FromDouble", &freeusd::usd::TimeCode::FromDouble, py::arg("t"))
        .def("is_default", &freeusd::usd::TimeCode::IsDefault)
        .def("is_earliest_time", &freeusd::usd::TimeCode::IsEarliestTime)
        .def("is_numeric", &freeusd::usd::TimeCode::IsNumeric)
        .def("value", &freeusd::usd::TimeCode::GetValue)
        .def("__eq__", [](const freeusd::usd::TimeCode& a, const freeusd::usd::TimeCode& b) { return a == b; })
        .def("__repr__", [](const freeusd::usd::TimeCode& t) {
          std::ostringstream oss;
          oss << t;
          return oss.str();
        });

    {
      auto crate = usd.def_submodule("crate");
      crate.doc() =
          "Binary crate: path sniffing, bootstrap header read, TOC section list read, and raw section payload access (little-endian; no spec-level decode yet).";
      crate.def("usdc_crate_identifier", [] { return std::string(freeusd::usd::crate::UsdcCrateIdentifier()); });
      py::enum_<freeusd::usd::crate::UsdFileKind>(crate, "UsdFileKind")
          .value("io_or_empty", freeusd::usd::crate::UsdFileKind::IoOrEmpty)
          .value("usda_ascii", freeusd::usd::crate::UsdFileKind::UsdaAscii)
          .value("usdc_crate", freeusd::usd::crate::UsdFileKind::UsdcCrate)
          .value("unknown", freeusd::usd::crate::UsdFileKind::Unknown);
      crate.def(
          "detect_usd_file_kind_from_path",
          [](const std::string& path) {
            std::string detail;
            const auto k = freeusd::usd::crate::DetectUsdFileKindFromPath(path, &detail);
            return py::make_tuple(k, detail);
          },
          py::arg("path"));
      crate.def(
          "read_usdc_bootstrap_from_path",
          [](const std::string& path) {
            freeusd::usd::crate::UsdcCrateBootstrap b{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateBootstrapFromPath(path, b, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::dict d;
            d["file_version_major"] = static_cast<int>(b.file_version_major);
            d["file_version_minor"] = static_cast<int>(b.file_version_minor);
            d["file_version_patch"] = static_cast<int>(b.file_version_patch);
            d["toc_byte_offset"] = b.toc_byte_offset;
            return py::make_tuple(true, d, std::string{});
          },
          py::arg("path"));
      crate.def(
          "read_usdc_toc_from_path",
          [](const std::string& path, std::size_t max_sections) {
            freeusd::usd::crate::UsdcCrateToc toc{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateTocFromPath(path, toc, max_sections, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::dict out;
            out["section_count"] = toc.section_count;
            py::list secs;
            for (const auto& s : toc.sections) {
              py::dict d;
              d["name"] = s.name;
              d["start_byte_offset"] = s.start_byte_offset;
              d["size_bytes"] = s.size_bytes;
              secs.append(d);
            }
            out["sections"] = secs;
            return py::make_tuple(true, out, std::string{});
          },
          py::arg("path"),
          py::arg("max_sections") = static_cast<std::size_t>(65536));
      crate.def(
          "read_usdc_section_bytes_from_path",
          [](const std::string& path, const std::string& section_name, std::size_t max_bytes) {
            std::vector<std::uint8_t> bytes;
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateSectionBytesFromPath(path, section_name, bytes, max_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            return py::make_tuple(true, py::bytes(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                                  std::string{});
          },
          py::arg("path"),
          py::arg("section_name"),
          py::arg("max_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_token_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateStringTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateTokenTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const std::string& value : table.values) {
              items.append(value);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_string_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateStringTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateStringTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const std::string& value : table.values) {
              items.append(value);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_path_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCratePathTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCratePathTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::sdf::Path& value : table.paths) {
              items.append(value);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_fields_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateFieldsTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateFieldsTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::usd::crate::UsdcCrateFieldEntry& entry : table.entries) {
              py::dict d;
              d["token_index"] = entry.token_index;
              d["value_type_token_index"] = entry.value_type_token_index;
              items.append(d);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_specs_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateSpecsTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateSpecsTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::usd::crate::UsdcCrateSpecEntry& entry : table.entries) {
              py::dict d;
              d["path_index"] = entry.path_index;
              d["field_set_index"] = entry.field_set_index;
              d["spec_type"] = entry.spec_type;
              items.append(d);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_fieldsets_table_from_path",
          [](const std::string& path, std::size_t max_field_sets, std::size_t max_fields_per_set,
             std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateFieldSetsTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateFieldSetsTableFromPath(path, table, max_field_sets, max_fields_per_set,
                                                                        max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::usd::crate::UsdcCrateFieldSet& set : table.sets) {
              py::list indices;
              for (std::uint64_t index : set.field_indices) {
                indices.append(index);
              }
              items.append(indices);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_field_sets") = static_cast<std::size_t>(65536u),
          py::arg("max_fields_per_set") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_values_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateValuesTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateValuesTableFromPath(path, table, max_entries, max_total_bytes, &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::usd::crate::UsdcCrateValueEntry& entry : table.entries) {
              items.append(py::bytes(reinterpret_cast<const char*>(entry.bytes.data()), entry.bytes.size()));
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
      crate.def(
          "read_usdc_typed_values_table_from_path",
          [](const std::string& path, std::size_t max_entries, std::size_t max_total_bytes) {
            freeusd::usd::crate::UsdcCrateTypedValuesTable table{};
            std::string err;
            if (!freeusd::usd::crate::ReadUsdCrateTypedValuesTableFromPath(path, table, max_entries, max_total_bytes,
                                                                          &err)) {
              return py::make_tuple(false, py::none(), err);
            }
            py::list items;
            for (const freeusd::usd::crate::UsdcCrateTypedValue& entry : table.entries) {
              py::dict row;
              row["kind"] = static_cast<std::uint64_t>(entry.kind);
              row["bytes"] = py::bytes(reinterpret_cast<const char*>(entry.bytes.data()), entry.bytes.size());
              row["int32_value"] = entry.int32_value;
              row["float_value"] = entry.float_value;
              row["token_index"] = entry.token_index;
              row["token_index_array"] = entry.token_index_array;
              row["bool_value"] = entry.bool_value;
              row["double_value"] = entry.double_value;
              row["int64_value"] = entry.int64_value;
              row["string_utf8"] = entry.string_utf8;
              row["vec2f_value"] = py::make_tuple(entry.vec2f_value.data[0], entry.vec2f_value.data[1]);
              row["vec4f_value"] = py::make_tuple(entry.vec4f_value.data[0], entry.vec4f_value.data[1], entry.vec4f_value.data[2], entry.vec4f_value.data[3]);
              row["vec2d_value"] = py::make_tuple(entry.vec2d_value.data[0], entry.vec2d_value.data[1]);
              row["quatf_value"] = py::make_tuple(entry.quatf_value.real, entry.quatf_value.i, entry.quatf_value.j,
                                                    entry.quatf_value.k);
              row["quatd_value"] = py::make_tuple(entry.quatd_value.real, entry.quatd_value.i, entry.quatd_value.j,
                                                    entry.quatd_value.k);
              row["vec3f_value"] = py::make_tuple(entry.vec3f_value.data[0], entry.vec3f_value.data[1],
                                                    entry.vec3f_value.data[2]);
              row["string_index"] = entry.string_index;
              row["vec3d_value"] = py::make_tuple(entry.vec3d_value.data[0], entry.vec3d_value.data[1],
                                                  entry.vec3d_value.data[2]);
              row["int32_array"] = entry.int32_array;
              row["float_array"] = entry.float_array;
              row["double_array"] = entry.double_array;
              items.append(row);
            }
            return py::make_tuple(true, items, std::string{});
          },
          py::arg("path"),
          py::arg("max_entries") = static_cast<std::size_t>(65536u),
          py::arg("max_total_bytes") = static_cast<std::size_t>(16u * 1024u * 1024u));
    }

    py::class_<freeusd::usd::EditTarget>(usd, "EditTarget")
        .def(py::init<>())
        .def(py::init<std::shared_ptr<freeusd::sdf::Layer>>(), py::arg("layer"))
        .def_readwrite("layer", &freeusd::usd::EditTarget::layer)
        .def("is_valid", &freeusd::usd::EditTarget::IsValid);

    py::enum_<freeusd::usd::RootLayerSublayersPolicy>(usd, "RootLayerSublayersPolicy")
        .value("none", freeusd::usd::RootLayerSublayersPolicy::None)
        .value("shallow", freeusd::usd::RootLayerSublayersPolicy::Shallow)
        .value("depth_first", freeusd::usd::RootLayerSublayersPolicy::DepthFirst);

    py::class_<freeusd::usd::Stage, std::shared_ptr<freeusd::usd::Stage>>(usd, "Stage")
        .def_static("attach_root_layer", &freeusd::usd::Stage::AttachRootLayer)
        .def_static("attach_layer_stack", &freeusd::usd::Stage::AttachLayerStack)
        .def_static(
            "open_from_root_file",
            [](const std::string& path, freeusd::usd::RootLayerSublayersPolicy sublayers) {
              std::string err;
              auto st = freeusd::usd::Stage::OpenFromRootFile(path, sublayers, &err);
              if (!st) {
                throw py::value_error(err.empty() ? std::string{"open_from_root_file failed"} : err);
              }
              return st;
            },
            py::arg("path"),
            py::arg("sublayers") = freeusd::usd::RootLayerSublayersPolicy::DepthFirst)
        .def("pseudo_root_path", &freeusd::usd::Stage::GetPseudoRootPath)
        .def(
            "compose_layers",
            [](const freeusd::usd::Stage& st) { return st.GetComposeLayers(); })
        .def(
            "read_field_at_time",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_at_time(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_double",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_double(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_float",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_float(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_bool",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_bool(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_int64",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_int64(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_string",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_string(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_vec3d",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_vec3d(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_vec3f",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_vec3f(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_matrix4d",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_matrix4d(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_quatd",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_quatd(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_quatf",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_quatf(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_token",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_token(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def(
            "read_field_token_array",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& t,
               double time) -> py::object {
              return freeusd_py_composed_read::read_field_token_array(st, p, t, time);
            },
            py::arg("path"), py::arg("name"), py::arg("time") = 1.0)
        .def("has_field_opinion", &freeusd::usd::Stage::HasFieldOpinion)
        .def("has_attribute_connection", &freeusd::usd::Stage::HasAttributeConnection)
        .def(
            "get_composed_attribute_connection_target",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& attr) -> py::object {
              freeusd::sdf::Path tgt;
              if (st.GetComposedAttributeConnectionTarget(p, attr, &tgt)) {
                return py::cast(tgt);
              }
              return py::none();
            })
        .def(
            "read_relationship",
            [](const freeusd::usd::Stage& st, const freeusd::sdf::Path& p, const freeusd::tf::Token& rel) {
              std::vector<freeusd::sdf::Path> out;
              (void)st.ReadRelationship(p, rel, &out);
              return out;
            })
        .def("has_relationship", &freeusd::usd::Stage::HasRelationship)
        .def("read_prim_references", &freeusd::usd::Stage::ReadPrimReferences)
        .def("has_prim_references", &freeusd::usd::Stage::HasPrimReferences)
        .def("read_prim_inherits", &freeusd::usd::Stage::ReadPrimInherits)
        .def("has_prim_inherits", &freeusd::usd::Stage::HasPrimInherits)
        .def("read_prim_specializes", &freeusd::usd::Stage::ReadPrimSpecializes)
        .def("has_prim_specializes", &freeusd::usd::Stage::HasPrimSpecializes)
        .def("read_prim_payloads", &freeusd::usd::Stage::ReadPrimPayloads)
        .def("has_prim_payloads", &freeusd::usd::Stage::HasPrimPayloads)
        .def("resolve_prim_kind", &freeusd::usd::Stage::ResolvePrimKind)
        .def("resolve_has_prim_kind", &freeusd::usd::Stage::ResolveHasPrimKind)
        .def("resolve_prim_specifier_kind", &freeusd::usd::Stage::ResolvePrimSpecifierKind)
        .def("resolve_prim_active", &freeusd::usd::Stage::ResolvePrimActive)
        .def("resolve_has_prim_active_opinion", &freeusd::usd::Stage::ResolveHasPrimActiveOpinion)
        .def(
            "get_composed_prim_custom_data",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, std::string key) -> py::object {
              freeusd::vt::Value v;
              if (stage.GetComposedPrimCustomData(path, key, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def(
            "prim_custom_data_key_in_any_layer",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& key) {
              return stage.PrimCustomDataKeyInAnyLayer(path, key);
            })
        .def(
            "list_composed_prim_custom_data_keys",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path) {
              return stage.ListComposedPrimCustomDataKeys(path);
            })
        .def(
            "get_composed_custom_layer_data",
            [](const freeusd::usd::Stage& stage, const std::string& key) -> py::object {
              freeusd::vt::Value v;
              if (stage.GetComposedCustomLayerData(key, &v)) {
                return py::cast(v);
              }
              return py::none();
            })
        .def(
            "custom_layer_data_key_in_any_layer",
            [](const freeusd::usd::Stage& stage, const std::string& key) {
              return stage.CustomLayerDataKeyInAnyLayer(key);
            })
        .def(
            "list_composed_custom_layer_data_keys",
            [](const freeusd::usd::Stage& stage) { return stage.ListComposedCustomLayerDataKeys(); })
        .def(
            "get_composed_prim_variant_selection",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& variant_set) -> py::object {
              std::string name;
              if (stage.GetComposedPrimVariantSelection(path, variant_set, &name)) {
                return py::str(name);
              }
              return py::none();
            })
        .def(
            "prim_variant_selection_set_in_any_layer",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& variant_set) {
              return stage.PrimVariantSelectionSetInAnyLayer(path, variant_set);
            })
        .def(
            "list_composed_prim_variant_selection_sets",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path) {
              return stage.ListComposedPrimVariantSelectionSets(path);
            })
        .def(
            "list_composed_prim_variant_set_names",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path) {
              return stage.ListComposedPrimVariantSetNames(path);
            })
        .def(
            "prim_variant_set_declared_in_any_layer",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& set_name) {
              return stage.PrimVariantSetDeclaredInAnyLayer(path, set_name);
            })
        .def(
            "get_composed_prim_variant_names",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& set_name) {
              return stage.GetComposedPrimVariantNames(path, set_name);
            })
        .def(
            "get_composed_relocate_target",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& from) -> py::object {
              freeusd::sdf::Path to;
              if (stage.GetComposedRelocateTarget(from, &to)) {
                return py::cast(to);
              }
              return py::none();
            })
        .def(
            "relocate_source_in_any_layer",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& from) {
              return stage.RelocateSourceInAnyLayer(from);
            })
        .def("list_composed_relocates", [](const freeusd::usd::Stage& stage) { return stage.ListComposedRelocates(); })
        .def(
            "get_composed_prefix_substitution",
            [](const freeusd::usd::Stage& stage, const std::string& from_p) -> py::object {
              std::string to;
              if (stage.GetComposedPrefixSubstitution(from_p, &to)) {
                return py::cast(to);
              }
              return py::none();
            })
        .def(
            "prefix_substitution_key_in_any_layer",
            [](const freeusd::usd::Stage& stage, const std::string& from_p) {
              return stage.PrefixSubstitutionKeyInAnyLayer(from_p);
            })
        .def(
            "list_composed_prefix_substitutions",
            [](const freeusd::usd::Stage& stage) { return stage.ListComposedPrefixSubstitutions(); })
        .def(
            "build_spatial_grounding_context",
            [](const freeusd::usd::Stage& stage, double time) {
              py::list out;
              for (const auto& record : freeusd::usdUtils::BuildEngineSpatialGroundingContext(stage, time)) {
                py::dict d;
                d["path"] = record.path.GetString();
                d["name"] = record.name;
                d["parent_path"] = record.parent_path.GetString();
                d["sibling_names"] = record.sibling_names;
                py::list semantic_label_sets;
                for (const auto& label_set : record.semantic_label_sets) {
                  py::dict item;
                  item["name"] = label_set.name;
                  item["labels"] = label_set.labels;
                  semantic_label_sets.append(std::move(item));
                }
                d["semantic_label_sets"] = std::move(semantic_label_sets);
                d["world_position"] =
                    py::make_tuple(record.world_position.x(), record.world_position.y(), record.world_position.z());
                d["has_world_bound"] = record.has_world_bound;
                d["world_bound_dimensions"] = py::make_tuple(record.world_bound_dimensions.x(),
                                                             record.world_bound_dimensions.y(),
                                                             record.world_bound_dimensions.z());
                if (record.mass_kg.has_value()) {
                  d["mass_kg"] = *record.mass_kg;
                } else {
                  d["mass_kg"] = py::none();
                }
                out.append(std::move(d));
              }
              return out;
            },
            py::arg("time") = 1.0)
        .def(
            "list_semantic_label_sets",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdSemantics::SemanticLabelsAPI::ReadFromPrim(stage.shared_from_this(), path)
                  .ListLabelSetNames();
            },
            py::arg("path"))
        .def(
            "read_semantic_labels",
            [](const freeusd::usd::Stage& stage, const freeusd::sdf::Path& path, const std::string& instance_name,
               double time) {
              return freeusd::usdSemantics::SemanticLabelsAPI::ReadFromPrim(stage.shared_from_this(), path)
                  .GetLabels(instance_name, time);
            },
            py::arg("path"), py::arg("instance_name"), py::arg("time") = 1.0)
        .def("list_composed_field_names", &freeusd::usd::Stage::ListComposedFieldNames)
        .def("list_composed_field_sample_times", &freeusd::usd::Stage::ListComposedFieldSampleTimes)
        .def("list_composed_relationship_names", &freeusd::usd::Stage::ListComposedRelationshipNames)
        .def("list_composed_prim_paths", &freeusd::usd::Stage::ListComposedPrimPaths)
        .def("has_default_prim", &freeusd::usd::Stage::HasDefaultPrim)
        .def(
            "default_prim_name",
            [](const freeusd::usd::Stage& s) -> py::object {
              if (!s.HasDefaultPrim()) {
                return py::none();
              }
              return py::cast(s.GetDefaultPrimName());
            })
        .def(
            "default_prim",
            [](const freeusd::usd::Stage& s) -> py::object {
              const freeusd::usd::Prim p = s.GetDefaultPrim();
              if (!p.IsValid()) {
                return py::none();
              }
              return py::cast(p);
            })
        .def(
            "start_time_code",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetStartTimeCode();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "end_time_code",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetEndTimeCode();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "time_codes_per_second",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetTimeCodesPerSecond();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "frames_per_second",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetFramesPerSecond();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "frame_precision",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetFramePrecision();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "meters_per_unit",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetMetersPerUnit();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def(
            "up_axis",
            [](const freeusd::usd::Stage& s) -> py::object {
              const auto v = s.GetUpAxis();
              return v.has_value() ? py::cast(*v) : py::none();
            })
        .def("prim_order", [](const freeusd::usd::Stage& s) { return s.GetPrimOrder(); })
        .def("children", &freeusd::usd::Stage::GetChildren)
        .def("prim_at", &freeusd::usd::Stage::GetPrimAtPath)
        .def("prim_path_in_use", &freeusd::usd::Stage::PrimPathInUse, py::arg("path"))
        .def(
            "traverse_preorder",
            [](const freeusd::usd::Stage& st, py::object visitor) {
              st.TraversePreorder([&visitor](const freeusd::usd::Prim& p) {
                py::object r = visitor(py::cast(p));
                if (r.is_none()) {
                  return true;
                }
                return py::cast<bool>(r);
              });
            },
            py::arg("visitor"));

    py::class_<freeusd::usd::Prim>(usd, "Prim")
        .def(py::init<>())
        .def("is_valid", &freeusd::usd::Prim::IsValid)
        .def("path", &freeusd::usd::Prim::GetPath)
        .def("name", &freeusd::usd::Prim::GetName)
        .def(
            "stage",
            [](const freeusd::usd::Prim& p) -> py::object {
              const auto s = std::const_pointer_cast<freeusd::usd::Stage>(p.GetStage());
              if (!s) {
                return py::none();
              }
              return py::cast(s);
            })
        .def("parent", &freeusd::usd::Prim::GetParent)
        .def("children", &freeusd::usd::Prim::GetChildren)
        .def("has_attribute", &freeusd::usd::Prim::HasAttribute)
        .def(
            "get_attribute",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) {
              return prim.GetAttribute(name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_at_time",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_at_time(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_double",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_double(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_float",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_float(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_bool",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_bool(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_int64",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_int64(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_string",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_string(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_vec3d",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_vec3d(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_vec3f",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_vec3f(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_matrix4d",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_matrix4d(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_quatd",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_quatd(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_quatf",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_quatf(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_token",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_token(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def(
            "read_field_token_array",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& name, double time) -> py::object {
              const auto st = prim.GetStage();
              if (!st) {
                return py::none();
              }
              return freeusd_py_composed_read::read_field_token_array(*st, prim.GetPath(), name, time);
            },
            py::arg("name"),
            py::arg("time") = 1.0)
        .def("list_attribute_names", &freeusd::usd::Prim::ListAttributeNames)
        .def("list_relationship_names", &freeusd::usd::Prim::ListRelationshipNames)
        .def("list_attribute_sample_times", &freeusd::usd::Prim::ListAttributeSampleTimes)
        .def("has_attribute_connection", &freeusd::usd::Prim::HasAttributeConnection)
        .def(
            "get_attribute_connection_target",
            [](const freeusd::usd::Prim& prim, const freeusd::tf::Token& attr) -> py::object {
              freeusd::sdf::Path tgt;
              if (prim.GetAttributeConnectionTarget(attr, &tgt)) {
                return py::cast(tgt);
              }
              return py::none();
            })
        .def("has_relationship", &freeusd::usd::Prim::HasRelationship)
        .def("get_relationship_targets", &freeusd::usd::Prim::GetRelationshipTargets)
        .def("get_references", &freeusd::usd::Prim::GetReferences)
        .def("has_references", &freeusd::usd::Prim::HasReferences)
        .def("get_inherits", &freeusd::usd::Prim::GetInherits)
        .def("has_inherits", &freeusd::usd::Prim::HasInherits)
        .def("get_specializes", &freeusd::usd::Prim::GetSpecializes)
        .def("has_specializes", &freeusd::usd::Prim::HasSpecializes)
        .def("get_payloads", &freeusd::usd::Prim::GetPayloads)
        .def("has_payloads", &freeusd::usd::Prim::HasPayloads)
        .def("get_prim_kind", &freeusd::usd::Prim::GetPrimKind)
        .def("has_prim_kind", &freeusd::usd::Prim::HasPrimKind)
        .def("specifier_kind", &freeusd::usd::Prim::GetSpecifierKind)
        .def("authored_specifier_kind", &freeusd::usd::Prim::GetAuthoredSpecifierKind)
        .def("is_abstract", &freeusd::usd::Prim::IsAbstract)
        .def("is_instance_prim", &freeusd::usd::Prim::IsInstancePrim)
        .def("is_active", &freeusd::usd::Prim::IsActive)
        .def("has_prim_active_opinion", &freeusd::usd::Prim::HasPrimActiveOpinion)
        .def("has_custom_data_key", &freeusd::usd::Prim::HasCustomDataKey)
        .def(
            "get_custom_data",
            [](const freeusd::usd::Prim& prim, const std::string& key) -> py::object {
              freeusd::vt::Value v = prim.GetCustomData(key);
              if (v.IsEmpty()) {
                return py::none();
              }
              return py::cast(v);
            })
        .def("list_custom_data_keys", &freeusd::usd::Prim::ListCustomDataKeys)
        .def("has_variant_selection_key", &freeusd::usd::Prim::HasVariantSelectionKey)
        .def("get_variant_selection", &freeusd::usd::Prim::GetVariantSelection)
        .def("list_variant_selection_sets", &freeusd::usd::Prim::ListVariantSelectionSets)
        .def("has_variant_set", &freeusd::usd::Prim::HasVariantSet)
        .def("list_variant_set_names", &freeusd::usd::Prim::ListVariantSetNames)
        .def("list_variant_names", &freeusd::usd::Prim::ListVariantNames);
  }

  {
    auto geom = m.def_submodule("usdGeom");
    auto geom_tokens = geom.def_submodule("tokens");
#include "generated/usdGeom_tokens.inc"
    py::class_<freeusd::usdGeom::Imageable>(geom, "Imageable")
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdGeom::Imageable::prim)
        .def("compute_visibility", &freeusd::usdGeom::Imageable::ComputeVisibility, py::arg("time") = 1.0)
        .def("compute_purpose", &freeusd::usdGeom::Imageable::ComputePurpose, py::arg("time") = 1.0);
    py::class_<freeusd::usdGeom::Boundable>(geom, "Boundable")
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdGeom::Boundable::prim)
        .def("compute_local_bound", &freeusd::usdGeom::Boundable::ComputeLocalBound, py::arg("time") = 1.0)
        .def("compute_world_bound", &freeusd::usdGeom::Boundable::ComputeWorldBound, py::arg("time") = 1.0);
    py::class_<freeusd::usdGeom::TexCoord2f>(geom, "TexCoord2f")
        .def(py::init<>())
        .def_readwrite("s", &freeusd::usdGeom::TexCoord2f::s)
        .def_readwrite("t", &freeusd::usdGeom::TexCoord2f::t);

    py::class_<freeusd::usdGeom::Mesh>(geom, "Mesh")
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdGeom::Mesh::prim)
        .def("get_points", &freeusd::usdGeom::Mesh::GetPoints, py::arg("time") = 1.0)
        .def("get_face_vertex_counts", &freeusd::usdGeom::Mesh::GetFaceVertexCounts, py::arg("time") = 1.0)
        .def("get_face_vertex_indices", &freeusd::usdGeom::Mesh::GetFaceVertexIndices, py::arg("time") = 1.0)
        .def("get_display_color", &freeusd::usdGeom::Mesh::GetDisplayColor, py::arg("time") = 1.0)
        .def("get_normals", &freeusd::usdGeom::Mesh::GetNormals, py::arg("time") = 1.0)
        .def("get_primvars_st", &freeusd::usdGeom::Mesh::GetPrimvarsSt, py::arg("time") = 1.0)
        .def(
            "get_display_opacity",
            [](const freeusd::usdGeom::Mesh& mesh, double time) -> py::object {
              float opacity = 0.0f;
              if (!mesh.GetDisplayOpacity(&opacity, time)) {
                return py::none();
              }
              return py::cast(opacity);
            },
            py::arg("time") = 1.0)
        .def(
            "get_extent",
            [](const freeusd::usdGeom::Mesh& mesh, double time) -> py::object {
              freeusd::gf::Vec3f mn, mx;
              if (!mesh.GetExtent(&mn, &mx, time)) {
                return py::none();
              }
              return py::make_tuple(mn, mx);
            },
            py::arg("time") = 1.0)
        .def(
            "get_subdivision_scheme",
            [](const freeusd::usdGeom::Mesh& mesh, double time) -> py::object {
              std::string scheme;
              if (!mesh.GetSubdivisionScheme(&scheme, time)) {
                return py::none();
              }
              return py::cast(scheme);
            },
            py::arg("time") = 1.0);
    py::class_<freeusd::usdGeom::Xformable>(geom, "Xformable")
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdGeom::Xformable::prim)
        .def("compute_local_transform", &freeusd::usdGeom::Xformable::ComputeLocalTransform, py::arg("time") = 1.0)
        .def(
            "compute_local_to_world_transform",
            &freeusd::usdGeom::Xformable::ComputeLocalToWorldTransform,
            py::arg("time") = 1.0)
        .def(
            "compute_parent_to_world_transform",
            &freeusd::usdGeom::Xformable::ComputeParentToWorldTransform,
            py::arg("time") = 1.0);
  }

  {
    auto usdShade = m.def_submodule("usdShade");
    auto shade_tokens = usdShade.def_submodule("tokens");
#include "generated/usdShade_tokens.inc"

    py::class_<freeusd::usdShade::Material>(usdShade, "Material")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdShade::Material::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdShade::Material::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdShade::Material& m) { return static_cast<bool>(m); })
        .def("get_surface_shader_path", &freeusd::usdShade::Material::GetSurfaceShaderPath)
        .def("list_shader_prim_paths", &freeusd::usdShade::Material::ListShaderPrimPaths);

    py::class_<freeusd::usdShade::Shader>(usdShade, "Shader")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdShade::Shader::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdShade::Shader::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdShade::Shader& s) { return static_cast<bool>(s); })
        .def("get_shader_id", &freeusd::usdShade::Shader::GetShaderId)
        .def(
            "get_input",
            [](const freeusd::usdShade::Shader& shader, const freeusd::tf::Token& name, double time) {
              return shader.GetInput(name, time);
            },
            py::arg("input_name"),
            py::arg("time") = 1.0)
        .def(
            "get_diffuse_color",
            [&](const freeusd::usdShade::Shader& shader, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!shader.GetDiffuseColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_metallic",
            [&](const freeusd::usdShade::Shader& shader, double time) -> py::object {
              float v = 0.0f;
              if (!shader.GetMetallic(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_roughness",
            [&](const freeusd::usdShade::Shader& shader, double time) -> py::object {
              float v = 0.0f;
              if (!shader.GetRoughness(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_opacity",
            [&](const freeusd::usdShade::Shader& shader, double time) -> py::object {
              float v = 0.0f;
              if (!shader.GetOpacity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_input_asset_path",
            [&](const freeusd::usdShade::Shader& shader, const freeusd::tf::Token& input_name, double time) -> py::object {
              std::string path;
              if (!shader.GetInputAssetPath(input_name, &path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("input_name"),
            py::arg("time") = 1.0);

    py::class_<freeusd::usdShade::PreviewSurface>(usdShade, "PreviewSurface")
        .def(py::init<>())
        .def(py::init<const freeusd::usdShade::Shader&>(), py::arg("shader"))
        .def_readonly("shader", &freeusd::usdShade::PreviewSurface::shader)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdShade::PreviewSurface::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdShade::PreviewSurface& p) { return static_cast<bool>(p); })
        .def("is_preview_surface", &freeusd::usdShade::PreviewSurface::IsPreviewSurface)
        .def(
            "get_diffuse_color",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!preview.GetDiffuseColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_emissive_color",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!preview.GetEmissiveColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_metallic",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              float v = 0.0f;
              if (!preview.GetMetallic(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_roughness",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              float v = 0.0f;
              if (!preview.GetRoughness(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_opacity",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              float v = 0.0f;
              if (!preview.GetOpacity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_diffuse_texture_asset_path",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              std::string path;
              if (!preview.GetDiffuseTextureAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_normal_texture_asset_path",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              std::string path;
              if (!preview.GetNormalTextureAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_occlusion_texture_asset_path",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              std::string path;
              if (!preview.GetOcclusionTextureAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_metallic_texture_asset_path",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              std::string path;
              if (!preview.GetMetallicTextureAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_roughness_texture_asset_path",
            [&](const freeusd::usdShade::PreviewSurface& preview, double time) -> py::object {
              std::string path;
              if (!preview.GetRoughnessTextureAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0);
  }

  {
    auto usdLux = m.def_submodule("usdLux");
    auto lux_tokens = usdLux.def_submodule("tokens");
#include "generated/usdLux_tokens.inc"

    py::class_<freeusd::usdLux::DistantLight>(usdLux, "DistantLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::DistantLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::DistantLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::DistantLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::DistantLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::DistantLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_angle",
            [](const freeusd::usdLux::DistantLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetAngle(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdLux::SphereLight>(usdLux, "SphereLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::SphereLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::SphereLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::SphereLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::SphereLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::SphereLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_radius",
            [](const freeusd::usdLux::SphereLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetRadius(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdLux::RectLight>(usdLux, "RectLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::RectLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::RectLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::RectLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::RectLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::RectLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_width",
            [](const freeusd::usdLux::RectLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetWidth(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_height",
            [](const freeusd::usdLux::RectLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetHeight(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdLux::DiskLight>(usdLux, "DiskLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::DiskLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::DiskLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::DiskLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::DiskLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::DiskLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_radius",
            [](const freeusd::usdLux::DiskLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetRadius(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdLux::CylinderLight>(usdLux, "CylinderLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::CylinderLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::CylinderLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::CylinderLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::CylinderLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::CylinderLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_length",
            [](const freeusd::usdLux::CylinderLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetLength(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_radius",
            [](const freeusd::usdLux::CylinderLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetRadius(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdLux::DomeLight>(usdLux, "DomeLight")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdLux::DomeLight::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdLux::DomeLight::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdLux::DomeLight& l) { return static_cast<bool>(l); })
        .def(
            "get_intensity",
            [](const freeusd::usdLux::DomeLight& light, double time) -> py::object {
              float v = 0.0f;
              if (!light.GetIntensity(&v, time)) {
                return py::none();
              }
              return py::cast(v);
            },
            py::arg("time") = 1.0)
        .def(
            "get_color",
            [](const freeusd::usdLux::DomeLight& light, double time) -> py::object {
              freeusd::gf::Vec3f c{};
              if (!light.GetColor(&c, time)) {
                return py::none();
              }
              return py::cast(c);
            },
            py::arg("time") = 1.0)
        .def(
            "get_texture_file_asset_path",
            [&](const freeusd::usdLux::DomeLight& light, double time) -> py::object {
              std::string path;
              if (!light.GetTextureFileAssetPath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_texture_format",
            [&](const freeusd::usdLux::DomeLight& light, double time) -> py::object {
              std::string format;
              if (!light.GetTextureFormat(&format, time)) {
                return py::none();
              }
              return py::cast(format);
            },
            py::arg("time") = 1.0);
  }

  {
    auto usdPhysics = m.def_submodule("usdPhysics");
    auto physics_tokens = usdPhysics.def_submodule("tokens");
#include "generated/usdPhysics_tokens.inc"

    py::class_<freeusd::usdPhysics::PhysicsScene>(usdPhysics, "PhysicsScene")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdPhysics::PhysicsScene::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdPhysics::PhysicsScene::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdPhysics::PhysicsScene& scene) { return static_cast<bool>(scene); })
        .def("is_physics_scene", &freeusd::usdPhysics::PhysicsScene::IsPhysicsScene)
        .def(
            "get_gravity_direction",
            [](const freeusd::usdPhysics::PhysicsScene& scene, double time) -> py::object {
              freeusd::gf::Vec3f dir{};
              if (!scene.GetGravityDirection(&dir, time)) {
                return py::none();
              }
              return py::cast(dir);
            },
            py::arg("time") = 1.0)
        .def(
            "get_gravity_magnitude",
            [](const freeusd::usdPhysics::PhysicsScene& scene, double time) -> py::object {
              float magnitude = 0.0f;
              if (!scene.GetGravityMagnitude(&magnitude, time)) {
                return py::none();
              }
              return py::cast(magnitude);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdPhysics::RigidBodyAPI>(usdPhysics, "RigidBodyAPI")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdPhysics::RigidBodyAPI::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdPhysics::RigidBodyAPI::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdPhysics::RigidBodyAPI& body) { return static_cast<bool>(body); })
        .def("is_rigid_body_api", &freeusd::usdPhysics::RigidBodyAPI::IsRigidBodyAPI)
        .def(
            "get_mass",
            [](const freeusd::usdPhysics::RigidBodyAPI& body, double time) -> py::object {
              float mass = 0.0f;
              if (!body.GetMass(&mass, time)) {
                return py::none();
              }
              return py::cast(mass);
            },
            py::arg("time") = 1.0)
        .def(
            "get_kinematic_enabled",
            [](const freeusd::usdPhysics::RigidBodyAPI& body, double time) -> py::object {
              bool enabled = false;
              if (!body.GetKinematicEnabled(&enabled, time)) {
                return py::none();
              }
              return py::cast(enabled);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdPhysics::CollisionAPI>(usdPhysics, "CollisionAPI")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdPhysics::CollisionAPI::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdPhysics::CollisionAPI::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdPhysics::CollisionAPI& collider) { return static_cast<bool>(collider); })
        .def("is_collision_api", &freeusd::usdPhysics::CollisionAPI::IsCollisionAPI)
        .def(
            "get_collision_enabled",
            [](const freeusd::usdPhysics::CollisionAPI& collider, double time) -> py::object {
              bool enabled = false;
              if (!collider.GetCollisionEnabled(&enabled, time)) {
                return py::none();
              }
              return py::cast(enabled);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdPhysics::MassAPI>(usdPhysics, "MassAPI")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdPhysics::MassAPI::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdPhysics::MassAPI::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdPhysics::MassAPI& mass) { return static_cast<bool>(mass); })
        .def("is_mass_api", &freeusd::usdPhysics::MassAPI::IsMassAPI)
        .def(
            "get_density",
            [](const freeusd::usdPhysics::MassAPI& mass, double time) -> py::object {
              float density = 0.0f;
              if (!mass.GetDensity(&density, time)) {
                return py::none();
              }
              return py::cast(density);
            },
            py::arg("time") = 1.0)
        .def(
            "get_center_of_mass",
            [](const freeusd::usdPhysics::MassAPI& mass, double time) -> py::object {
              freeusd::gf::Vec3f com{};
              if (!mass.GetCenterOfMass(&com, time)) {
                return py::none();
              }
              return py::cast(com);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdPhysics::FixedJoint>(usdPhysics, "FixedJoint")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdPhysics::FixedJoint::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdPhysics::FixedJoint::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdPhysics::FixedJoint& joint) { return static_cast<bool>(joint); })
        .def("is_fixed_joint", &freeusd::usdPhysics::FixedJoint::IsFixedJoint)
        .def(
            "get_body0",
            [](const freeusd::usdPhysics::FixedJoint& joint) -> py::object {
              freeusd::sdf::Path path;
              if (!joint.GetBody0(&path)) {
                return py::none();
              }
              return py::cast(path);
            })
        .def(
            "get_body1",
            [](const freeusd::usdPhysics::FixedJoint& joint) -> py::object {
              freeusd::sdf::Path path;
              if (!joint.GetBody1(&path)) {
                return py::none();
              }
              return py::cast(path);
            })
        .def(
            "get_joint_enabled",
            [](const freeusd::usdPhysics::FixedJoint& joint, double time) -> py::object {
              bool enabled = false;
              if (!joint.GetJointEnabled(&enabled, time)) {
                return py::none();
              }
              return py::cast(enabled);
            },
            py::arg("time") = 1.0);
  }

  {
    auto usdVol = m.def_submodule("usdVol");
    auto vol_tokens = usdVol.def_submodule("tokens");
#include "generated/usdVol_tokens.inc"

    py::class_<freeusd::usdVol::OpenVDBAsset>(usdVol, "OpenVDBAsset")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdVol::OpenVDBAsset::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdVol::OpenVDBAsset::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdVol::OpenVDBAsset& asset) { return static_cast<bool>(asset); })
        .def("is_open_vdb_asset", &freeusd::usdVol::OpenVDBAsset::IsOpenVDBAsset)
        .def(
            "get_file_path",
            [](const freeusd::usdVol::OpenVDBAsset& asset, double time) -> py::object {
              std::string path;
              if (!asset.GetFilePath(&path, time)) {
                return py::none();
              }
              return py::cast(path);
            },
            py::arg("time") = 1.0)
        .def(
            "get_field_name",
            [](const freeusd::usdVol::OpenVDBAsset& asset, double time) -> py::object {
              std::string name;
              if (!asset.GetFieldName(&name, time)) {
                return py::none();
              }
              return py::cast(name);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdVol::Volume>(usdVol, "Volume")
        .def(py::init<>())
        .def(py::init<freeusd::usd::Prim>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdVol::Volume::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdVol::Volume::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdVol::Volume& volume) { return static_cast<bool>(volume); })
        .def("is_volume", &freeusd::usdVol::Volume::IsVolume)
        .def("get_field_relationship_targets", &freeusd::usdVol::Volume::GetFieldRelationshipTargets)
        .def("get_open_vdb_field_assets", &freeusd::usdVol::Volume::GetOpenVDBFieldAssets);
  }

  {
    auto usdSkel = m.def_submodule("usdSkel");
    auto skel_tokens = usdSkel.def_submodule("tokens");
#include "generated/usdSkel_tokens.inc"

    auto gltf_mapping = usdSkel.def_submodule("gltf_mapping");
    gltf_mapping.def("build_joint_parent_indices", &freeusd::usdSkel::BuildJointParentIndices, py::arg("joint_names"));
    gltf_mapping.def(
        "accumulate_world_transforms",
        [](const std::vector<int>& parents, const std::vector<freeusd::gf::Matrix4d>& locals) -> py::list {
          py::list rows;
          for (const freeusd::gf::Matrix4d& m : freeusd::usdSkel::AccumulateWorldTransforms(parents, locals)) {
            rows.append(py::cast(std::vector<double>(m.m.begin(), m.m.end())));
          }
          return rows;
        },
        py::arg("parent_indices"),
        py::arg("local_transforms"));
    gltf_mapping.def(
        "compute_world_bind_matrices",
        [](const std::vector<int>& parents, const std::vector<freeusd::gf::Matrix4d>& locals) -> py::list {
          py::list rows;
          for (const freeusd::gf::Matrix4d& m : freeusd::usdSkel::ComputeWorldBindMatrices(parents, locals)) {
            rows.append(py::cast(std::vector<double>(m.m.begin(), m.m.end())));
          }
          return rows;
        },
        py::arg("parent_indices"),
        py::arg("local_bind_transforms"));

    auto matrix4d_rows = [](const std::vector<freeusd::gf::Matrix4d>& mats) -> py::list {
      py::list rows;
      for (const freeusd::gf::Matrix4d& m : mats) {
        rows.append(py::cast(std::vector<double>(m.m.begin(), m.m.end())));
      }
      return rows;
    };

    py::class_<freeusd::usdSkel::Skeleton>(usdSkel, "Skeleton")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdSkel::Skeleton::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdSkel::Skeleton::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdSkel::Skeleton& s) { return static_cast<bool>(s); })
        .def("get_joint_names", &freeusd::usdSkel::Skeleton::GetJointNames)
        .def("get_joint_parent_indices", &freeusd::usdSkel::Skeleton::GetJointParentIndices)
        .def(
            "get_bind_transforms",
            [&](const freeusd::usdSkel::Skeleton& skel, double time) -> py::object {
              std::vector<freeusd::gf::Matrix4d> out;
              if (!skel.GetBindTransforms(&out, time)) {
                return py::none();
              }
              return matrix4d_rows(out);
            },
            py::arg("time") = 1.0)
        .def(
            "get_rest_transforms",
            [&](const freeusd::usdSkel::Skeleton& skel, double time) -> py::object {
              std::vector<freeusd::gf::Matrix4d> out;
              if (!skel.GetRestTransforms(&out, time)) {
                return py::none();
              }
              return matrix4d_rows(out);
            },
            py::arg("time") = 1.0)
        .def(
            "compute_world_bind_matrices",
            [&](const freeusd::usdSkel::Skeleton& skel, double time) { return matrix4d_rows(skel.ComputeWorldBindMatrices(time)); },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdSkel::JointTransform>(usdSkel, "JointTransform")
        .def(py::init<>())
        .def_readwrite("translation", &freeusd::usdSkel::JointTransform::translation)
        .def_readwrite("rotation", &freeusd::usdSkel::JointTransform::rotation)
        .def_readwrite("scale", &freeusd::usdSkel::JointTransform::scale)
        .def_readwrite("has_translation", &freeusd::usdSkel::JointTransform::has_translation)
        .def_readwrite("has_rotation", &freeusd::usdSkel::JointTransform::has_rotation)
        .def_readwrite("has_scale", &freeusd::usdSkel::JointTransform::has_scale);

    py::class_<freeusd::usdSkel::SkelAnimation>(usdSkel, "SkelAnimation")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdSkel::SkelAnimation::prim)
        .def("__bool__", [](const freeusd::usdSkel::SkelAnimation& a) { return static_cast<bool>(a); })
        .def("get_joint_names", &freeusd::usdSkel::SkelAnimation::GetJointNames)
        .def(
            "get_translations",
            [](const freeusd::usdSkel::SkelAnimation& anim, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!anim.GetTranslations(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("time") = 1.0)
        .def(
            "get_rotations",
            [](const freeusd::usdSkel::SkelAnimation& anim, double time) -> py::object {
              std::vector<freeusd::gf::Quatf> out;
              if (!anim.GetRotations(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Quatf& q : out) {
                rows.append(py::make_tuple(q.real, q.i, q.j, q.k));
              }
              return rows;
            },
            py::arg("time") = 1.0)
        .def(
            "get_scales",
            [](const freeusd::usdSkel::SkelAnimation& anim, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!anim.GetScales(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("time") = 1.0)
        .def("list_translation_sample_times", &freeusd::usdSkel::SkelAnimation::ListTranslationSampleTimes)
        .def("list_rotation_sample_times", &freeusd::usdSkel::SkelAnimation::ListRotationSampleTimes)
        .def("list_scale_sample_times", &freeusd::usdSkel::SkelAnimation::ListScaleSampleTimes)
        .def_static(
            "sample_joint_transform",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& anim_path,
               std::size_t joint_index, double time) -> py::object {
              freeusd::usdSkel::JointTransform sample{};
              if (!freeusd::usdSkel::SkelAnimation::SampleJointTransform(stage, anim_path, joint_index, time, &sample)) {
                return py::none();
              }
              return py::cast(sample);
            },
            py::arg("stage"),
            py::arg("anim_path"),
            py::arg("joint_index"),
            py::arg("time"));

    py::class_<freeusd::usdSkel::SkelBinding>(usdSkel, "SkelBinding")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("geom_prim"))
        .def_readonly("geom_prim", &freeusd::usdSkel::SkelBinding::geom_prim)
        .def_readwrite("skeleton_path", &freeusd::usdSkel::SkelBinding::skeleton_path)
        .def("__bool__", [](const freeusd::usdSkel::SkelBinding& b) { return static_cast<bool>(b); })
        .def_static("resolve_skeleton_path", &freeusd::usdSkel::SkelBinding::ResolveSkeletonPath, py::arg("geom"))
        .def_static(
            "read_joint_indices",
            [](const freeusd::usd::Prim& geom, double time) -> py::object {
              std::vector<int> out;
              if (!freeusd::usdSkel::SkelBinding::ReadJointIndices(geom, &out, time)) {
                return py::none();
              }
              return py::cast(out);
            },
            py::arg("geom"),
            py::arg("time") = 1.0)
        .def_static(
            "read_joint_weights",
            [](const freeusd::usd::Prim& geom, double time) -> py::object {
              std::vector<float> out;
              if (!freeusd::usdSkel::SkelBinding::ReadJointWeights(geom, &out, time)) {
                return py::none();
              }
              return py::cast(out);
            },
            py::arg("geom"),
            py::arg("time") = 1.0)
        .def_static("validate_influence_counts", &freeusd::usdSkel::SkelBinding::ValidateInfluenceCounts,
                    py::arg("indices"), py::arg("weights"), py::arg("influences_per_point") = 4)
        .def_static("read_from_geom_prim", &freeusd::usdSkel::SkelBinding::ReadFromGeomPrim, py::arg("geom"),
                    py::arg("time") = 1.0);

    py::class_<freeusd::usdSkel::SkelRoot>(usdSkel, "SkelRoot")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdSkel::SkelRoot::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdSkel::SkelRoot::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdSkel::SkelRoot& r) { return static_cast<bool>(r); })
        .def("find_skeleton_path", &freeusd::usdSkel::SkelRoot::FindSkeletonPath)
        .def("get_animation_source_path", &freeusd::usdSkel::SkelRoot::GetAnimationSourcePath)
        .def("get_skeleton", &freeusd::usdSkel::SkelRoot::GetSkeleton)
        .def("find_bound_geom_paths", &freeusd::usdSkel::SkelRoot::FindBoundGeomPaths)
        .def("get_animation_source", &freeusd::usdSkel::SkelRoot::GetAnimationSource);

    py::class_<freeusd::usdSkel::BlendShape>(usdSkel, "BlendShape")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("prim"))
        .def_readonly("prim", &freeusd::usdSkel::BlendShape::prim)
        .def_static(
            "read_from_prim",
            [](const std::shared_ptr<const freeusd::usd::Stage>& stage, const freeusd::sdf::Path& path) {
              return freeusd::usdSkel::BlendShape::ReadFromPrim(stage, path);
            },
            py::arg("stage"),
            py::arg("path"))
        .def("__bool__", [](const freeusd::usdSkel::BlendShape& s) { return static_cast<bool>(s); })
        .def(
            "get_offsets",
            [](const freeusd::usdSkel::BlendShape& shape, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!shape.GetOffsets(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("time") = 1.0)
        .def(
            "get_point_indices",
            [](const freeusd::usdSkel::BlendShape& shape, double time) -> py::object {
              std::vector<int> out;
              if (!shape.GetPointIndices(&out, time)) {
                return py::none();
              }
              return py::cast(out);
            },
            py::arg("time") = 1.0);

    py::class_<freeusd::usdSkel::SkelBlendShapes>(usdSkel, "SkelBlendShapes")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("geom_prim"))
        .def_readonly("geom_prim", &freeusd::usdSkel::SkelBlendShapes::geom_prim)
        .def_readonly("blend_shape_tokens", &freeusd::usdSkel::SkelBlendShapes::blend_shape_tokens)
        .def_readonly("target_paths", &freeusd::usdSkel::SkelBlendShapes::target_paths)
        .def_static("read_from_geom_prim", &freeusd::usdSkel::SkelBlendShapes::ReadFromGeomPrim, py::arg("geom"))
        .def("__bool__", [](const freeusd::usdSkel::SkelBlendShapes& b) { return static_cast<bool>(b); })
        .def(
            "get_weights",
            [](const freeusd::usdSkel::SkelBlendShapes& binding, double time) -> py::object {
              std::vector<float> out;
              if (!binding.GetWeights(&out, time)) {
                return py::none();
              }
              return py::cast(out);
            },
            py::arg("time") = 1.0)
        .def("resolve_targets", &freeusd::usdSkel::SkelBlendShapes::ResolveTargets);

    py::class_<freeusd::usdSkel::MorphTargetBinding>(usdSkel, "MorphTargetBinding")
        .def(py::init<>())
        .def_readwrite("token", &freeusd::usdSkel::MorphTargetBinding::token)
        .def_readwrite("target_path", &freeusd::usdSkel::MorphTargetBinding::target_path)
        .def_readwrite("weight", &freeusd::usdSkel::MorphTargetBinding::weight);

    py::class_<freeusd::usdSkel::MorphTargets>(usdSkel, "MorphTargets")
        .def(py::init<>())
        .def(py::init<const freeusd::usd::Prim&>(), py::arg("geom_prim"))
        .def_readonly("geom_prim", &freeusd::usdSkel::MorphTargets::geom_prim)
        .def_static("read_from_geom_prim", &freeusd::usdSkel::MorphTargets::ReadFromGeomPrim, py::arg("geom"))
        .def("__bool__", [](const freeusd::usdSkel::MorphTargets& m) { return static_cast<bool>(m); })
        .def("get_blend_shape_tokens", &freeusd::usdSkel::MorphTargets::GetBlendShapeTokens)
        .def("get_blend_shape_target_paths", &freeusd::usdSkel::MorphTargets::GetBlendShapeTargetPaths)
        .def(
            "get_weights",
            [](const freeusd::usdSkel::MorphTargets& morphs, double time) -> py::object {
              std::vector<float> out;
              if (!morphs.GetWeights(&out, time)) {
                return py::none();
              }
              return py::cast(out);
            },
            py::arg("time") = 1.0)
        .def(
            "get_base_points",
            [](const freeusd::usdSkel::MorphTargets& morphs, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!morphs.GetBasePoints(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("time") = 1.0)
        .def(
            "resolve_bindings",
            [](const freeusd::usdSkel::MorphTargets& morphs, const std::shared_ptr<const freeusd::usd::Stage>& stage,
               double time) { return morphs.ResolveBindings(stage, time); },
            py::arg("stage"),
            py::arg("time") = 1.0)
        .def(
            "load_blend_shapes",
            [](const freeusd::usdSkel::MorphTargets& morphs, const std::shared_ptr<const freeusd::usd::Stage>& stage,
               double time) { return morphs.LoadBlendShapes(stage, time); },
            py::arg("stage"),
            py::arg("time") = 1.0)
        .def(
            "apply_to_points",
            [](const freeusd::usdSkel::MorphTargets& morphs, const std::shared_ptr<const freeusd::usd::Stage>& stage,
               const std::vector<freeusd::gf::Vec3f>& base_points, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!morphs.ApplyToPoints(stage, base_points, &out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("stage"),
            py::arg("base_points"),
            py::arg("time") = 1.0)
        .def(
            "evaluate_points",
            [](const freeusd::usdSkel::MorphTargets& morphs, double time) -> py::object {
              std::vector<freeusd::gf::Vec3f> out;
              if (!morphs.EvaluatePoints(&out, time)) {
                return py::none();
              }
              py::list rows;
              for (const freeusd::gf::Vec3f& v : out) {
                rows.append(py::make_tuple(v.x(), v.y(), v.z()));
              }
              return rows;
            },
            py::arg("time") = 1.0);

    usdSkel.def(
        "apply_morph_targets_to_points",
        [](const std::vector<freeusd::gf::Vec3f>& base_points, const std::vector<freeusd::usdSkel::BlendShape>& shapes,
           const std::vector<float>& weights, double time) -> py::object {
          std::vector<freeusd::gf::Vec3f> out;
          if (!freeusd::usdSkel::ApplyMorphTargetsToPoints(base_points, shapes, weights, &out, time)) {
            return py::none();
          }
          py::list rows;
          for (const freeusd::gf::Vec3f& v : out) {
            rows.append(py::make_tuple(v.x(), v.y(), v.z()));
          }
          return rows;
        },
        py::arg("base_points"),
        py::arg("blend_shapes"),
        py::arg("weights"),
        py::arg("time") = 1.0);

    auto matrix4d_from_py_rows = [](const py::list& rows) -> std::vector<freeusd::gf::Matrix4d> {
      std::vector<freeusd::gf::Matrix4d> mats;
      mats.reserve(rows.size());
      for (py::handle h : rows) {
        freeusd::gf::Matrix4d m{};
        if (py::isinstance<freeusd::gf::Matrix4d>(h)) {
          m = h.cast<freeusd::gf::Matrix4d>();
        } else {
          const std::vector<double> vals = py::cast<std::vector<double>>(h);
          for (std::size_t i = 0; i < 16 && i < vals.size(); ++i) {
            m.m[i] = vals[i];
          }
        }
        mats.push_back(m);
      }
      return mats;
    };

    usdSkel.def(
        "compute_skinning_matrices",
        [matrix4d_from_py_rows](const py::list& joint_world, const py::list& inverse_bind) -> py::object {
          const std::vector<freeusd::gf::Matrix4d> world = matrix4d_from_py_rows(joint_world);
          const std::vector<freeusd::gf::Matrix4d> bind = matrix4d_from_py_rows(inverse_bind);
          std::vector<freeusd::gf::Matrix4d> palette;
          if (!freeusd::usdSkel::ComputeSkinningMatrices(world, bind, &palette)) {
            return py::none();
          }
          py::list rows;
          for (const freeusd::gf::Matrix4d& m : palette) {
            rows.append(py::cast(m.m));
          }
          return rows;
        },
        py::arg("joint_world_matrices"), py::arg("inverse_bind_matrices"));

    usdSkel.def(
        "deform_points_with_skeleton",
        [&](const std::vector<freeusd::gf::Vec3f>& points, const std::vector<int>& joint_indices,
            const std::vector<float>& joint_weights, std::size_t influences_per_point, const py::list& joint_world,
            const py::list& inverse_bind) -> py::object {
          const std::vector<freeusd::gf::Matrix4d> world = matrix4d_from_py_rows(joint_world);
          const std::vector<freeusd::gf::Matrix4d> bind = matrix4d_from_py_rows(inverse_bind);
          std::vector<freeusd::gf::Vec3f> out;
          if (!freeusd::usdSkel::DeformPointsWithSkeleton(points, joint_indices, joint_weights, influences_per_point,
                                                          world, bind, nullptr, &out)) {
            return py::none();
          }
          py::list rows;
          for (const freeusd::gf::Vec3f& v : out) {
            rows.append(py::make_tuple(v.x(), v.y(), v.z()));
          }
          return rows;
        },
        py::arg("points"), py::arg("joint_indices"), py::arg("joint_weights"), py::arg("influences_per_point"),
        py::arg("joint_world_matrices"), py::arg("inverse_bind_matrices"));

    usdSkel.def(
        "build_joint_world_matrices_from_animation",
        [](const freeusd::usdSkel::Skeleton& skeleton, const freeusd::usdSkel::SkelAnimation& animation, double time) {
          std::vector<freeusd::gf::Matrix4d> world;
          if (!freeusd::usdSkel::BuildJointWorldMatricesFromAnimation(skeleton, animation, time, &world)) {
            return std::vector<freeusd::gf::Matrix4d>{};
          }
          return world;
        },
        py::arg("skeleton"), py::arg("animation"), py::arg("time"));
  }

  {
    auto usdMedia = m.def_submodule("usdMedia");
    auto media_tokens = usdMedia.def_submodule("tokens");
#include "generated/usdMedia_tokens.inc"
  }

  {
    auto usdRender = m.def_submodule("usdRender");
    auto render_tokens = usdRender.def_submodule("tokens");
#include "generated/usdRender_tokens.inc"
  }

  {
    auto usdRi = m.def_submodule("usdRi");
    auto ri_tokens = usdRi.def_submodule("tokens");
#include "generated/usdRi_tokens.inc"
  }

  {
    auto usdHydra = m.def_submodule("usdHydra");
    auto hydra_tokens = usdHydra.def_submodule("tokens");
#include "generated/usdHydra_tokens.inc"
  }

  {
    auto usdMtlx = m.def_submodule("usdMtlx");
    auto mtlx_tokens = usdMtlx.def_submodule("tokens");
#include "generated/usdMtlx_tokens.inc"
  }

  {
    auto usdProc = m.def_submodule("usdProc");
    auto proc_tokens = usdProc.def_submodule("tokens");
#include "generated/usdProc_tokens.inc"
  }

  {
    auto usdSemantics = m.def_submodule("usdSemantics");
    auto semantics_tokens = usdSemantics.def_submodule("tokens");
#include "generated/usdSemantics_tokens.inc"
  }

  {
    auto usdUI = m.def_submodule("usdUI");
    auto ui_tokens = usdUI.def_submodule("tokens");
#include "generated/usdUI_tokens.inc"
  }

  {
    auto usdUtils = m.def_submodule("usdUtils");
    usdUtils.doc() = "UsdUtils-shaped utilities (clean-room; narrow stage flattening helper plus option flags).";
    py::enum_<freeusd::usdUtils::EngineRuntimeMode>(usdUtils, "EngineRuntimeMode")
        .value("pre_baked_assets_only", freeusd::usdUtils::EngineRuntimeMode::PreBakedAssetsOnly)
        .value("hybrid_metadata", freeusd::usdUtils::EngineRuntimeMode::HybridMetadata)
        .value("experimental_live_stage", freeusd::usdUtils::EngineRuntimeMode::ExperimentalLiveStage);
    py::class_<freeusd::usdUtils::EngineSceneNode>(usdUtils, "EngineSceneNode")
        .def(py::init<>())
        .def_readwrite("path", &freeusd::usdUtils::EngineSceneNode::path)
        .def_readwrite("name", &freeusd::usdUtils::EngineSceneNode::name)
        .def_readwrite("prim_kind", &freeusd::usdUtils::EngineSceneNode::prim_kind)
        .def_readwrite("has_prim_kind", &freeusd::usdUtils::EngineSceneNode::has_prim_kind)
        .def_readwrite("active", &freeusd::usdUtils::EngineSceneNode::active)
        .def_readwrite("has_prim_active_opinion", &freeusd::usdUtils::EngineSceneNode::has_prim_active_opinion)
        .def_readwrite("visible", &freeusd::usdUtils::EngineSceneNode::visible)
        .def_readwrite("has_references", &freeusd::usdUtils::EngineSceneNode::has_references)
        .def_readwrite("has_payloads", &freeusd::usdUtils::EngineSceneNode::has_payloads)
        .def_readwrite("has_inherits", &freeusd::usdUtils::EngineSceneNode::has_inherits)
        .def_readwrite("has_specializes", &freeusd::usdUtils::EngineSceneNode::has_specializes)
        .def_readwrite("has_variant_selections", &freeusd::usdUtils::EngineSceneNode::has_variant_selections)
        .def_readwrite("has_variant_sets", &freeusd::usdUtils::EngineSceneNode::has_variant_sets)
        .def_readwrite("has_time_samples", &freeusd::usdUtils::EngineSceneNode::has_time_samples)
        .def_readwrite("local_transform", &freeusd::usdUtils::EngineSceneNode::local_transform)
        .def_readwrite("local_to_world_transform", &freeusd::usdUtils::EngineSceneNode::local_to_world_transform)
        .def_readwrite("local_bound", &freeusd::usdUtils::EngineSceneNode::local_bound)
        .def_readwrite("world_bound", &freeusd::usdUtils::EngineSceneNode::world_bound)
        .def_readwrite("purpose", &freeusd::usdUtils::EngineSceneNode::purpose)
        .def_readwrite("composed_field_names", &freeusd::usdUtils::EngineSceneNode::composed_field_names)
        .def_readwrite("composed_relationship_names",
                       &freeusd::usdUtils::EngineSceneNode::composed_relationship_names)
        .def_readwrite("custom_data_keys", &freeusd::usdUtils::EngineSceneNode::custom_data_keys)
        .def_readwrite("variant_selection_sets", &freeusd::usdUtils::EngineSceneNode::variant_selection_sets)
        .def_readwrite("variant_set_names", &freeusd::usdUtils::EngineSceneNode::variant_set_names)
        .def_readwrite("child_paths", &freeusd::usdUtils::EngineSceneNode::child_paths)
        .def_readwrite("has_skel_binding", &freeusd::usdUtils::EngineSceneNode::has_skel_binding)
        .def_readwrite("skel_skeleton_path", &freeusd::usdUtils::EngineSceneNode::skel_skeleton_path)
        .def_readwrite("has_blend_shapes", &freeusd::usdUtils::EngineSceneNode::has_blend_shapes)
        .def_readwrite("blend_shape_tokens", &freeusd::usdUtils::EngineSceneNode::blend_shape_tokens)
        .def_readwrite("has_material_binding", &freeusd::usdUtils::EngineSceneNode::has_material_binding)
        .def_readwrite("material_path", &freeusd::usdUtils::EngineSceneNode::material_path)
        .def_readwrite("has_lux_light", &freeusd::usdUtils::EngineSceneNode::has_lux_light)
        .def_readwrite("lux_light_type", &freeusd::usdUtils::EngineSceneNode::lux_light_type)
        .def_readwrite("has_preview_surface_textures",
                       &freeusd::usdUtils::EngineSceneNode::has_preview_surface_textures)
        .def_readwrite("has_physics_scene", &freeusd::usdUtils::EngineSceneNode::has_physics_scene)
        .def_readwrite("has_rigid_body_api", &freeusd::usdUtils::EngineSceneNode::has_rigid_body_api)
        .def_readwrite("has_collision_api", &freeusd::usdUtils::EngineSceneNode::has_collision_api)
        .def_readwrite("has_physics_fixed_joint", &freeusd::usdUtils::EngineSceneNode::has_physics_fixed_joint)
        .def_readwrite("physics_fixed_joint_body0",
                       &freeusd::usdUtils::EngineSceneNode::physics_fixed_joint_body0)
        .def_readwrite("physics_fixed_joint_body1",
                       &freeusd::usdUtils::EngineSceneNode::physics_fixed_joint_body1)
        .def_readwrite("has_open_vdb_asset", &freeusd::usdUtils::EngineSceneNode::has_open_vdb_asset)
        .def_readwrite("open_vdb_file_path", &freeusd::usdUtils::EngineSceneNode::open_vdb_file_path)
        .def_readwrite("open_vdb_field_name", &freeusd::usdUtils::EngineSceneNode::open_vdb_field_name)
        .def_readwrite("has_volume", &freeusd::usdUtils::EngineSceneNode::has_volume)
        .def_readwrite("volume_field_asset_paths", &freeusd::usdUtils::EngineSceneNode::volume_field_asset_paths)
        .def_readwrite("semantic_label_set_names", &freeusd::usdUtils::EngineSceneNode::semantic_label_set_names)
        .def_readwrite("has_semantic_labels", &freeusd::usdUtils::EngineSceneNode::has_semantic_labels);
    py::class_<freeusd::usdUtils::EngineSceneSnapshot>(usdUtils, "EngineSceneSnapshot")
        .def(py::init<>())
        .def_readwrite("root_identifier", &freeusd::usdUtils::EngineSceneSnapshot::root_identifier)
        .def_readwrite("pseudo_root_path", &freeusd::usdUtils::EngineSceneSnapshot::pseudo_root_path)
        .def_readwrite("default_prim_name", &freeusd::usdUtils::EngineSceneSnapshot::default_prim_name)
        .def_readwrite("start_time_code", &freeusd::usdUtils::EngineSceneSnapshot::start_time_code)
        .def_readwrite("end_time_code", &freeusd::usdUtils::EngineSceneSnapshot::end_time_code)
        .def_readwrite("time_codes_per_second", &freeusd::usdUtils::EngineSceneSnapshot::time_codes_per_second)
        .def_readwrite("frames_per_second", &freeusd::usdUtils::EngineSceneSnapshot::frames_per_second)
        .def_readwrite("frame_precision", &freeusd::usdUtils::EngineSceneSnapshot::frame_precision)
        .def_readwrite("meters_per_unit", &freeusd::usdUtils::EngineSceneSnapshot::meters_per_unit)
        .def_readwrite("up_axis", &freeusd::usdUtils::EngineSceneSnapshot::up_axis)
        .def_readwrite("prim_order", &freeusd::usdUtils::EngineSceneSnapshot::prim_order)
        .def_readwrite("nodes", &freeusd::usdUtils::EngineSceneSnapshot::nodes)
        .def_readwrite("skel_bound_geom_paths", &freeusd::usdUtils::EngineSceneSnapshot::skel_bound_geom_paths)
        .def_readwrite("blend_shape_geom_paths", &freeusd::usdUtils::EngineSceneSnapshot::blend_shape_geom_paths)
        .def_readwrite("skel_root_paths", &freeusd::usdUtils::EngineSceneSnapshot::skel_root_paths)
        .def_readwrite("skel_animation_paths", &freeusd::usdUtils::EngineSceneSnapshot::skel_animation_paths)
        .def_readwrite("material_bound_geom_paths",
                       &freeusd::usdUtils::EngineSceneSnapshot::material_bound_geom_paths)
        .def_readwrite("material_paths", &freeusd::usdUtils::EngineSceneSnapshot::material_paths)
        .def_readwrite("preview_surface_shader_paths",
                       &freeusd::usdUtils::EngineSceneSnapshot::preview_surface_shader_paths)
        .def_readwrite("preview_surface_textured_shader_paths",
                       &freeusd::usdUtils::EngineSceneSnapshot::preview_surface_textured_shader_paths)
        .def_readwrite("lux_light_paths", &freeusd::usdUtils::EngineSceneSnapshot::lux_light_paths)
        .def_readwrite("composed_kind_prim_paths", &freeusd::usdUtils::EngineSceneSnapshot::composed_kind_prim_paths)
        .def_readwrite("physics_scene_paths", &freeusd::usdUtils::EngineSceneSnapshot::physics_scene_paths)
        .def_readwrite("rigid_body_api_paths", &freeusd::usdUtils::EngineSceneSnapshot::rigid_body_api_paths)
        .def_readwrite("collision_api_paths", &freeusd::usdUtils::EngineSceneSnapshot::collision_api_paths)
        .def_readwrite("physics_fixed_joint_paths",
                       &freeusd::usdUtils::EngineSceneSnapshot::physics_fixed_joint_paths)
        .def_readwrite("open_vdb_asset_paths", &freeusd::usdUtils::EngineSceneSnapshot::open_vdb_asset_paths)
        .def_readwrite("volume_paths", &freeusd::usdUtils::EngineSceneSnapshot::volume_paths)
        .def_readwrite("semantic_label_prim_paths",
                       &freeusd::usdUtils::EngineSceneSnapshot::semantic_label_prim_paths);
    py::class_<freeusd::usdUtils::EnginePrimEditorView>(usdUtils, "EnginePrimEditorView")
        .def(py::init<>())
        .def_readwrite("path", &freeusd::usdUtils::EnginePrimEditorView::path)
        .def_readwrite("composed_field_names", &freeusd::usdUtils::EnginePrimEditorView::composed_field_names)
        .def_readwrite("attribute_sample_times", &freeusd::usdUtils::EnginePrimEditorView::attribute_sample_times)
        .def_readwrite("composed_relationship_names",
                       &freeusd::usdUtils::EnginePrimEditorView::composed_relationship_names)
        .def_readwrite("relationship_targets", &freeusd::usdUtils::EnginePrimEditorView::relationship_targets)
        .def_readwrite("custom_data_keys", &freeusd::usdUtils::EnginePrimEditorView::custom_data_keys)
        .def_readwrite("variant_selection_sets", &freeusd::usdUtils::EnginePrimEditorView::variant_selection_sets)
        .def_readwrite("variant_set_names", &freeusd::usdUtils::EnginePrimEditorView::variant_set_names);
    py::class_<freeusd::usdUtils::EngineRuntimeSupportReport>(usdUtils, "EngineRuntimeSupportReport")
        .def(py::init<>())
        .def_readwrite("recommended_mode", &freeusd::usdUtils::EngineRuntimeSupportReport::recommended_mode)
        .def_readwrite("uses_composed_layer_stack",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_composed_layer_stack)
        .def_readwrite("uses_references", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_references)
        .def_readwrite("uses_payloads", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_payloads)
        .def_readwrite("uses_inherits", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_inherits)
        .def_readwrite("uses_specializes", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_specializes)
        .def_readwrite("uses_variant_selection", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_variant_selection)
        .def_readwrite("uses_variant_sets", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_variant_sets)
        .def_readwrite("uses_relocates", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_relocates)
        .def_readwrite("uses_prefix_substitutions",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_prefix_substitutions)
        .def_readwrite("uses_time_samples", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_time_samples)
        .def_readwrite("uses_relationships", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_relationships)
        .def_readwrite("uses_custom_data", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_custom_data)
        .def_readwrite("uses_attribute_connections",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_attribute_connections)
        .def_readwrite("uses_skel_bound_meshes",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_skel_bound_meshes)
        .def_readwrite("uses_blend_shapes", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_blend_shapes)
        .def_readwrite("uses_skel_animation", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_skel_animation)
        .def_readwrite("uses_material_bindings",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_material_bindings)
        .def_readwrite("uses_preview_surface", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_preview_surface)
        .def_readwrite("uses_preview_surface_textures",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_preview_surface_textures)
        .def_readwrite("uses_lux_lights", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_lux_lights)
        .def_readwrite("uses_composed_prim_kind",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_composed_prim_kind)
        .def_readwrite("uses_prim_active_opinions",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_prim_active_opinions)
        .def_readwrite("uses_kind_active_through_arcs",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_kind_active_through_arcs)
        .def_readwrite("uses_custom_data_through_arcs",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_custom_data_through_arcs)
        .def_readwrite("uses_physics_scenes", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_physics_scenes)
        .def_readwrite("uses_rigid_body_api", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_rigid_body_api)
        .def_readwrite("uses_collision_api", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_collision_api)
        .def_readwrite("uses_physics_fixed_joints",
                       &freeusd::usdUtils::EngineRuntimeSupportReport::uses_physics_fixed_joints)
        .def_readwrite("uses_open_vdb_assets", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_open_vdb_assets)
        .def_readwrite("uses_volumes", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_volumes)
        .def_readwrite("uses_semantic_labels", &freeusd::usdUtils::EngineRuntimeSupportReport::uses_semantic_labels)
        .def_readwrite("warnings", &freeusd::usdUtils::EngineRuntimeSupportReport::warnings);
    py::class_<freeusd::usdUtils::FlattenOptions>(usdUtils, "FlattenOptions")
        .def(py::init<>())
        .def_readwrite("merge_authored_layer_metadata",
                       &freeusd::usdUtils::FlattenOptions::merge_authored_layer_metadata)
        .def_readwrite("flatten_contribution_sublayers",
                       &freeusd::usdUtils::FlattenOptions::flatten_contribution_sublayers)
        .def_readwrite("preserve_relative_asset_paths",
                       &freeusd::usdUtils::FlattenOptions::preserve_relative_asset_paths);
    usdUtils.def(
        "flatten_stage_at_time",
        &freeusd::usdUtils::FlattenStageAtTime,
        py::arg("stage"),
        py::arg("time") = 1.0,
        py::arg("options") = freeusd::usdUtils::FlattenOptions{});
    usdUtils.def(
        "engine_runtime_mode_name",
        [](freeusd::usdUtils::EngineRuntimeMode mode) { return std::string(freeusd::usdUtils::EngineRuntimeModeName(mode)); },
        py::arg("mode"));
    usdUtils.def(
        "build_engine_scene_snapshot",
        &freeusd::usdUtils::BuildEngineSceneSnapshot,
        py::arg("stage"),
        py::arg("time") = 1.0);
    usdUtils.def(
        "build_engine_prim_editor_view",
        &freeusd::usdUtils::BuildEnginePrimEditorView,
        py::arg("prim"),
        py::arg("time") = 1.0);
    usdUtils.def("assess_engine_runtime_support", &freeusd::usdUtils::AssessEngineRuntimeSupport, py::arg("stage"));
  }

  {
    auto work = m.def_submodule("work");
    work.doc() = "WorkDispatcher-shaped serial dispatcher (clean-room).";
    work.def(
        "run",
        [](py::function f) {
          freeusd::work::Dispatcher::Get().Run([f]() {
            if (f) {
              f();
            }
          });
        },
        py::arg("job"));
  }

  {
    auto trace = m.def_submodule("trace");
    trace.doc() = "Lightweight trace stack (depth counter; clean-room).";
    trace.def(
        "push",
        [](const std::string& tag) {
          freeusd::trace::Collector::Get().Push(tag.empty() ? nullptr : tag.c_str());
        },
        py::arg("tag") = std::string{});
    trace.def("pop", []() { freeusd::trace::Collector::Get().Pop(); });
    trace.def("stack_depth", []() { return freeusd::trace::Collector::Get().StackDepth(); });
    trace.def("reset", []() { freeusd::trace::Collector::Get().Reset(); });
  }

  {
    auto plug = m.def_submodule("plug");
    plug.def("load_all", [] { freeusd::plug::Registry::Get().LoadAllPlugins(); });
    plug.def(
        "register_plugin_paths",
        [](std::vector<std::string> paths) { freeusd::plug::Registry::Get().RegisterPluginPaths(std::move(paths)); },
        py::arg("paths"));
    plug.def("registered_plugin_paths", []() { return freeusd::plug::Registry::Get().RegisteredPluginPaths(); });
  }
}

#include "freeusd/usdc/spline.hpp"
#include "freeusd/c/freeusd.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "freeusd/gf/matrix4d.hpp"
#include "freeusd/gf/quatd.hpp"
#include "freeusd/gf/quatf.hpp"
#include "freeusd/gf/vec3d.hpp"
#include "freeusd/gf/vec3f.hpp"
#include "freeusd/ar/packageUtils.hpp"
#include "freeusd/compose/geom.hpp"
#include "freeusd/compose/shade.hpp"
#include "freeusd/compose/lux.hpp"
#include "freeusd/compose/render.hpp"
#include "freeusd/compose/skel.hpp"
#include "freeusd/compose/variableExpression.hpp"
#include "freeusd/io/usda.hpp"
#include "freeusd/pcp/layerStack.hpp"
#include "freeusd/sdf/layer.hpp"
#include "freeusd/sdf/path.hpp"
#include "freeusd/sdf/primReference.hpp"
#include "freeusd/tf/token.hpp"
#include "freeusd/usd/crateFile.hpp"
#include "freeusd/usd/prim.hpp"
#include "freeusd/usd/stage.hpp"
#include "freeusd/usdGeom/boundable.hpp"
#include "freeusd/usdGeom/imageable.hpp"
#include "freeusd/usdGeom/xformable.hpp"
#include "freeusd/usdLux/cylinderLight.hpp"
#include "freeusd/usdLux/diskLight.hpp"
#include "freeusd/usdLux/distantLight.hpp"
#include "freeusd/usdLux/domeLight.hpp"
#include "freeusd/usdLux/rectLight.hpp"
#include "freeusd/usdLux/sphereLight.hpp"
#include "freeusd/usdPhysics/collisionAPI.hpp"
#include "freeusd/usdPhysics/fixedJoint.hpp"
#include "freeusd/usdPhysics/massAPI.hpp"
#include "freeusd/usdPhysics/physicsScene.hpp"
#include "freeusd/usdPhysics/rigidBodyAPI.hpp"
#include "freeusd/usdSemantics/labelsAPI.hpp"
#include "freeusd/usdSkel/skelAnimation.hpp"
#include "freeusd/usdSkel/skelBlendShapes.hpp"
#include "freeusd/usdSkel/skinning.hpp"
#include "freeusd/usdSkel/skeleton.hpp"
#include "freeusd/usdShade/material.hpp"
#include "freeusd/usdShade/previewSurface.hpp"
#include "freeusd/usdUtils/engineScene.hpp"
#include "freeusd/usdVol/openVdbAsset.hpp"
#include "freeusd/compose/collection.hpp"
#include "freeusd/compose/edit.hpp"
#include "freeusd/compose/json.hpp"
#include "freeusd/compose/schemaRegistry.hpp"
#include "freeusd/compose/stage.hpp"
#include "freeusd/usdc/usdaExport.hpp"
#include "freeusd/usdc/writer.hpp"
#include "freeusd/version.hpp"
#include "freeusd/vt/value.hpp"

namespace {

thread_local std::string g_last_error;

void clear_error() { g_last_error.clear(); }

void set_error(std::string msg) { g_last_error = std::move(msg); }

char* dup_cstr(const std::string& s) {
  char* p = static_cast<char*>(std::malloc(s.size() + 1));
  if (!p) {
    return nullptr;
  }
  std::memcpy(p, s.c_str(), s.size() + 1);
  return p;
}

/** On @ref FREEUSD_OK, @p *out_arr / @p *out_count follow @ref freeusd_path_list_free ownership. */
int malloc_string_list(const std::vector<std::string>& items, char*** out_arr, size_t* out_count) {
  if (!out_arr || !out_count) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_arr = nullptr;
  *out_count = 0;
  if (items.empty()) {
    return FREEUSD_OK;
  }
  char** arr = static_cast<char**>(std::malloc(items.size() * sizeof(char*)));
  if (!arr) {
    return FREEUSD_ERR_INTERNAL;
  }
  for (std::size_t i = 0; i < items.size(); ++i) {
    arr[i] = dup_cstr(items[i]);
    if (!arr[i]) {
      for (std::size_t j = 0; j < i; ++j) {
        std::free(arr[j]);
      }
      std::free(arr);
      return FREEUSD_ERR_INTERNAL;
    }
  }
  *out_arr = arr;
  *out_count = items.size();
  return FREEUSD_OK;
}

void free_spatial_grounding_record(FreeusdSpatialGroundingRecord* record) {
  if (!record) {
    return;
  }
  std::free(record->path_utf8);
  std::free(record->name_utf8);
  std::free(record->parent_path_utf8);
  if (record->sibling_names_utf8) {
    for (size_t i = 0; i < record->sibling_name_count; ++i) {
      std::free(record->sibling_names_utf8[i]);
    }
    std::free(record->sibling_names_utf8);
  }
  if (record->semantic_label_sets) {
    for (size_t i = 0; i < record->semantic_label_set_count; ++i) {
      std::free(record->semantic_label_sets[i].name_utf8);
      if (record->semantic_label_sets[i].labels_utf8) {
        for (size_t j = 0; j < record->semantic_label_sets[i].label_count; ++j) {
          std::free(record->semantic_label_sets[i].labels_utf8[j]);
        }
        std::free(record->semantic_label_sets[i].labels_utf8);
      }
    }
    std::free(record->semantic_label_sets);
  }
  record->path_utf8 = nullptr;
  record->name_utf8 = nullptr;
  record->parent_path_utf8 = nullptr;
  record->sibling_names_utf8 = nullptr;
  record->sibling_name_count = 0;
  record->semantic_label_sets = nullptr;
  record->semantic_label_set_count = 0;
}

bool value_to_int64(const freeusd::vt::Value& v, std::int64_t* out) {
  if (!out) {
    return false;
  }
  const auto& p = v.GetPayload();
  if (const bool* b = std::get_if<bool>(&p)) {
    *out = *b ? 1 : 0;
    return true;
  }
  if (const std::int32_t* i32 = std::get_if<std::int32_t>(&p)) {
    *out = *i32;
    return true;
  }
  if (const std::int64_t* i64 = std::get_if<std::int64_t>(&p)) {
    *out = *i64;
    return true;
  }
  if (const float* f = std::get_if<float>(&p)) {
    *out = static_cast<std::int64_t>(*f);
    return true;
  }
  if (const double* d = std::get_if<double>(&p)) {
    *out = static_cast<std::int64_t>(*d);
    return true;
  }
  return false;
}

}  // namespace

struct FreeusdLayer {
  std::shared_ptr<freeusd::sdf::Layer> inner;
};

struct FreeusdLayerStack {
  freeusd::pcp::LayerStack inner;
};

struct FreeusdStage {
  std::shared_ptr<freeusd::usd::Stage> inner;
};

struct FreeusdComposedStage {
  std::unique_ptr<freeusd::compose::ComposedStage> inner;
};

struct FreeusdStageEditor {
  std::unique_ptr<freeusd::compose::StageEditor> inner;
};

namespace {

using PreviewSurfaceColorGetter = bool (freeusd::usdShade::PreviewSurface::*)(freeusd::gf::Vec3f*, double) const;
using PreviewSurfaceScalarGetter = bool (freeusd::usdShade::PreviewSurface::*)(float*, double) const;
using PreviewSurfaceTextureGetter = bool (freeusd::usdShade::PreviewSurface::*)(std::string*, double) const;

freeusd::usdShade::PreviewSurface read_preview_surface_or_set_error(const FreeusdStage* stage,
                                                                    const char* shader_path_utf8) {
  const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(shader_path_utf8);
  if (p.IsEmpty()) {
    set_error("invalid shader path");
    return {};
  }
  const freeusd::usdShade::PreviewSurface preview =
      freeusd::usdShade::PreviewSurface::ReadFromPrim(stage->inner, p);
  if (!preview || !preview.IsPreviewSurface()) {
    set_error("shader prim is not UsdPreviewSurface");
    return {};
  }
  return preview;
}

int read_preview_surface_color_input(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                     float out_rgb[3], PreviewSurfaceColorGetter getter,
                                     const char* missing_message) {
  if (!stage || !stage->inner || !shader_path_utf8 || !out_rgb) {
    set_error("read_preview_surface_color_input: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  out_rgb[0] = out_rgb[1] = out_rgb[2] = 0.0f;
  try {
    const freeusd::usdShade::PreviewSurface preview = read_preview_surface_or_set_error(stage, shader_path_utf8);
    if (!preview) {
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Vec3f value{};
    if (!(preview.*getter)(&value, time)) {
      set_error(missing_message);
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_rgb[0] = value.x();
    out_rgb[1] = value.y();
    out_rgb[2] = value.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int read_preview_surface_scalar_input(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                      float* out_value, PreviewSurfaceScalarGetter getter,
                                      const char* missing_message) {
  if (!stage || !stage->inner || !shader_path_utf8 || !out_value) {
    set_error("read_preview_surface_scalar_input: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_value = 0.0f;
  try {
    const freeusd::usdShade::PreviewSurface preview = read_preview_surface_or_set_error(stage, shader_path_utf8);
    if (!preview) {
      return FREEUSD_ERR_NOT_FOUND;
    }
    if (!(preview.*getter)(out_value, time)) {
      set_error(missing_message);
      return FREEUSD_ERR_NOT_FOUND;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int read_preview_surface_texture_asset_path(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                            char** out_path_utf8, PreviewSurfaceTextureGetter getter,
                                            const char* missing_message) {
  if (!stage || !stage->inner || !shader_path_utf8 || !out_path_utf8) {
    set_error("read_preview_surface_texture_asset_path: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_path_utf8 = nullptr;
  try {
    const freeusd::usdShade::PreviewSurface preview = read_preview_surface_or_set_error(stage, shader_path_utf8);
    if (!preview) {
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string texture_path;
    if (!(preview.*getter)(&texture_path, time)) {
      set_error(missing_message);
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(texture_path);
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_path_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

}  // namespace

extern "C" {

const char* freeusd_version_string(void) {
  static const std::string s = freeusd::version_string();
  return s.c_str();
}

const char* freeusd_usdc_crate_identifier_utf8(void) {
  static const std::string s = std::string{freeusd::usd::crate::UsdcCrateIdentifier()};
  return s.c_str();
}

int freeusd_detect_usd_file_kind_from_path_utf8(const char* path_utf8, int* out_kind, char** out_detail_utf8) {
  if (!path_utf8 || !out_kind) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  if (out_detail_utf8) {
    *out_detail_utf8 = nullptr;
  }
  try {
    clear_error();
    std::string detail;
    std::string* detail_ptr = out_detail_utf8 ? &detail : nullptr;
    const auto k = freeusd::usd::crate::DetectUsdFileKindFromPath(std::string{path_utf8}, detail_ptr);
    *out_kind = static_cast<int>(k);
    if (out_detail_utf8 && !detail.empty()) {
      *out_detail_utf8 = dup_cstr(detail);
      if (!*out_detail_utf8) {
        return FREEUSD_ERR_INTERNAL;
      }
    }
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_read_usdc_bootstrap_from_path_utf8(const char* path_utf8, FreeusdUsdcBootstrap* out_bootstrap) {
  if (!path_utf8 || !out_bootstrap) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  std::memset(out_bootstrap, 0, sizeof(*out_bootstrap));
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateBootstrap b;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateBootstrapFromPath(std::string{path_utf8}, b, &err)) {
      set_error(err.empty() ? "read usdc bootstrap failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    out_bootstrap->file_version_major = b.file_version_major;
    out_bootstrap->file_version_minor = b.file_version_minor;
    out_bootstrap->file_version_patch = b.file_version_patch;
    out_bootstrap->toc_byte_offset = b.toc_byte_offset;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_read_usdc_toc_from_path_utf8(const char* path_utf8, uint64_t max_sections, uint64_t* out_total_section_count,
                                         FreeusdUsdcTocSection** out_sections, uint64_t* out_sections_returned) {
  if (!path_utf8 || !out_total_section_count || !out_sections || !out_sections_returned) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_total_section_count = 0;
  *out_sections = nullptr;
  *out_sections_returned = 0;
  if (max_sections == 0) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateToc toc;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateTocFromPath(std::string{path_utf8}, toc,
                                                       static_cast<std::size_t>(max_sections), &err)) {
      set_error(err.empty() ? "read usdc toc failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_total_section_count = toc.section_count;
    *out_sections_returned = toc.section_count;
    if (toc.section_count == 0) {
      *out_sections = nullptr;
      return FREEUSD_OK;
    }
    auto* arr = static_cast<FreeusdUsdcTocSection*>(
        std::malloc(static_cast<std::size_t>(toc.section_count) * sizeof(FreeusdUsdcTocSection)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::uint64_t i = 0; i < toc.section_count; ++i) {
      std::memset(&arr[i], 0, sizeof(arr[i]));
      const auto& s = toc.sections[static_cast<std::size_t>(i)];
      const std::size_t n = std::min(s.name.size(), sizeof(arr[i].name) - 1u);
      if (n > 0) {
        std::memcpy(arr[i].name, s.name.data(), n);
      }
      arr[i].start_byte_offset = s.start_byte_offset;
      arr[i].size_bytes = s.size_bytes;
    }
    *out_sections = arr;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_toc_sections_free(FreeusdUsdcTocSection* sections) { std::free(sections); }

int freeusd_read_usdc_section_bytes_from_path_utf8(const char* path_utf8, const char* section_name_utf8,
                                                   uint64_t max_bytes, uint8_t** out_bytes, uint64_t* out_size) {
  if (!path_utf8 || !section_name_utf8 || !out_bytes || !out_size) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_bytes = nullptr;
  *out_size = 0;
  if (section_name_utf8[0] == '\0') {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateSectionBytesFromPath(std::string{path_utf8}, std::string_view{section_name_utf8},
                                                               bytes, static_cast<std::size_t>(max_bytes), &err)) {
      set_error(err.empty() ? "read usdc section payload failed" : err);
      if (err.find("not found") != std::string::npos) {
        return FREEUSD_ERR_NOT_FOUND;
      }
      return FREEUSD_ERR_PARSE;
    }
    *out_size = static_cast<uint64_t>(bytes.size());
    if (bytes.empty()) {
      return FREEUSD_OK;
    }
    auto* arr = static_cast<uint8_t*>(std::malloc(bytes.size()));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    std::memcpy(arr, bytes.data(), bytes.size());
    *out_bytes = arr;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_bytes_free(void* bytes) { std::free(bytes); }

int freeusd_read_usdc_token_table_from_path_utf8(const char* path_utf8, uint64_t max_entries, uint64_t max_total_bytes,
                                                 char*** out_strings, size_t* out_count) {
  if (!path_utf8 || !out_strings || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateStringTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateTokenTableFromPath(std::string{path_utf8}, table,
                                                             static_cast<std::size_t>(max_entries),
                                                             static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc token table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    return malloc_string_list(table.values, out_strings, out_count);
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_read_usdc_string_table_from_path_utf8(const char* path_utf8, uint64_t max_entries, uint64_t max_total_bytes,
                                                  char*** out_strings, size_t* out_count) {
  if (!path_utf8 || !out_strings || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateStringTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateStringTableFromPath(std::string{path_utf8}, table,
                                                              static_cast<std::size_t>(max_entries),
                                                              static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc string table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    return malloc_string_list(table.values, out_strings, out_count);
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_read_usdc_path_table_from_path_utf8(const char* path_utf8, uint64_t max_entries, uint64_t max_total_bytes,
                                                char*** out_paths, size_t* out_count) {
  if (!path_utf8 || !out_paths || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCratePathTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCratePathTableFromPath(std::string{path_utf8}, table,
                                                            static_cast<std::size_t>(max_entries),
                                                            static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc path table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    std::vector<std::string> items;
    items.reserve(table.paths.size());
    for (const freeusd::sdf::Path& path : table.paths) {
      items.push_back(path.GetString());
    }
    return malloc_string_list(items, out_paths, out_count);
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_read_usdc_fields_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                  uint64_t max_total_bytes, FreeusdUsdcFieldEntry** out_entries,
                                                  size_t* out_count) {
  if (!path_utf8 || !out_entries || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateFieldsTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateFieldsTableFromPath(std::string{path_utf8}, table,
                                                              static_cast<std::size_t>(max_entries),
                                                              static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc fields table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_count = table.entries.size();
    if (table.entries.empty()) {
      *out_entries = nullptr;
      return FREEUSD_OK;
    }
    auto* arr = static_cast<FreeusdUsdcFieldEntry*>(std::malloc(table.entries.size() * sizeof(FreeusdUsdcFieldEntry)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < table.entries.size(); ++i) {
      arr[i].token_index = table.entries[i].token_index;
      arr[i].value_type_token_index = table.entries[i].value_type_token_index;
    }
    *out_entries = arr;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_fields_entries_free(FreeusdUsdcFieldEntry* entries) { std::free(entries); }

int freeusd_read_usdc_specs_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                 uint64_t max_total_bytes, FreeusdUsdcSpecEntry** out_entries,
                                                 size_t* out_count) {
  if (!path_utf8 || !out_entries || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateSpecsTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateSpecsTableFromPath(std::string{path_utf8}, table,
                                                             static_cast<std::size_t>(max_entries),
                                                             static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc specs table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_count = table.entries.size();
    if (table.entries.empty()) {
      *out_entries = nullptr;
      return FREEUSD_OK;
    }
    auto* arr = static_cast<FreeusdUsdcSpecEntry*>(std::malloc(table.entries.size() * sizeof(FreeusdUsdcSpecEntry)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < table.entries.size(); ++i) {
      arr[i].path_index = table.entries[i].path_index;
      arr[i].field_set_index = table.entries[i].field_set_index;
      arr[i].spec_type = table.entries[i].spec_type;
    }
    *out_entries = arr;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_specs_entries_free(FreeusdUsdcSpecEntry* entries) { std::free(entries); }

int freeusd_read_usdc_fieldsets_table_from_path_utf8(const char* path_utf8, uint64_t max_field_sets,
                                                     uint64_t max_fields_per_set, uint64_t max_total_bytes,
                                                     FreeusdUsdcFieldSet** out_sets, size_t* out_count) {
  if (!path_utf8 || !out_sets || !out_count || max_field_sets == 0u || max_fields_per_set == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateFieldSetsTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateFieldSetsTableFromPath(
            std::string{path_utf8}, table, static_cast<std::size_t>(max_field_sets),
            static_cast<std::size_t>(max_fields_per_set), static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc fieldsets table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_count = table.sets.size();
    if (table.sets.empty()) {
      *out_sets = nullptr;
      return FREEUSD_OK;
    }
    auto* sets = static_cast<FreeusdUsdcFieldSet*>(std::calloc(table.sets.size(), sizeof(FreeusdUsdcFieldSet)));
    if (!sets) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < table.sets.size(); ++i) {
      sets[i].field_count = table.sets[i].field_indices.size();
      if (sets[i].field_count == 0u) {
        sets[i].field_indices = nullptr;
        continue;
      }
      sets[i].field_indices =
          static_cast<uint64_t*>(std::malloc(sets[i].field_count * sizeof(uint64_t)));
      if (!sets[i].field_indices) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(sets[j].field_indices);
        }
        std::free(sets);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      for (std::size_t j = 0; j < sets[i].field_count; ++j) {
        sets[i].field_indices[j] = table.sets[i].field_indices[j];
      }
    }
    *out_sets = sets;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_fieldsets_free(FreeusdUsdcFieldSet* sets, size_t count) {
  if (!sets) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    std::free(sets[i].field_indices);
  }
  std::free(sets);
}

int freeusd_read_usdc_values_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                  uint64_t max_total_bytes, FreeusdUsdcValueBlob** out_blobs,
                                                  size_t* out_count) {
  if (!path_utf8 || !out_blobs || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateValuesTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateValuesTableFromPath(std::string{path_utf8}, table,
                                                              static_cast<std::size_t>(max_entries),
                                                              static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc values table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_count = table.entries.size();
    if (table.entries.empty()) {
      *out_blobs = nullptr;
      return FREEUSD_OK;
    }
    auto* blobs = static_cast<FreeusdUsdcValueBlob*>(std::calloc(table.entries.size(), sizeof(FreeusdUsdcValueBlob)));
    if (!blobs) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < table.entries.size(); ++i) {
      blobs[i].byte_count = table.entries[i].bytes.size();
      if (blobs[i].byte_count == 0u) {
        blobs[i].bytes = nullptr;
        continue;
      }
      blobs[i].bytes = static_cast<uint8_t*>(std::malloc(blobs[i].byte_count));
      if (!blobs[i].bytes) {
        freeusd_usdc_values_blobs_free(blobs, i);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      std::memcpy(blobs[i].bytes, table.entries[i].bytes.data(), blobs[i].byte_count);
    }
    *out_blobs = blobs;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_values_blobs_free(FreeusdUsdcValueBlob* blobs, size_t count) {
  if (!blobs) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    std::free(blobs[i].bytes);
  }
  std::free(blobs);
}

int freeusd_read_usdc_typed_values_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                        uint64_t max_total_bytes, FreeusdUsdcTypedValue** out_values,
                                                        size_t* out_count) {
  if (!path_utf8 || !out_values || !out_count || max_entries == 0u) {
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    clear_error();
    freeusd::usd::crate::UsdcCrateTypedValuesTable table;
    std::string err;
    if (!freeusd::usd::crate::ReadUsdCrateTypedValuesTableFromPath(
            std::string{path_utf8}, table, static_cast<std::size_t>(max_entries),
            static_cast<std::size_t>(max_total_bytes), &err)) {
      set_error(err.empty() ? "read usdc typed values table failed" : err);
      return FREEUSD_ERR_PARSE;
    }
    *out_count = table.entries.size();
    if (table.entries.empty()) {
      *out_values = nullptr;
      return FREEUSD_OK;
    }
    auto* values =
        static_cast<FreeusdUsdcTypedValue*>(std::calloc(table.entries.size(), sizeof(FreeusdUsdcTypedValue)));
    if (!values) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < table.entries.size(); ++i) {
      const freeusd::usd::crate::UsdcCrateTypedValue& src = table.entries[i];
      values[i].kind = static_cast<uint64_t>(src.kind);
      values[i].byte_count = src.bytes.size();
      values[i].int32_value = src.int32_value;
      values[i].float_value = src.float_value;
      values[i].token_index = src.token_index;
      values[i].bool_value = src.bool_value ? 1 : 0;
      values[i].double_value = src.double_value;
      values[i].int64_value = src.int64_value;
      values[i].token_index_array_count = src.token_index_array.size();
      values[i].token_index_array = nullptr;
      if (!src.token_index_array.empty()) {
        values[i].token_index_array =
            static_cast<uint64_t*>(std::malloc(values[i].token_index_array_count * sizeof(uint64_t)));
        if (!values[i].token_index_array) {
          freeusd_usdc_typed_values_free(values, i + 1);
          set_error("out of memory");
          return FREEUSD_ERR_INTERNAL;
        }
        std::memcpy(values[i].token_index_array, src.token_index_array.data(),
                    values[i].token_index_array_count * sizeof(uint64_t));
      }
      values[i].string_utf8 = src.string_utf8.empty() ? nullptr : dup_cstr(src.string_utf8);
      if (!src.string_utf8.empty() && !values[i].string_utf8) {
        freeusd_usdc_typed_values_free(values, i + 1);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      values[i].vec2f_value[0] = src.vec2f_value.data[0];
      values[i].vec2f_value[1] = src.vec2f_value.data[1];
      values[i].vec4f_value[0] = src.vec4f_value.data[0];
      values[i].vec4f_value[1] = src.vec4f_value.data[1];
      values[i].vec4f_value[2] = src.vec4f_value.data[2];
      values[i].vec4f_value[3] = src.vec4f_value.data[3];
      values[i].vec2d_value[0] = src.vec2d_value.data[0];
      values[i].vec2d_value[1] = src.vec2d_value.data[1];
      values[i].quatf_value[0] = src.quatf_value.real;
      values[i].quatf_value[1] = src.quatf_value.i;
      values[i].quatf_value[2] = src.quatf_value.j;
      values[i].quatf_value[3] = src.quatf_value.k;
      values[i].quatd_value[0] = src.quatd_value.real;
      values[i].quatd_value[1] = src.quatd_value.i;
      values[i].quatd_value[2] = src.quatd_value.j;
      values[i].quatd_value[3] = src.quatd_value.k;
      values[i].vec3f_value[0] = src.vec3f_value.data[0];
      values[i].vec3f_value[1] = src.vec3f_value.data[1];
      values[i].vec3f_value[2] = src.vec3f_value.data[2];
      values[i].string_index = src.string_index;
      values[i].vec3d_value[0] = src.vec3d_value.data[0];
      values[i].vec3d_value[1] = src.vec3d_value.data[1];
      values[i].vec3d_value[2] = src.vec3d_value.data[2];
      values[i].int32_array_count = src.int32_array.size();
      values[i].int32_array = nullptr;
      if (!src.int32_array.empty()) {
        values[i].int32_array =
            static_cast<int32_t*>(std::malloc(values[i].int32_array_count * sizeof(int32_t)));
        if (!values[i].int32_array) {
          freeusd_usdc_typed_values_free(values, i + 1);
          set_error("out of memory");
          return FREEUSD_ERR_INTERNAL;
        }
        std::memcpy(values[i].int32_array, src.int32_array.data(),
                    values[i].int32_array_count * sizeof(int32_t));
      }
      values[i].float_array_count = src.float_array.size();
      values[i].float_array = nullptr;
      if (!src.float_array.empty()) {
        values[i].float_array =
            static_cast<float*>(std::malloc(values[i].float_array_count * sizeof(float)));
        if (!values[i].float_array) {
          freeusd_usdc_typed_values_free(values, i + 1);
          set_error("out of memory");
          return FREEUSD_ERR_INTERNAL;
        }
        std::memcpy(values[i].float_array, src.float_array.data(),
                    values[i].float_array_count * sizeof(float));
      }
      values[i].double_array_count = src.double_array.size();
      values[i].double_array = nullptr;
      if (!src.double_array.empty()) {
        values[i].double_array =
            static_cast<double*>(std::malloc(values[i].double_array_count * sizeof(double)));
        if (!values[i].double_array) {
          freeusd_usdc_typed_values_free(values, i + 1);
          set_error("out of memory");
          return FREEUSD_ERR_INTERNAL;
        }
        std::memcpy(values[i].double_array, src.double_array.data(),
                    values[i].double_array_count * sizeof(double));
      }
      if (values[i].byte_count == 0u) {
        values[i].bytes = nullptr;
        continue;
      }
      values[i].bytes = static_cast<uint8_t*>(std::malloc(values[i].byte_count));
      if (!values[i].bytes) {
        freeusd_usdc_typed_values_free(values, i + 1);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      std::memcpy(values[i].bytes, src.bytes.data(), values[i].byte_count);
    }
    *out_values = values;
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}


int freeusd_read_usdc_usda_section_from_path_utf8(const char* path_utf8, uint64_t max_text_bytes,
                                                    char** out_text_utf8) {
  if (!out_text_utf8) {
    set_error("out_text_utf8 is null");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_text_utf8 = nullptr;
  try {
    clear_error();
    if (!path_utf8) {
      set_error("path is null");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::string text;
    if (!freeusd::usd::crate::ReadUsdCrateUsdaSectionFromPath(std::string{path_utf8}, text,
                                                              static_cast<std::size_t>(max_text_bytes), &g_last_error)) {
      return FREEUSD_ERR_PARSE;
    }
    *out_text_utf8 = dup_cstr(text);
    if (!*out_text_utf8) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown error");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdc_typed_values_free(FreeusdUsdcTypedValue* values, size_t count) {
  if (!values) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    std::free(values[i].bytes);
    std::free(values[i].string_utf8);
    std::free(values[i].int32_array);
    std::free(values[i].float_array);
    std::free(values[i].double_array);
    std::free(values[i].token_index_array);
  }
  std::free(values);
}

const char* freeusd_last_error_message(void) { return g_last_error.c_str(); }

void freeusd_string_free(char* s) { std::free(s); }

FreeusdLayer* freeusd_layer_new_anonymous(const char* identifier) {
  try {
    clear_error();
    const std::string id = identifier ? std::string{identifier} : std::string{};
    auto sp = freeusd::sdf::Layer::NewAnonymous(id);
    return new FreeusdLayer{std::move(sp)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

void freeusd_layer_free(FreeusdLayer* layer) {
  clear_error();
  delete layer;
}

int freeusd_layer_load_usda_from_string(FreeusdLayer* layer, const char* usda_text) {
  if (!layer || !layer->inner || !usda_text) {
    set_error("freeusd_layer_load_usda_from_string: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::io::usda::ParseResult r = freeusd::io::usda::LoadFromString(usda_text, layer->inner);
    if (!r.ok) {
      set_error(r.message.empty() ? "USDA parse failed" : r.message);
      return FREEUSD_ERR_PARSE;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

char* freeusd_layer_save_usda_to_string(const FreeusdLayer* layer) {
  if (!layer || !layer->inner) {
    set_error("freeusd_layer_save_usda_to_string: null layer");
    return nullptr;
  }
  try {
    const std::string s = freeusd::io::usda::SaveToString(*layer->inner);
    clear_error();
    return dup_cstr(s);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

char* freeusd_layer_get_identifier_utf8(const FreeusdLayer* layer) {
  if (!layer || !layer->inner) {
    set_error("freeusd_layer_get_identifier_utf8: null layer");
    return nullptr;
  }
  try {
    const std::string& id = layer->inner->GetIdentifier();
    char* out = dup_cstr(id);
    if (!out) {
      set_error("out of memory");
      return nullptr;
    }
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

int freeusd_layer_list_prim_paths(const FreeusdLayer* layer, char*** out_paths, size_t* out_count) {
  if (!layer || !layer->inner || !out_paths || !out_count) {
    set_error("freeusd_layer_list_prim_paths: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    std::vector<freeusd::sdf::Path> paths = layer->inner->ListPrimPaths();
    std::vector<std::string> utf8;
    utf8.reserve(paths.size());
    for (const freeusd::sdf::Path& q : paths) {
      utf8.push_back(q.GetString());
    }
    std::sort(utf8.begin(), utf8.end());
    if (utf8.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(utf8.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < utf8.size(); ++i) {
      arr[i] = dup_cstr(utf8[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_paths = arr;
    *out_count = utf8.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

char* freeusd_layer_get_documentation_utf8(const FreeusdLayer* layer) {
  if (!layer || !layer->inner) {
    set_error("freeusd_layer_get_documentation_utf8: null layer");
    return nullptr;
  }
  try {
    const std::string& doc = layer->inner->GetDocumentation();
    char* out = dup_cstr(doc);
    if (!out) {
      set_error("out of memory");
      return nullptr;
    }
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

int freeusd_layer_has_default_prim(const FreeusdLayer* layer) {
  if (!layer || !layer->inner) {
    set_error("freeusd_layer_has_default_prim: null layer");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const int out = layer->inner->HasDefaultPrim() ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_layer_get_default_prim_utf8(const FreeusdLayer* layer, char** out_prim_name) {
  if (!layer || !layer->inner || !out_prim_name) {
    set_error("freeusd_layer_get_default_prim_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_prim_name = nullptr;
  try {
    if (!layer->inner->HasDefaultPrim()) {
      set_error("layer has no defaultPrim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::optional<std::string_view> dp = layer->inner->GetDefaultPrim();
    if (!dp.has_value()) {
      set_error("layer has no defaultPrim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::string s{*dp};
    *out_prim_name = dup_cstr(s);
    if (!*out_prim_name) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_layer_list_sub_layers(const FreeusdLayer* layer, char*** out_paths, size_t* out_count) {
  if (!layer || !layer->inner || !out_paths || !out_count) {
    set_error("freeusd_layer_list_sub_layers: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const std::vector<std::string>& subs = layer->inner->GetSubLayers();
    if (subs.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(subs.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < subs.size(); ++i) {
      arr[i] = dup_cstr(subs[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_paths = arr;
    *out_count = subs.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

FreeusdLayerStack* freeusd_layer_stack_new(void) {
  try {
    clear_error();
    return new FreeusdLayerStack{};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

void freeusd_layer_stack_free(FreeusdLayerStack* stack) {
  clear_error();
  delete stack;
}

void freeusd_layer_stack_clear(FreeusdLayerStack* stack) {
  if (!stack) {
    set_error("freeusd_layer_stack_clear: null stack");
    return;
  }
  clear_error();
  stack->inner.Clear();
}

void freeusd_layer_stack_append(FreeusdLayerStack* stack, const FreeusdLayer* layer) {
  if (!stack || !layer || !layer->inner) {
    set_error("freeusd_layer_stack_append: null argument");
    return;
  }
  clear_error();
  stack->inner.Append(layer->inner);
}

int freeusd_stage_compose_layer_count(const FreeusdStage* stage, size_t* out_count) {
  if (!stage || !stage->inner || !out_count) {
    set_error("freeusd_stage_compose_layer_count: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    *out_count = stage->inner->GetComposeLayers().size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

FreeusdStage* freeusd_stage_attach_layer_stack(const FreeusdLayerStack* stack) {
  if (!stack) {
    set_error("freeusd_stage_attach_layer_stack: null stack");
    return nullptr;
  }
  try {
    if (stack->inner.IsEmpty()) {
      set_error("layer stack is empty");
      return nullptr;
    }
    std::shared_ptr<freeusd::usd::Stage> st = freeusd::usd::Stage::AttachLayerStack(stack->inner);
    if (!st) {
      set_error("AttachLayerStack returned null");
      return nullptr;
    }
    clear_error();
    return new FreeusdStage{std::move(st)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

FreeusdStage* freeusd_stage_attach_root_layer(const FreeusdLayer* layer) {
  if (!layer || !layer->inner) {
    set_error("freeusd_stage_attach_root_layer: null layer");
    return nullptr;
  }
  try {
    std::shared_ptr<freeusd::usd::Stage> st = freeusd::usd::Stage::AttachRootLayer(layer->inner);
    if (!st) {
      set_error("AttachRootLayer returned null");
      return nullptr;
    }
    clear_error();
    return new FreeusdStage{std::move(st)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

FreeusdStage* freeusd_stage_open_from_root_file_utf8(const char* layer_path_utf8, int sublayer_policy) {
  clear_error();
  if (!layer_path_utf8) {
    set_error("freeusd_stage_open_from_root_file_utf8: null path");
    return nullptr;
  }
  freeusd::usd::RootLayerSublayersPolicy pol = freeusd::usd::RootLayerSublayersPolicy::DepthFirst;
  if (sublayer_policy == 0) {
    pol = freeusd::usd::RootLayerSublayersPolicy::None;
  } else if (sublayer_policy == 1) {
    pol = freeusd::usd::RootLayerSublayersPolicy::Shallow;
  } else if (sublayer_policy == 2) {
    pol = freeusd::usd::RootLayerSublayersPolicy::DepthFirst;
  } else {
    set_error("invalid sublayer_policy (use 0=none, 1=shallow, 2=depth_first)");
    return nullptr;
  }
  try {
    std::string err;
    std::shared_ptr<freeusd::usd::Stage> st =
        freeusd::usd::Stage::OpenFromRootFile(std::string{layer_path_utf8}, pol, &err);
    if (!st) {
      set_error(err.empty() ? "OpenFromRootFile failed" : err);
      return nullptr;
    }
    clear_error();
    return new FreeusdStage{std::move(st)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

void freeusd_stage_free(FreeusdStage* stage) {
  clear_error();
  delete stage;
}

char* freeusd_stage_get_pseudo_root_path_utf8(const FreeusdStage* stage) {
  if (!stage || !stage->inner) {
    set_error("freeusd_stage_get_pseudo_root_path_utf8: null stage");
    return nullptr;
  }
  try {
    const std::string s = stage->inner->GetPseudoRootPath().GetString();
    char* out = dup_cstr(s);
    if (!out) {
      set_error("out of memory");
      return nullptr;
    }
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

int freeusd_stage_get_start_time_code(const FreeusdStage* stage, double* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_start_time_code: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<double> v = stage->inner->GetStartTimeCode();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = *v;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_end_time_code(const FreeusdStage* stage, double* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_end_time_code: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<double> v = stage->inner->GetEndTimeCode();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = *v;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_time_codes_per_second(const FreeusdStage* stage, double* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_time_codes_per_second: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<double> v = stage->inner->GetTimeCodesPerSecond();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = *v;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_frames_per_second(const FreeusdStage* stage, double* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_frames_per_second: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<double> v = stage->inner->GetFramesPerSecond();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = *v;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_frame_precision(const FreeusdStage* stage, std::int64_t* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_frame_precision: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<int> v = stage->inner->GetFramePrecision();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = static_cast<std::int64_t>(*v);
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_meters_per_unit(const FreeusdStage* stage, double* out_value, int* out_has) {
  if (!stage || !stage->inner || !out_value || !out_has) {
    set_error("freeusd_stage_get_meters_per_unit: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::optional<double> v = stage->inner->GetMetersPerUnit();
    *out_has = v.has_value() ? 1 : 0;
    if (v.has_value()) {
      *out_value = *v;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_up_axis_utf8(const FreeusdStage* stage, char** out_axis_utf8) {
  if (!stage || !stage->inner || !out_axis_utf8) {
    set_error("freeusd_stage_get_up_axis_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_axis_utf8 = nullptr;
  try {
    const std::optional<std::string> v = stage->inner->GetUpAxis();
    if (!v.has_value()) {
      set_error("no composed upAxis");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(*v);
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_axis_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_prim_order_paths_utf8(const FreeusdStage* stage, char*** out_paths, size_t* out_count) {
  if (!stage || !stage->inner || !out_paths || !out_count) {
    set_error("freeusd_stage_list_prim_order_paths_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const std::vector<freeusd::sdf::Path> paths = stage->inner->GetPrimOrder();
    if (paths.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    std::vector<std::string> items;
    items.reserve(paths.size());
    for (const auto& p : paths) {
      items.push_back(p.GetString());
    }
    const int rc = malloc_string_list(items, out_paths, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prim_paths(const FreeusdStage* stage, char*** out_paths, size_t* out_count) {
  if (!stage || !stage->inner || !out_paths || !out_count) {
    set_error("freeusd_stage_list_composed_prim_paths: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const std::vector<freeusd::sdf::Path> paths = stage->inner->ListComposedPrimPaths();
    if (paths.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(paths.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
      arr[i] = dup_cstr(paths[i].GetString());
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_paths = arr;
    *out_count = paths.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_default_prim(const FreeusdStage* stage) {
  if (!stage || !stage->inner) {
    set_error("freeusd_stage_has_default_prim: null stage");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const int out = stage->inner->HasDefaultPrim() ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_default_prim_utf8(const FreeusdStage* stage, char** out_prim_name) {
  if (!stage || !stage->inner || !out_prim_name) {
    set_error("freeusd_stage_get_default_prim_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_prim_name = nullptr;
  try {
    if (!stage->inner->HasDefaultPrim()) {
      set_error("stage root layer has no defaultPrim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::string s = stage->inner->GetDefaultPrimName();
    if (s.empty()) {
      set_error("stage root layer has no defaultPrim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_prim_name = dup_cstr(s);
    if (!*out_prim_name) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_child_paths(const FreeusdStage* stage, const char* parent_prim_utf8, char*** out_paths,
                                   size_t* out_count) {
  if (!stage || !stage->inner || !parent_prim_utf8 || !out_paths || !out_count) {
    set_error("freeusd_stage_list_child_paths: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path parent = freeusd::sdf::Path::FromString(parent_prim_utf8);
    if (parent.IsEmpty()) {
      set_error("invalid parent prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    if (!parent.IsPrimPath() && !parent.IsAbsoluteRootPath()) {
      set_error("parent path must be a prim path or /");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<freeusd::usd::Prim> kids = stage->inner->GetChildren(parent);
    std::vector<std::string> paths;
    paths.reserve(kids.size());
    for (const freeusd::usd::Prim& pr : kids) {
      if (!pr.IsValid()) {
        continue;
      }
      paths.push_back(pr.GetPath().GetString());
    }
    std::sort(paths.begin(), paths.end());
    if (paths.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(paths.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < paths.size(); ++i) {
      arr[i] = dup_cstr(paths[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_paths = arr;
    *out_count = paths.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_path_list_free(char** paths, size_t count) {
  if (!paths) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    std::free(paths[i]);
  }
  std::free(paths);
}

void freeusd_double_array_free(double* values) { std::free(values); }

int freeusd_stage_list_relationship_targets(const FreeusdStage* stage, const char* prim_path_utf8,
                                            const char* rel_name_utf8, char*** out_paths, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !rel_name_utf8 || !out_paths || !out_count) {
    set_error("freeusd_stage_list_relationship_targets: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<freeusd::sdf::Path> tgts;
    (void)stage->inner->ReadRelationship(p, freeusd::tf::Token{rel_name_utf8}, &tgts);
    if (tgts.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(tgts.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < tgts.size(); ++i) {
      arr[i] = dup_cstr(tgts[i].GetString());
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_paths = arr;
    *out_count = tgts.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_relationship(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* rel_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !rel_name_utf8) {
    set_error("freeusd_stage_has_relationship: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasRelationship(p, freeusd::tf::Token{rel_name_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_relocate_source_in_any_layer(const FreeusdStage* stage, const char* from_prim_utf8) {
  if (!stage || !stage->inner || !from_prim_utf8) {
    set_error("freeusd_stage_relocate_source_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(from_prim_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->RelocateSourceInAnyLayer(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_relocate_target_utf8(const FreeusdStage* stage, const char* from_prim_utf8,
                                                    char** out_target_utf8) {
  if (!stage || !stage->inner || !from_prim_utf8 || !out_target_utf8) {
    set_error("freeusd_stage_get_composed_relocate_target_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_target_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(from_prim_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::sdf::Path to;
    if (!stage->inner->GetComposedRelocateTarget(p, &to)) {
      set_error("no composed relocate for source");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(to.GetString());
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_target_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_relocate_pairs_utf8(const FreeusdStage* stage, char*** out_strings, size_t* out_count) {
  if (!stage || !stage->inner || !out_strings || !out_count) {
    set_error("freeusd_stage_list_composed_relocate_pairs_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    constexpr char kSep = '\x1f';
    const std::vector<std::pair<freeusd::sdf::Path, freeusd::sdf::Path>> pairs = stage->inner->ListComposedRelocates();
    std::vector<std::string> items;
    items.reserve(pairs.size());
    for (const auto& pr : pairs) {
      items.push_back(pr.first.GetString() + kSep + pr.second.GetString());
    }
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_prefix_substitution_key_in_any_layer(const FreeusdStage* stage, const char* from_prefix_utf8) {
  if (!stage || !stage->inner || !from_prefix_utf8) {
    set_error("freeusd_stage_prefix_substitution_key_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const int out = stage->inner->PrefixSubstitutionKeyInAnyLayer(std::string{from_prefix_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_prefix_substitution_utf8(const FreeusdStage* stage, const char* from_prefix_utf8,
                                                        char** out_to_prefix_utf8) {
  if (!stage || !stage->inner || !from_prefix_utf8 || !out_to_prefix_utf8) {
    set_error("freeusd_stage_get_composed_prefix_substitution_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_to_prefix_utf8 = nullptr;
  try {
    const std::string from{from_prefix_utf8};
    if (from.empty()) {
      set_error("empty from_prefix");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::string to;
    if (!stage->inner->GetComposedPrefixSubstitution(from, &to)) {
      set_error("no composed prefix substitution for key");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(to);
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_to_prefix_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prefix_substitution_pairs_utf8(const FreeusdStage* stage, char*** out_strings,
                                                               size_t* out_count) {
  if (!stage || !stage->inner || !out_strings || !out_count) {
    set_error("freeusd_stage_list_composed_prefix_substitution_pairs_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    constexpr char kSep = '\x1f';
    const std::vector<std::pair<std::string, std::string>> pairs = stage->inner->ListComposedPrefixSubstitutions();
    std::vector<std::string> items;
    items.reserve(pairs.size());
    for (const auto& pr : pairs) {
      items.push_back(pr.first + kSep + pr.second);
    }
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_prim_references(const FreeusdStage* stage, const char* prim_path_utf8, char*** out_strings,
                                       size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_prim_references: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<std::string> items;
    for (const freeusd::sdf::PrimReference& r : stage->inner->ReadPrimReferences(p)) {
      items.push_back(r.FormatAuthoredForUsda());
    }
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_prim_references(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_has_prim_references: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasPrimReferences(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_prim_inherits(const FreeusdStage* stage, const char* prim_path_utf8, char*** out_paths,
                                     size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_paths || !out_count) {
    set_error("freeusd_stage_list_prim_inherits: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<std::string> items;
    for (const freeusd::sdf::Path& ip : stage->inner->ReadPrimInherits(p)) {
      items.push_back(ip.GetString());
    }
    const int rc = malloc_string_list(items, out_paths, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_prim_inherits(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_has_prim_inherits: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasPrimInherits(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_prim_specializes(const FreeusdStage* stage, const char* prim_path_utf8, char*** out_paths,
                                        size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_paths || !out_count) {
    set_error("freeusd_stage_list_prim_specializes: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_paths = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<std::string> items;
    for (const freeusd::sdf::Path& sp : stage->inner->ReadPrimSpecializes(p)) {
      items.push_back(sp.GetString());
    }
    const int rc = malloc_string_list(items, out_paths, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_prim_specializes(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_has_prim_specializes: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasPrimSpecializes(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_prim_payloads(const FreeusdStage* stage, const char* prim_path_utf8, char*** out_strings,
                                     size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_prim_payloads: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::vector<std::string> items;
    for (const freeusd::sdf::PrimReference& r : stage->inner->ReadPrimPayloads(p)) {
      items.push_back(r.FormatAuthoredForUsda());
    }
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_prim_payloads(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_has_prim_payloads: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasPrimPayloads(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_field_names(const FreeusdStage* stage, const char* prim_path_utf8,
                                            char*** out_names, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_names || !out_count) {
    set_error("freeusd_stage_list_composed_field_names: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_names = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> keys = stage->inner->ListComposedFieldNames(p);
    if (keys.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(keys.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
      arr[i] = dup_cstr(keys[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_names = arr;
    *out_count = keys.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_relationship_names(const FreeusdStage* stage, const char* prim_path_utf8,
                                                   char*** out_names, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_names || !out_count) {
    set_error("freeusd_stage_list_composed_relationship_names: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_names = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> keys = stage->inner->ListComposedRelationshipNames(p);
    if (keys.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(keys.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
      arr[i] = dup_cstr(keys[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_names = arr;
    *out_count = keys.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_prim_is_valid(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_prim_is_valid: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      clear_error();
      return 0;
    }
    const bool ok = stage->inner->PrimPathInUse(p);
    clear_error();
    return ok ? 1 : 0;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_local_transform_matrix4d(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                   double* out_row_major) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_row_major) {
    set_error("freeusd_stage_compute_local_transform_matrix4d: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const freeusd::gf::Matrix4d m = freeusd::usdGeom::Xformable(prim).ComputeLocalTransform(time);
    std::memcpy(out_row_major, m.data(), 16u * sizeof(double));
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_local_to_world_transform_matrix4d(const FreeusdStage* stage, const char* prim_path_utf8,
                                                            double time, double* out_row_major) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_row_major) {
    set_error("freeusd_stage_compute_local_to_world_transform_matrix4d: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const freeusd::gf::Matrix4d m = freeusd::usdGeom::Xformable(prim).ComputeLocalToWorldTransform(time);
    std::memcpy(out_row_major, m.data(), 16u * sizeof(double));
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_imageable_visibility(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                               int* out_visible) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_visible) {
    set_error("freeusd_stage_compute_imageable_visibility: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_visible = freeusd::usdGeom::Imageable(prim).ComputeVisibility(time) ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_imageable_purpose_utf8(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                 char** out_purpose_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_purpose_utf8) {
    set_error("freeusd_stage_compute_imageable_purpose_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_purpose_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::string purpose = freeusd::usdGeom::Imageable(prim).ComputePurpose(time);
    *out_purpose_utf8 = dup_cstr(purpose);
    if (!*out_purpose_utf8) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_boundable_local_bounds(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                 double* out_min_x, double* out_min_y, double* out_min_z,
                                                 double* out_max_x, double* out_max_y, double* out_max_z) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_min_x || !out_min_y || !out_min_z || !out_max_x || !out_max_y ||
      !out_max_z) {
    set_error("freeusd_stage_compute_boundable_local_bounds: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const freeusd::gf::BBox3d bounds = freeusd::usdGeom::Boundable(prim).ComputeLocalBound(time);
    if (bounds.IsEmpty()) {
      set_error("boundable has no local bounds");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_min_x = bounds.min.x();
    *out_min_y = bounds.min.y();
    *out_min_z = bounds.min.z();
    *out_max_x = bounds.max.x();
    *out_max_y = bounds.max.y();
    *out_max_z = bounds.max.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_compute_boundable_world_bounds(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                 double* out_min_x, double* out_min_y, double* out_min_z,
                                                 double* out_max_x, double* out_max_y, double* out_max_z) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_min_x || !out_min_y || !out_min_z || !out_max_x || !out_max_y ||
      !out_max_z) {
    set_error("freeusd_stage_compute_boundable_world_bounds: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usd::Prim prim = stage->inner->GetPrimAtPath(p);
    if (!prim.IsValid()) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const freeusd::gf::BBox3d bounds = freeusd::usdGeom::Boundable(prim).ComputeWorldBound(time);
    if (bounds.IsEmpty()) {
      set_error("boundable has no world bounds");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_min_x = bounds.min.x();
    *out_min_y = bounds.min.y();
    *out_min_z = bounds.min.z();
    *out_max_x = bounds.max.x();
    *out_max_y = bounds.max.y();
    *out_max_z = bounds.max.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_double(const FreeusdStage* stage, const char* prim_path_utf8,
                                     const char* attr_name_utf8, double time, double* out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_value) {
    set_error("freeusd_stage_read_field_double: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    double d = 0;
    if (!v.GetDouble(&d)) {
      set_error("attribute is not numeric as double");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_value = d;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_float(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, float* out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_value) {
    set_error("freeusd_stage_read_field_float: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float f = 0.0F;
    if (v.GetFloat(&f)) {
      *out_value = f;
      clear_error();
      return FREEUSD_OK;
    }
    double d = 0.0;
    if (v.GetDouble(&d)) {
      *out_value = static_cast<float>(d);
      clear_error();
      return FREEUSD_OK;
    }
    std::int32_t i32 = 0;
    if (v.GetInt32(&i32)) {
      *out_value = static_cast<float>(i32);
      clear_error();
      return FREEUSD_OK;
    }
    std::int64_t i64 = 0;
    if (v.GetInt64(&i64)) {
      *out_value = static_cast<float>(i64);
      clear_error();
      return FREEUSD_OK;
    }
    bool b = false;
    if (v.GetBool(&b)) {
      *out_value = b ? 1.0F : 0.0F;
      clear_error();
      return FREEUSD_OK;
    }
    set_error("attribute is not coercible to float");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_field_sample_times(const FreeusdStage* stage, const char* prim_path_utf8,
                                          const char* attr_name_utf8, double** out_times, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_times || !out_count) {
    set_error("freeusd_stage_list_field_sample_times: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_times = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<double> times =
        stage->inner->ListComposedFieldSampleTimes(p, freeusd::tf::Token{attr_name_utf8});
    if (times.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    double* arr = static_cast<double*>(std::malloc(times.size() * sizeof(double)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < times.size(); ++i) {
      arr[i] = times[i];
    }
    *out_times = arr;
    *out_count = times.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_field_opinion(const FreeusdStage* stage, const char* prim_path_utf8,
                                    const char* attr_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8) {
    set_error("freeusd_stage_has_field_opinion: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasFieldOpinion(p, freeusd::tf::Token{attr_name_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_has_attribute_connection(const FreeusdStage* stage, const char* prim_path_utf8,
                                           const char* attr_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8) {
    set_error("freeusd_stage_has_attribute_connection: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->HasAttributeConnection(p, freeusd::tf::Token{attr_name_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_attribute_connection_target(const FreeusdStage* stage, const char* prim_path_utf8,
                                                  const char* attr_name_utf8, char** out_target_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_target_utf8) {
    set_error("freeusd_stage_get_attribute_connection_target: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_target_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::sdf::Path tgt;
    if (!stage->inner->GetComposedAttributeConnectionTarget(p, freeusd::tf::Token{attr_name_utf8}, &tgt)) {
      set_error("no attribute connection on composed stage");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::string s = tgt.GetString();
    *out_target_utf8 = dup_cstr(s);
    if (!*out_target_utf8) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_bool(const FreeusdStage* stage, const char* prim_path_utf8,
                                  const char* attr_name_utf8, double time, int* out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_value) {
    set_error("freeusd_stage_read_field_bool: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    bool b = false;
    if (!v.GetBool(&b)) {
      set_error("attribute is not bool");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_value = b ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_int64(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, int64_t* out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_value) {
    set_error("freeusd_stage_read_field_int64: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::int64_t n = 0;
    if (!value_to_int64(v, &n)) {
      set_error("attribute is not coercible to int64");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_value = n;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_string(const FreeusdStage* stage, const char* prim_path_utf8,
                                    const char* attr_name_utf8, double time, char** out_string) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_string) {
    set_error("freeusd_stage_read_field_string: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_string = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string s;
    if (v.GetString(&s)) {
      *out_string = dup_cstr(s);
      if (!*out_string) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    freeusd::tf::Token tok;
    if (v.GetToken(&tok)) {
      s = tok.GetText();
      *out_string = dup_cstr(s);
      if (!*out_string) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    set_error("attribute is not a string or token");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_vec3d(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, double* out_x, double* out_y,
                                   double* out_z) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_x || !out_y || !out_z) {
    set_error("freeusd_stage_read_field_vec3d: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Vec3d vec{};
    if (!v.GetVec3d(&vec)) {
      set_error("attribute is not double3 / Vec3d");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_x = vec.x();
    *out_y = vec.y();
    *out_z = vec.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_vec3f(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, float* out_x, float* out_y,
                                   float* out_z) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_x || !out_y || !out_z) {
    set_error("freeusd_stage_read_field_vec3f: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Vec3f vf{};
    if (v.GetVec3f(&vf)) {
      *out_x = vf.x();
      *out_y = vf.y();
      *out_z = vf.z();
      clear_error();
      return FREEUSD_OK;
    }
    freeusd::gf::Vec3d vd{};
    if (v.GetVec3d(&vd)) {
      *out_x = static_cast<float>(vd.x());
      *out_y = static_cast<float>(vd.y());
      *out_z = static_cast<float>(vd.z());
      clear_error();
      return FREEUSD_OK;
    }
    set_error("attribute is not float3 / vec3f or double3 / Vec3d");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_matrix4d(const FreeusdStage* stage, const char* prim_path_utf8,
                                      const char* attr_name_utf8, double time, double* out_row_major) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_row_major) {
    set_error("freeusd_stage_read_field_matrix4d: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Matrix4d m{};
    if (!v.GetMatrix4d(&m)) {
      set_error("attribute is not matrix4d");
      return FREEUSD_ERR_NOT_FOUND;
    }
    for (int i = 0; i < 16; ++i) {
      out_row_major[i] = m.m[static_cast<std::size_t>(i)];
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_quatd(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, double* out_real, double* out_i,
                                   double* out_j, double* out_k) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_real || !out_i || !out_j || !out_k) {
    set_error("freeusd_stage_read_field_quatd: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Quatd q{};
    if (!v.GetQuatd(&q)) {
      set_error("attribute is not quatd");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_real = q.real;
    *out_i = q.i;
    *out_j = q.j;
    *out_k = q.k;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_quatf(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, float* out_real, float* out_i,
                                   float* out_j, float* out_k) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_real || !out_i || !out_j || !out_k) {
    set_error("freeusd_stage_read_field_quatf: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Quatf qf{};
    if (v.GetQuatf(&qf)) {
      *out_real = qf.real;
      *out_i = qf.i;
      *out_j = qf.j;
      *out_k = qf.k;
      clear_error();
      return FREEUSD_OK;
    }
    freeusd::gf::Quatd qd{};
    if (v.GetQuatd(&qd)) {
      *out_real = static_cast<float>(qd.real);
      *out_i = static_cast<float>(qd.i);
      *out_j = static_cast<float>(qd.j);
      *out_k = static_cast<float>(qd.k);
      clear_error();
      return FREEUSD_OK;
    }
    set_error("attribute is not quatf or quatd");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_token(const FreeusdStage* stage, const char* prim_path_utf8,
                                   const char* attr_name_utf8, double time, char** out_token_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_token_utf8) {
    set_error("freeusd_stage_read_field_token: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_token_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::tf::Token tok;
    if (!v.GetToken(&tok)) {
      set_error("attribute is not a token");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_token_utf8 = dup_cstr(std::string{tok.GetText()});
    if (!*out_token_utf8) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_field_token_array(const FreeusdStage* stage, const char* prim_path_utf8,
                                         const char* attr_name_utf8, double time, char*** out_strings,
                                         size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !attr_name_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_read_field_token_array: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->ReadFieldAtEvaluatedTime(p, freeusd::tf::Token{attr_name_utf8}, time, &v)) {
      set_error("no value or could not evaluate attribute");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<freeusd::tf::Token> elems;
    if (!v.GetTokenArray(&elems)) {
      set_error("attribute is not token[]");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<std::string> strs;
    strs.reserve(elems.size());
    for (const auto& t : elems) {
      strs.emplace_back(t.GetText());
    }
    const int ml = malloc_string_list(strs, out_strings, out_count);
    if (ml != FREEUSD_OK) {
      if (ml == FREEUSD_ERR_INTERNAL) {
        set_error("out of memory");
      }
      return ml;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_geom_blend_shape_target_count(const FreeusdStage* stage, const char* geom_path_utf8,
                                                     size_t* out_count) {
  if (!stage || !stage->inner || !geom_path_utf8 || !out_count) {
    set_error("freeusd_stage_read_geom_blend_shape_target_count: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(geom_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid geom path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSkel::SkelBlendShapes binding =
        freeusd::usdSkel::SkelBlendShapes::ReadFromGeomPrim(stage->inner->GetPrimAtPath(p));
    if (!binding) {
      set_error("geom prim has no blend shape binding");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_count = binding.blend_shape_tokens.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_geom_blend_shape_weight(const FreeusdStage* stage, const char* geom_path_utf8,
                                               size_t target_index, double time, float* out_weight) {
  if (!stage || !stage->inner || !geom_path_utf8 || !out_weight) {
    set_error("freeusd_stage_read_geom_blend_shape_weight: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_weight = 0.0f;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(geom_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid geom path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSkel::SkelBlendShapes binding =
        freeusd::usdSkel::SkelBlendShapes::ReadFromGeomPrim(stage->inner->GetPrimAtPath(p));
    if (!binding) {
      set_error("geom prim has no blend shape binding");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<float> weights;
    if (!binding.GetWeights(&weights, time)) {
      set_error("blend shape weights not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    if (target_index >= weights.size()) {
      set_error("blend shape target index out of range");
      return FREEUSD_ERR_NOT_FOUND;
    }
    *out_weight = weights[target_index];
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_usdskel_compute_skinning_matrices(size_t joint_count, const double* joint_world_row_major,
                                              const double* inverse_bind_row_major, double* out_palette_row_major) {
  if (joint_count == 0 || !joint_world_row_major || !inverse_bind_row_major || !out_palette_row_major) {
    set_error("freeusd_usdskel_compute_skinning_matrices: null argument or zero joint_count");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    std::vector<freeusd::gf::Matrix4d> world;
    std::vector<freeusd::gf::Matrix4d> bind;
    world.reserve(joint_count);
    bind.reserve(joint_count);
    for (std::size_t i = 0; i < joint_count; ++i) {
      freeusd::gf::Matrix4d w{};
      freeusd::gf::Matrix4d b{};
      const double* wsrc = joint_world_row_major + i * 16;
      const double* bsrc = inverse_bind_row_major + i * 16;
      for (std::size_t k = 0; k < 16; ++k) {
        w.m[k] = wsrc[k];
        b.m[k] = bsrc[k];
      }
      world.push_back(w);
      bind.push_back(b);
    }
    std::vector<freeusd::gf::Matrix4d> palette;
    if (!freeusd::usdSkel::ComputeSkinningMatrices(world, bind, &palette)) {
      set_error("compute skinning matrices failed");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < palette.size(); ++i) {
      double* dst = out_palette_row_major + i * 16;
      for (std::size_t k = 0; k < 16; ++k) {
        dst[k] = palette[i].m[k];
      }
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_deform_points_with_skeleton(const FreeusdStage* stage, const char* skeleton_path_utf8,
                                              const char* animation_path_utf8, double time, size_t point_count,
                                              const float* in_points_xyz, const int* joint_indices,
                                              const float* joint_weights, size_t influences_per_point,
                                              float* out_points_xyz) {
  if (!stage || !stage->inner || !skeleton_path_utf8 || !animation_path_utf8 || point_count == 0 ||
      !in_points_xyz || !joint_indices || !joint_weights || !out_points_xyz) {
    set_error("freeusd_stage_deform_points_with_skeleton: null argument or zero point_count");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  if (point_count > 1'000'000) {
    set_error("point_count exceeds limit");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path skel_path = freeusd::sdf::Path::FromString(skeleton_path_utf8);
    const freeusd::sdf::Path anim_path = freeusd::sdf::Path::FromString(animation_path_utf8);
    if (skel_path.IsEmpty() || anim_path.IsEmpty()) {
      set_error("invalid skeleton or animation path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSkel::Skeleton skel = freeusd::usdSkel::Skeleton::ReadFromPrim(stage->inner, skel_path);
    const freeusd::usdSkel::SkelAnimation anim(stage->inner->GetPrimAtPath(anim_path));
    if (!skel || !anim) {
      set_error("skeleton or animation prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<freeusd::gf::Matrix4d> bind{};
    if (!skel.GetBindTransforms(&bind, time)) {
      set_error("skeleton bind transforms unavailable");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<freeusd::gf::Matrix4d> joint_world{};
    if (!freeusd::usdSkel::BuildJointWorldMatricesFromAnimation(skel, anim, time, &joint_world)) {
      set_error("joint world matrices unavailable");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::vector<freeusd::gf::Vec3f> points;
    points.reserve(point_count);
    for (std::size_t i = 0; i < point_count; ++i) {
      freeusd::gf::Vec3f v{};
      v.set(in_points_xyz[i * 3 + 0], in_points_xyz[i * 3 + 1], in_points_xyz[i * 3 + 2]);
      points.push_back(v);
    }
    const std::vector<int> indices(joint_indices, joint_indices + point_count * influences_per_point);
    const std::vector<float> weights(joint_weights, joint_weights + point_count * influences_per_point);
    std::vector<freeusd::gf::Vec3f> deformed;
    if (!freeusd::usdSkel::DeformPointsWithSkeleton(points, indices, weights, influences_per_point, joint_world, bind,
                                                    nullptr, &deformed)) {
      set_error("deform points with skeleton failed");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < deformed.size(); ++i) {
      out_points_xyz[i * 3 + 0] = deformed[i].x();
      out_points_xyz[i * 3 + 1] = deformed[i].y();
      out_points_xyz[i * 3 + 2] = deformed[i].z();
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_usdutils_assess_engine_runtime_support(const FreeusdStage* stage, FreeusdEngineRuntimeSupport* out) {
  if (!stage || !stage->inner || !out) {
    set_error("freeusd_usdutils_assess_engine_runtime_support: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::usdUtils::EngineRuntimeSupportReport report =
        freeusd::usdUtils::AssessEngineRuntimeSupport(*stage->inner);
    out->recommended_mode = static_cast<int>(report.recommended_mode);
    out->uses_composed_layer_stack = report.uses_composed_layer_stack ? 1 : 0;
    out->uses_references = report.uses_references ? 1 : 0;
    out->uses_payloads = report.uses_payloads ? 1 : 0;
    out->uses_inherits = report.uses_inherits ? 1 : 0;
    out->uses_specializes = report.uses_specializes ? 1 : 0;
    out->uses_variant_selection = report.uses_variant_selection ? 1 : 0;
    out->uses_variant_sets = report.uses_variant_sets ? 1 : 0;
    out->uses_relocates = report.uses_relocates ? 1 : 0;
    out->uses_prefix_substitutions = report.uses_prefix_substitutions ? 1 : 0;
    out->uses_time_samples = report.uses_time_samples ? 1 : 0;
    out->uses_relationships = report.uses_relationships ? 1 : 0;
    out->uses_custom_data = report.uses_custom_data ? 1 : 0;
    out->uses_attribute_connections = report.uses_attribute_connections ? 1 : 0;
    out->uses_skel_bound_meshes = report.uses_skel_bound_meshes ? 1 : 0;
    out->uses_blend_shapes = report.uses_blend_shapes ? 1 : 0;
    out->uses_skel_animation = report.uses_skel_animation ? 1 : 0;
    out->uses_material_bindings = report.uses_material_bindings ? 1 : 0;
    out->uses_preview_surface = report.uses_preview_surface ? 1 : 0;
    out->uses_preview_surface_textures = report.uses_preview_surface_textures ? 1 : 0;
    out->uses_lux_lights = report.uses_lux_lights ? 1 : 0;
    out->uses_composed_prim_kind = report.uses_composed_prim_kind ? 1 : 0;
    out->uses_prim_active_opinions = report.uses_prim_active_opinions ? 1 : 0;
    out->uses_kind_active_through_arcs = report.uses_kind_active_through_arcs ? 1 : 0;
    out->uses_custom_data_through_arcs = report.uses_custom_data_through_arcs ? 1 : 0;
    out->uses_physics_scenes = report.uses_physics_scenes ? 1 : 0;
    out->uses_rigid_body_api = report.uses_rigid_body_api ? 1 : 0;
    out->uses_collision_api = report.uses_collision_api ? 1 : 0;
    out->uses_physics_fixed_joints = report.uses_physics_fixed_joints ? 1 : 0;
    out->uses_open_vdb_assets = report.uses_open_vdb_assets ? 1 : 0;
    out->uses_volumes = report.uses_volumes ? 1 : 0;
    out->uses_semantic_labels = report.uses_semantic_labels ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_usdutils_build_spatial_grounding_context(const FreeusdStage* stage, double time,
                                                     FreeusdSpatialGroundingRecord** out_records, size_t* out_count) {
  if (!stage || !stage->inner || !out_records || !out_count) {
    set_error("freeusd_usdutils_build_spatial_grounding_context: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_records = nullptr;
  *out_count = 0;
  try {
    const std::vector<freeusd::usdUtils::EngineSpatialGroundingRecord> records =
        freeusd::usdUtils::BuildEngineSpatialGroundingContext(*stage->inner, time);
    if (records.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    FreeusdSpatialGroundingRecord* out = static_cast<FreeusdSpatialGroundingRecord*>(
        std::calloc(records.size(), sizeof(FreeusdSpatialGroundingRecord)));
    if (!out) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (size_t i = 0; i < records.size(); ++i) {
      const auto& src = records[i];
      FreeusdSpatialGroundingRecord& dst = out[i];
      dst.path_utf8 = dup_cstr(src.path.GetString());
      dst.name_utf8 = dup_cstr(src.name);
      dst.parent_path_utf8 = dup_cstr(src.parent_path.GetString());
      if (!dst.path_utf8 || !dst.name_utf8 || !dst.parent_path_utf8) {
        freeusd_usdutils_spatial_grounding_records_free(out, records.size());
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      const int list_rc = malloc_string_list(src.sibling_names, &dst.sibling_names_utf8, &dst.sibling_name_count);
      if (list_rc != FREEUSD_OK) {
        freeusd_usdutils_spatial_grounding_records_free(out, records.size());
        set_error("out of memory");
        return list_rc;
      }
      if (!src.semantic_label_sets.empty()) {
        dst.semantic_label_sets = static_cast<FreeusdSemanticLabelSet*>(
            std::calloc(src.semantic_label_sets.size(), sizeof(FreeusdSemanticLabelSet)));
        if (!dst.semantic_label_sets) {
          freeusd_usdutils_spatial_grounding_records_free(out, records.size());
          set_error("out of memory");
          return FREEUSD_ERR_INTERNAL;
        }
        dst.semantic_label_set_count = src.semantic_label_sets.size();
        for (size_t j = 0; j < src.semantic_label_sets.size(); ++j) {
          dst.semantic_label_sets[j].name_utf8 = dup_cstr(src.semantic_label_sets[j].name);
          if (!dst.semantic_label_sets[j].name_utf8) {
            freeusd_usdutils_spatial_grounding_records_free(out, records.size());
            set_error("out of memory");
            return FREEUSD_ERR_INTERNAL;
          }
          const int label_rc = malloc_string_list(src.semantic_label_sets[j].labels,
                                                  &dst.semantic_label_sets[j].labels_utf8,
                                                  &dst.semantic_label_sets[j].label_count);
          if (label_rc != FREEUSD_OK) {
            freeusd_usdutils_spatial_grounding_records_free(out, records.size());
            set_error("out of memory");
            return label_rc;
          }
        }
      }
      dst.world_position[0] = src.world_position.x();
      dst.world_position[1] = src.world_position.y();
      dst.world_position[2] = src.world_position.z();
      dst.has_world_bound = src.has_world_bound ? 1 : 0;
      dst.world_bound_dimensions[0] = src.world_bound_dimensions.x();
      dst.world_bound_dimensions[1] = src.world_bound_dimensions.y();
      dst.world_bound_dimensions[2] = src.world_bound_dimensions.z();
      dst.has_mass_kg = src.mass_kg.has_value() ? 1 : 0;
      dst.mass_kg = src.mass_kg.value_or(0.0);
    }
    *out_records = out;
    *out_count = records.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_usdutils_spatial_grounding_records_free(FreeusdSpatialGroundingRecord* records, size_t count) {
  if (!records) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    free_spatial_grounding_record(&records[i]);
  }
  std::free(records);
}

int freeusd_stage_list_semantic_label_sets(const FreeusdStage* stage, const char* prim_path_utf8, char*** out_strings,
                                           size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_semantic_label_sets: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSemantics::SemanticLabelsAPI api =
        freeusd::usdSemantics::SemanticLabelsAPI::ReadFromPrim(stage->inner, p);
    if (!api) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const int rc = malloc_string_list(api.ListLabelSetNames(), out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error("out of memory");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_semantic_labels(const FreeusdStage* stage, const char* prim_path_utf8,
                                       const char* instance_name_utf8, char*** out_strings, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !instance_name_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_read_semantic_labels: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || std::strlen(instance_name_utf8) == 0) {
      set_error("invalid semantic labels argument");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSemantics::SemanticLabelsAPI api =
        freeusd::usdSemantics::SemanticLabelsAPI::ReadFromPrim(stage->inner, p);
    if (!api) {
      set_error("prim not found");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const int rc = malloc_string_list(api.GetLabels(instance_name_utf8), out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error("out of memory");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_material_surface_shader_path(const FreeusdStage* stage, const char* material_path_utf8,
                                                    char** out_shader_path_utf8) {
  if (!stage || !stage->inner || !material_path_utf8 || !out_shader_path_utf8) {
    set_error("freeusd_stage_read_material_surface_shader_path: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_shader_path_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(material_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid material path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdShade::Material mat = freeusd::usdShade::Material::ReadFromPrim(stage->inner, p);
    if (!mat) {
      set_error("material prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const freeusd::sdf::Path shader = mat.GetSurfaceShaderPath();
    if (shader.IsEmpty()) {
      set_error("material has no outputs:surface connection");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(shader.GetString());
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_shader_path_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_preview_surface_diffuse_color(const FreeusdStage* stage, const char* shader_path_utf8,
                                                     double time, float out_rgb[3]) {
  if (!stage || !stage->inner || !shader_path_utf8 || !out_rgb) {
    set_error("freeusd_stage_read_preview_surface_diffuse_color: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  out_rgb[0] = out_rgb[1] = out_rgb[2] = 0.0f;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(shader_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid shader path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdShade::PreviewSurface preview =
        freeusd::usdShade::PreviewSurface::ReadFromPrim(stage->inner, p);
    if (!preview || !preview.IsPreviewSurface()) {
      set_error("shader prim is not UsdPreviewSurface");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Vec3f diffuse{};
    if (!preview.GetDiffuseColor(&diffuse, time)) {
      set_error("inputs:diffuseColor not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_rgb[0] = diffuse.x();
    out_rgb[1] = diffuse.y();
    out_rgb[2] = diffuse.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_preview_surface_emissive_color(const FreeusdStage* stage, const char* shader_path_utf8,
                                                      double time, float out_rgb[3]) {
  return read_preview_surface_color_input(stage, shader_path_utf8, time, out_rgb,
                                          &freeusd::usdShade::PreviewSurface::GetEmissiveColor,
                                          "inputs:emissiveColor not available");
}

int freeusd_stage_read_preview_surface_metallic(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                                float* out_value) {
  return read_preview_surface_scalar_input(stage, shader_path_utf8, time, out_value,
                                           &freeusd::usdShade::PreviewSurface::GetMetallic,
                                           "inputs:metallic not available");
}

int freeusd_stage_read_preview_surface_roughness(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                                 float* out_value) {
  return read_preview_surface_scalar_input(stage, shader_path_utf8, time, out_value,
                                           &freeusd::usdShade::PreviewSurface::GetRoughness,
                                           "inputs:roughness not available");
}

int freeusd_stage_read_preview_surface_opacity(const FreeusdStage* stage, const char* shader_path_utf8, double time,
                                               float* out_value) {
  return read_preview_surface_scalar_input(stage, shader_path_utf8, time, out_value,
                                           &freeusd::usdShade::PreviewSurface::GetOpacity,
                                           "inputs:opacity not available");
}

int freeusd_stage_read_preview_surface_diffuse_texture_asset_path(const FreeusdStage* stage,
                                                                  const char* shader_path_utf8, double time,
                                                                  char** out_path_utf8) {
  if (!stage || !stage->inner || !shader_path_utf8 || !out_path_utf8) {
    set_error("freeusd_stage_read_preview_surface_diffuse_texture_asset_path: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_path_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(shader_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid shader path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdShade::PreviewSurface preview =
        freeusd::usdShade::PreviewSurface::ReadFromPrim(stage->inner, p);
    if (!preview || !preview.IsPreviewSurface()) {
      set_error("shader prim is not UsdPreviewSurface");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string texture_path;
    if (!preview.GetDiffuseTextureAssetPath(&texture_path, time)) {
      set_error("diffuse texture asset path not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(texture_path);
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_path_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_preview_surface_normal_texture_asset_path(const FreeusdStage* stage,
                                                                 const char* shader_path_utf8, double time,
                                                                 char** out_path_utf8) {
  return read_preview_surface_texture_asset_path(stage, shader_path_utf8, time, out_path_utf8,
                                                 &freeusd::usdShade::PreviewSurface::GetNormalTextureAssetPath,
                                                 "normal texture asset path not available");
}

int freeusd_stage_read_preview_surface_occlusion_texture_asset_path(const FreeusdStage* stage,
                                                                    const char* shader_path_utf8, double time,
                                                                    char** out_path_utf8) {
  return read_preview_surface_texture_asset_path(stage, shader_path_utf8, time, out_path_utf8,
                                                 &freeusd::usdShade::PreviewSurface::GetOcclusionTextureAssetPath,
                                                 "occlusion texture asset path not available");
}

int freeusd_stage_read_preview_surface_metallic_texture_asset_path(const FreeusdStage* stage,
                                                                   const char* shader_path_utf8, double time,
                                                                   char** out_path_utf8) {
  return read_preview_surface_texture_asset_path(stage, shader_path_utf8, time, out_path_utf8,
                                                 &freeusd::usdShade::PreviewSurface::GetMetallicTextureAssetPath,
                                                 "metallic texture asset path not available");
}

int freeusd_stage_read_preview_surface_roughness_texture_asset_path(const FreeusdStage* stage,
                                                                    const char* shader_path_utf8, double time,
                                                                    char** out_path_utf8) {
  return read_preview_surface_texture_asset_path(stage, shader_path_utf8, time, out_path_utf8,
                                                 &freeusd::usdShade::PreviewSurface::GetRoughnessTextureAssetPath,
                                                 "roughness texture asset path not available");
}

int freeusd_stage_read_lux_distant_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                                FreeusdLuxDistantLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_distant_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxDistantLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid distant light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::DistantLight light = freeusd::usdLux::DistantLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("distant light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    float angle = 0.0f;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) || !light.GetAngle(&angle, time)) {
      set_error("distant light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->angle = angle;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_lux_sphere_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                               FreeusdLuxSphereLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_sphere_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxSphereLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid sphere light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::SphereLight light = freeusd::usdLux::SphereLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("sphere light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    float radius = 0.0f;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) || !light.GetRadius(&radius, time)) {
      set_error("sphere light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->radius = radius;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_lux_rect_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                             FreeusdLuxRectLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_rect_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxRectLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid rect light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::RectLight light = freeusd::usdLux::RectLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("rect light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    float width = 0.0f;
    float height = 0.0f;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) || !light.GetWidth(&width, time) ||
        !light.GetHeight(&height, time)) {
      set_error("rect light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->width = width;
    out_sample->height = height;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_lux_disk_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                             FreeusdLuxDiskLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_disk_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxDiskLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid disk light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::DiskLight light = freeusd::usdLux::DiskLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("disk light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    float radius = 0.0f;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) || !light.GetRadius(&radius, time)) {
      set_error("disk light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->radius = radius;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_lux_cylinder_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                                 FreeusdLuxCylinderLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_cylinder_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxCylinderLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid cylinder light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::CylinderLight light = freeusd::usdLux::CylinderLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("cylinder light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    float length = 0.0f;
    float radius = 0.0f;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) || !light.GetLength(&length, time) ||
        !light.GetRadius(&radius, time)) {
      set_error("cylinder light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->length = length;
    out_sample->radius = radius;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_lux_dome_light_sample(const FreeusdStage* stage, const char* light_path_utf8, double time,
                                             FreeusdLuxDomeLightSample* out_sample) {
  if (!stage || !stage->inner || !light_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_lux_dome_light_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdLuxDomeLightSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(light_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid dome light path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdLux::DomeLight light = freeusd::usdLux::DomeLight::ReadFromPrim(stage->inner, p);
    if (!light) {
      set_error("dome light prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float intensity = 0.0f;
    freeusd::gf::Vec3f color{};
    std::string texture_file;
    std::string texture_format;
    if (!light.GetIntensity(&intensity, time) || !light.GetColor(&color, time) ||
        !light.GetTextureFileAssetPath(&texture_file, time) || !light.GetTextureFormat(&texture_format, time)) {
      set_error("dome light input not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* file_dup = dup_cstr(texture_file);
    char* format_dup = dup_cstr(texture_format);
    if (!file_dup || !format_dup) {
      std::free(file_dup);
      std::free(format_dup);
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    out_sample->intensity = intensity;
    out_sample->color[0] = color.x();
    out_sample->color[1] = color.y();
    out_sample->color[2] = color.z();
    out_sample->texture_file_asset_path_utf8 = file_dup;
    out_sample->texture_format_utf8 = format_dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_openvdb_asset_info(const FreeusdStage* stage, const char* asset_path_utf8, double time,
                                          char** out_file_path_utf8, char** out_field_name_utf8) {
  if (!stage || !stage->inner || !asset_path_utf8 || !out_file_path_utf8 || !out_field_name_utf8) {
    set_error("freeusd_stage_read_openvdb_asset_info: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_file_path_utf8 = nullptr;
  *out_field_name_utf8 = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(asset_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid OpenVDBAsset path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdVol::OpenVDBAsset asset = freeusd::usdVol::OpenVDBAsset::ReadFromPrim(stage->inner, p);
    if (!asset || !asset.IsOpenVDBAsset()) {
      set_error("OpenVDBAsset prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string file_path;
    std::string field_name;
    if (!asset.GetFilePath(&file_path, time) || !asset.GetFieldName(&field_name, time)) {
      set_error("OpenVDBAsset inputs not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* file_dup = dup_cstr(file_path);
    char* field_dup = dup_cstr(field_name);
    if (!file_dup || !field_dup) {
      std::free(file_dup);
      std::free(field_dup);
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_file_path_utf8 = file_dup;
    *out_field_name_utf8 = field_dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_physics_scene_sample(const FreeusdStage* stage, const char* scene_path_utf8, double time,
                                            FreeusdPhysicsSceneSample* out_sample) {
  if (!stage || !stage->inner || !scene_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_physics_scene_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdPhysicsSceneSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(scene_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid PhysicsScene path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdPhysics::PhysicsScene scene = freeusd::usdPhysics::PhysicsScene::ReadFromPrim(stage->inner, p);
    if (!scene || !scene.IsPhysicsScene()) {
      set_error("PhysicsScene prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::gf::Vec3f gravity_direction{};
    float gravity_magnitude = 0.0f;
    if (!scene.GetGravityDirection(&gravity_direction, time) || !scene.GetGravityMagnitude(&gravity_magnitude, time)) {
      set_error("PhysicsScene gravity inputs not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->gravity_direction[0] = gravity_direction.x();
    out_sample->gravity_direction[1] = gravity_direction.y();
    out_sample->gravity_direction[2] = gravity_direction.z();
    out_sample->gravity_magnitude = gravity_magnitude;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_physics_rigid_body_sample(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                 FreeusdPhysicsRigidBodySample* out_sample) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_physics_rigid_body_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdPhysicsRigidBodySample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid PhysicsRigidBodyAPI prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdPhysics::RigidBodyAPI body = freeusd::usdPhysics::RigidBodyAPI::ReadFromPrim(stage->inner, p);
    if (!body || !body.IsRigidBodyAPI()) {
      set_error("PhysicsRigidBodyAPI prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float mass = 0.0f;
    if (!body.GetMass(&mass, time)) {
      set_error("PhysicsRigidBodyAPI mass not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    bool kinematic_enabled = false;
    const bool has_kinematic = body.GetKinematicEnabled(&kinematic_enabled, time);
    out_sample->mass = mass;
    out_sample->has_kinematic_enabled = has_kinematic ? 1 : 0;
    out_sample->kinematic_enabled = kinematic_enabled ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_physics_collision_sample(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                                FreeusdPhysicsCollisionSample* out_sample) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_physics_collision_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdPhysicsCollisionSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid PhysicsCollisionAPI prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdPhysics::CollisionAPI collision =
        freeusd::usdPhysics::CollisionAPI::ReadFromPrim(stage->inner, p);
    if (!collision || !collision.IsCollisionAPI()) {
      set_error("PhysicsCollisionAPI prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    bool collision_enabled = false;
    if (!collision.GetCollisionEnabled(&collision_enabled, time)) {
      set_error("PhysicsCollisionAPI collisionEnabled not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->collision_enabled = collision_enabled ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_physics_mass_sample(const FreeusdStage* stage, const char* prim_path_utf8, double time,
                                           FreeusdPhysicsMassSample* out_sample) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_physics_mass_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdPhysicsMassSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid PhysicsMassAPI prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdPhysics::MassAPI mass_api = freeusd::usdPhysics::MassAPI::ReadFromPrim(stage->inner, p);
    if (!mass_api || !mass_api.IsMassAPI()) {
      set_error("PhysicsMassAPI prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    float density = 0.0f;
    freeusd::gf::Vec3f center_of_mass{};
    if (!mass_api.GetDensity(&density, time) || !mass_api.GetCenterOfMass(&center_of_mass, time)) {
      set_error("PhysicsMassAPI inputs not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    out_sample->density = density;
    out_sample->center_of_mass[0] = center_of_mass.x();
    out_sample->center_of_mass[1] = center_of_mass.y();
    out_sample->center_of_mass[2] = center_of_mass.z();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_physics_fixed_joint_sample(const FreeusdStage* stage, const char* joint_path_utf8, double time,
                                                  FreeusdPhysicsFixedJointSample* out_sample) {
  if (!stage || !stage->inner || !joint_path_utf8 || !out_sample) {
    set_error("freeusd_stage_read_physics_fixed_joint_sample: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_sample = FreeusdPhysicsFixedJointSample{};
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(joint_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid PhysicsFixedJoint prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdPhysics::FixedJoint joint = freeusd::usdPhysics::FixedJoint::ReadFromPrim(stage->inner, p);
    if (!joint || !joint.IsFixedJoint()) {
      set_error("PhysicsFixedJoint prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    freeusd::sdf::Path body0;
    freeusd::sdf::Path body1;
    bool joint_enabled = false;
    if (!joint.GetBody0(&body0) || !joint.GetBody1(&body1) || !joint.GetJointEnabled(&joint_enabled, time)) {
      set_error("PhysicsFixedJoint inputs not available");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* body0_dup = dup_cstr(body0.GetString());
    char* body1_dup = dup_cstr(body1.GetString());
    if (!body0_dup || !body1_dup) {
      std::free(body0_dup);
      std::free(body1_dup);
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    out_sample->body0_path_utf8 = body0_dup;
    out_sample->body1_path_utf8 = body1_dup;
    out_sample->joint_enabled = joint_enabled ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_read_skel_joint_names(const FreeusdStage* stage, const char* skeleton_path_utf8, char*** out_strings,
                                        size_t* out_count) {
  if (!stage || !stage->inner || !skeleton_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_read_skel_joint_names: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(skeleton_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid skeleton path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const freeusd::usdSkel::Skeleton skel =
        freeusd::usdSkel::Skeleton::ReadFromPrim(stage->inner, p);
    if (!skel) {
      set_error("skeleton prim not found or invalid");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const std::vector<std::string> names = skel.GetJointNames();
    const int ml = malloc_string_list(names, out_strings, out_count);
    if (ml != FREEUSD_OK) {
      if (ml == FREEUSD_ERR_INTERNAL) {
        set_error("out of memory");
      }
      return ml;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_resolve_prim_active(const FreeusdStage* stage, const char* prim_path_utf8, int* out_active) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_active) {
    set_error("freeusd_stage_resolve_prim_active: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    *out_active = stage->inner->ResolvePrimActive(p) ? 1 : 0;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_resolve_has_prim_active_opinion(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_resolve_has_prim_active_opinion: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->ResolveHasPrimActiveOpinion(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_resolve_prim_specifier_kind(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_resolve_prim_specifier_kind: null argument");
    return -FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return -FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int k = static_cast<int>(stage->inner->ResolvePrimSpecifierKind(p));
    clear_error();
    return k;
  } catch (const std::exception& e) {
    set_error(e.what());
    return -FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return -FREEUSD_ERR_INTERNAL;
  }
}

char* freeusd_stage_resolve_prim_kind(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_resolve_prim_kind: null argument");
    return nullptr;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return nullptr;
    }
    if (!stage->inner->ResolveHasPrimKind(p)) {
      clear_error();
      return nullptr;
    }
    const freeusd::tf::Token t = stage->inner->ResolvePrimKind(p);
    const std::string s = t.GetText();
    if (s.empty()) {
      clear_error();
      return nullptr;
    }
    clear_error();
    return dup_cstr(s);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

int freeusd_stage_resolve_has_prim_kind(const FreeusdStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_stage_resolve_has_prim_kind: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->ResolveHasPrimKind(p) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_prim_custom_data(const FreeusdStage* stage, const char* prim_path_utf8,
                                                const char* key_utf8, char** out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !key_utf8 || !out_value) {
    set_error("freeusd_stage_get_composed_prim_custom_data: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_value = nullptr;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->GetComposedPrimCustomData(p, std::string{key_utf8}, &v)) {
      set_error("no customData key on composed prim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string s;
    if (v.GetString(&s)) {
      *out_value = dup_cstr(s);
      if (!*out_value) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    freeusd::tf::Token tok;
    if (v.GetToken(&tok)) {
      s = tok.GetText();
      *out_value = dup_cstr(s);
      if (!*out_value) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    set_error("customData value is not string or token (use C++ API for other types)");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_prim_custom_data_int64(const FreeusdStage* stage, const char* prim_path_utf8,
                                                      const char* key_utf8, int64_t* out_value) {
  if (!stage || !stage->inner || !prim_path_utf8 || !key_utf8 || !out_value) {
    set_error("freeusd_stage_get_composed_prim_custom_data_int64: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::vt::Value v;
    if (!stage->inner->GetComposedPrimCustomData(p, std::string{key_utf8}, &v)) {
      set_error("no customData key on composed prim");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::int64_t i64 = 0;
    if (v.GetInt64(&i64)) {
      *out_value = i64;
      clear_error();
      return FREEUSD_OK;
    }
    std::int32_t i32 = 0;
    if (v.GetInt32(&i32)) {
      *out_value = static_cast<int64_t>(i32);
      clear_error();
      return FREEUSD_OK;
    }
    bool b = false;
    if (v.GetBool(&b)) {
      *out_value = b ? 1 : 0;
      clear_error();
      return FREEUSD_OK;
    }
    set_error("customData value is not int or bool (use string API or C++ for other types)");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_prim_custom_data_key_in_any_layer(const FreeusdStage* stage, const char* prim_path_utf8,
                                                     const char* key_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !key_utf8) {
    set_error("freeusd_stage_prim_custom_data_key_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  if (key_utf8[0] == '\0') {
    set_error("empty customData key");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out = stage->inner->PrimCustomDataKeyInAnyLayer(p, std::string{key_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prim_custom_data_keys(const FreeusdStage* stage, const char* prim_path_utf8,
                                                      char*** out_keys, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_keys || !out_count) {
    set_error("freeusd_stage_list_composed_prim_custom_data_keys: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_keys = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> keys = stage->inner->ListComposedPrimCustomDataKeys(p);
    if (keys.empty()) {
      clear_error();
      return FREEUSD_OK;
    }
    char** arr = static_cast<char**>(std::malloc(keys.size() * sizeof(char*)));
    if (!arr) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
      arr[i] = dup_cstr(keys[i]);
      if (!arr[i]) {
        for (std::size_t j = 0; j < i; ++j) {
          std::free(arr[j]);
        }
        std::free(arr);
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
    }
    *out_keys = arr;
    *out_count = keys.size();
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_custom_layer_data_utf8(const FreeusdStage* stage, const char* key_utf8, char** out_value) {
  if (!stage || !stage->inner || !key_utf8 || !out_value) {
    set_error("freeusd_stage_get_composed_custom_layer_data_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_value = nullptr;
  if (key_utf8[0] == '\0') {
    set_error("empty customLayerData key");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    freeusd::vt::Value v;
    if (!stage->inner->GetComposedCustomLayerData(std::string{key_utf8}, &v)) {
      set_error("no customLayerData key on composed stage");
      return FREEUSD_ERR_NOT_FOUND;
    }
    std::string s;
    if (v.GetString(&s)) {
      *out_value = dup_cstr(s);
      if (!*out_value) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    freeusd::tf::Token tok;
    if (v.GetToken(&tok)) {
      s = tok.GetText();
      *out_value = dup_cstr(s);
      if (!*out_value) {
        set_error("out of memory");
        return FREEUSD_ERR_INTERNAL;
      }
      clear_error();
      return FREEUSD_OK;
    }
    set_error("customLayerData value is not string or token (use C++ API for other types)");
    return FREEUSD_ERR_NOT_FOUND;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_custom_layer_data_key_in_any_layer(const FreeusdStage* stage, const char* key_utf8) {
  if (!stage || !stage->inner || !key_utf8) {
    set_error("freeusd_stage_custom_layer_data_key_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const int out = stage->inner->CustomLayerDataKeyInAnyLayer(std::string{key_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_custom_layer_data_keys(const FreeusdStage* stage, char*** out_keys, size_t* out_count) {
  if (!stage || !stage->inner || !out_keys || !out_count) {
    set_error("freeusd_stage_list_composed_custom_layer_data_keys: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_keys = nullptr;
  *out_count = 0;
  try {
    const std::vector<std::string> keys = stage->inner->ListComposedCustomLayerDataKeys();
    const int rc = malloc_string_list(keys, out_keys, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_get_composed_prim_variant_selection_utf8(const FreeusdStage* stage, const char* prim_path_utf8,
                                                           const char* variant_set_utf8, char** out_selected_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !variant_set_utf8 || !out_selected_utf8) {
    set_error("freeusd_stage_get_composed_prim_variant_selection_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_selected_utf8 = nullptr;
  if (variant_set_utf8[0] == '\0') {
    set_error("empty variant set name");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    std::string name;
    if (!stage->inner->GetComposedPrimVariantSelection(p, std::string{variant_set_utf8}, &name)) {
      set_error("no composed variantSelection for set");
      return FREEUSD_ERR_NOT_FOUND;
    }
    char* dup = dup_cstr(name);
    if (!dup) {
      set_error("out of memory");
      return FREEUSD_ERR_INTERNAL;
    }
    *out_selected_utf8 = dup;
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_prim_variant_selection_set_in_any_layer(const FreeusdStage* stage, const char* prim_path_utf8,
                                                          const char* variant_set_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !variant_set_utf8) {
    set_error("freeusd_stage_prim_variant_selection_set_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out =
        stage->inner->PrimVariantSelectionSetInAnyLayer(p, std::string{variant_set_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prim_variant_selection_sets_utf8(const FreeusdStage* stage, const char* prim_path_utf8,
                                                                  char*** out_strings, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_composed_prim_variant_selection_sets_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> items = stage->inner->ListComposedPrimVariantSelectionSets(p);
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prim_variant_set_names_utf8(const FreeusdStage* stage, const char* prim_path_utf8,
                                                            char*** out_strings, size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_composed_prim_variant_set_names_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> items = stage->inner->ListComposedPrimVariantSetNames(p);
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_prim_variant_set_declared_in_any_layer(const FreeusdStage* stage, const char* prim_path_utf8,
                                                         const char* variant_set_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !variant_set_name_utf8) {
    set_error("freeusd_stage_prim_variant_set_declared_in_any_layer: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const int out =
        stage->inner->PrimVariantSetDeclaredInAnyLayer(p, std::string{variant_set_name_utf8}) ? 1 : 0;
    clear_error();
    return out;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_stage_list_composed_prim_variant_names_utf8(const FreeusdStage* stage, const char* prim_path_utf8,
                                                        const char* variant_set_name_utf8, char*** out_strings,
                                                        size_t* out_count) {
  if (!stage || !stage->inner || !prim_path_utf8 || !variant_set_name_utf8 || !out_strings || !out_count) {
    set_error("freeusd_stage_list_composed_prim_variant_names_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  *out_strings = nullptr;
  *out_count = 0;
  if (variant_set_name_utf8[0] == '\0') {
    set_error("empty variant set name");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const freeusd::sdf::Path p = freeusd::sdf::Path::FromString(prim_path_utf8);
    if (p.IsEmpty() || !p.IsPrimPath()) {
      set_error("invalid prim path");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    const std::vector<std::string> items =
        stage->inner->GetComposedPrimVariantNames(p, std::string{variant_set_name_utf8});
    if (items.empty()) {
      set_error("variant set not declared on composed stage");
      return FREEUSD_ERR_NOT_FOUND;
    }
    const int rc = malloc_string_list(items, out_strings, out_count);
    if (rc != FREEUSD_OK) {
      set_error(rc == FREEUSD_ERR_INTERNAL ? "out of memory" : "invalid argument");
      return rc;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  } catch (...) {
    set_error("unknown exception");
    return FREEUSD_ERR_INTERNAL;
  }
}


// ---- Spec-driven composition engine ----

FreeusdComposedStage* freeusd_composed_stage_open_utf8(const char* root_path_utf8, int load_payloads) {
  if (!root_path_utf8 || !*root_path_utf8) {
    set_error("freeusd_composed_stage_open_utf8: empty path");
    return nullptr;
  }
  try {
    freeusd::compose::StageOptions opt;
    opt.load_payloads = load_payloads != 0;
    std::string err;
    auto stage = freeusd::compose::ComposedStage::Open(root_path_utf8, opt, &err);
    if (!stage) {
      set_error(err.empty() ? "cannot open stage" : err);
      return nullptr;
    }
    clear_error();
    return new FreeusdComposedStage{std::move(stage)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

FreeusdComposedStage* freeusd_composed_stage_open_ex_utf8(const char* root_path_utf8, const char* load_rules_utf8,
                                                          const char* population_mask_utf8) {
  if (!root_path_utf8 || !*root_path_utf8) {
    set_error("freeusd_composed_stage_open_ex_utf8: empty path");
    return nullptr;
  }
  try {
    freeusd::compose::StageOptions opt;
    std::string err;
    if (!freeusd::compose::ParseLoadRulesAndMask(load_rules_utf8 ? load_rules_utf8 : "",
                                                 population_mask_utf8 ? population_mask_utf8 : "", &opt, &err)) {
      set_error(err);
      return nullptr;
    }
    auto stage = freeusd::compose::ComposedStage::Open(root_path_utf8, opt, &err);
    if (!stage) {
      set_error(err.empty() ? "cannot open stage" : err);
      return nullptr;
    }
    clear_error();
    return new FreeusdComposedStage{std::move(stage)};
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  } catch (...) {
    set_error("unknown exception");
    return nullptr;
  }
}

int freeusd_composed_stage_prim_load_state(const FreeusdComposedStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) return -1;
  const auto* p = stage->inner->GetPrim(prim_path_utf8);
  if (!p) return -1;
  return (p->loaded ? 1 : 0) | (p->has_payload ? 2 : 0);
}

void freeusd_composed_stage_free(FreeusdComposedStage* stage) { delete stage; }

namespace {
std::vector<std::string> SplitPurposes(const char* text) {
  std::vector<std::string> out;
  std::string cur;
  for (const char* c = text ? text : ""; ; ++c) {
    if (*c == ',' || *c == 0) {
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
      if (*c == 0) break;
    } else if (*c != ' ') {
      cur += *c;
    }
  }
  if (out.empty()) out.push_back("default");
  return out;
}
}  // namespace

int freeusd_composed_stage_local_transform(const FreeusdComposedStage* stage, const char* prim_path_utf8, double time,
                                           double out_matrix[16], int* out_resets) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_matrix || !stage->inner->GetPrim(prim_path_utf8)) return -1;
  freeusd::gf::Matrix4d m;
  bool resets = false;
  freeusd::compose::ComputeLocalTransform(*stage->inner, prim_path_utf8, time, &m, &resets);
  std::copy(m.m.begin(), m.m.end(), out_matrix);
  if (out_resets) *out_resets = resets ? 1 : 0;
  return 0;
}

int freeusd_composed_stage_local_to_world(const FreeusdComposedStage* stage, const char* prim_path_utf8, double time,
                                          double out_matrix[16]) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_matrix || !stage->inner->GetPrim(prim_path_utf8)) return -1;
  const auto m = freeusd::compose::ComputeLocalToWorldTransform(*stage->inner, prim_path_utf8, time);
  std::copy(m.m.begin(), m.m.end(), out_matrix);
  return 0;
}

int freeusd_composed_stage_world_bound(const FreeusdComposedStage* stage, const char* prim_path_utf8, double time,
                                       const char* purposes_utf8, double out_min[3], double out_max[3]) {
  if (!stage || !stage->inner || !prim_path_utf8 || !out_min || !out_max || !stage->inner->GetPrim(prim_path_utf8)) {
    return -1;
  }
  const auto b =
      freeusd::compose::ComputeWorldBound(*stage->inner, prim_path_utf8, time, SplitPurposes(purposes_utf8)).Aligned();
  if (b.IsEmpty()) return 0;
  for (int k = 0; k < 3; ++k) {
    out_min[k] = b.min[static_cast<std::size_t>(k)];
    out_max[k] = b.max[static_cast<std::size_t>(k)];
  }
  return 1;
}

char* freeusd_composed_stage_geom_json_utf8(const FreeusdComposedStage* stage, double time, const char* purposes_utf8) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_geom_json_utf8: null stage");
    return nullptr;
  }
  try {
    clear_error();
    return dup_cstr(freeusd::compose::GeomToJson(*stage->inner, time, SplitPurposes(purposes_utf8)));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_to_json_utf8(const FreeusdComposedStage* stage) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_to_json_utf8: null stage");
    return nullptr;
  }
  try {
    clear_error();
    return dup_cstr(freeusd::compose::ToJson(*stage->inner));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

size_t freeusd_composed_stage_error_count(const FreeusdComposedStage* stage) {
  return stage && stage->inner ? stage->inner->Errors().size() : 0;
}

char* freeusd_composed_stage_error_utf8(const FreeusdComposedStage* stage, size_t index) {
  if (!stage || !stage->inner || index >= stage->inner->Errors().size()) {
    set_error("freeusd_composed_stage_error_utf8: index out of range");
    return nullptr;
  }
  clear_error();
  return dup_cstr(stage->inner->Errors()[index]);
}

int freeusd_composed_stage_prim_paths_utf8(const FreeusdComposedStage* stage, char*** out_paths, size_t* out_count) {
  if (!stage || !stage->inner || !out_paths || !out_count) {
    set_error("freeusd_composed_stage_prim_paths_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  std::vector<std::string> paths;
  for (const auto& p : stage->inner->Prims()) {
    if (p.path != "/") paths.push_back(p.path);
  }
  *out_count = paths.size();
  *out_paths = static_cast<char**>(std::calloc(paths.empty() ? 1 : paths.size(), sizeof(char*)));
  if (!*out_paths) {
    set_error("out of memory");
    return FREEUSD_ERR_INTERNAL;
  }
  for (std::size_t i = 0; i < paths.size(); ++i) (*out_paths)[i] = dup_cstr(paths[i]);
  clear_error();
  return FREEUSD_OK;
}

int freeusd_composed_stage_specifier(const FreeusdComposedStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !stage->inner->GetPrim(prim_path_utf8)) return -1;
  return stage->inner->ResolveSpecifier(prim_path_utf8);
}

char* freeusd_composed_stage_value_at_time_json_utf8(const FreeusdComposedStage* stage, const char* attr_path_utf8,
                                                     double time) {
  if (!stage || !stage->inner || !attr_path_utf8) {
    set_error("freeusd_composed_stage_value_at_time_json_utf8: null argument");
    return nullptr;
  }
  freeusd::usdc::Value v;
  if (!stage->inner->ResolveAtTime(attr_path_utf8, time, &v)) {
    set_error("no value");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::compose::ValueToJson(v));
}

char* freeusd_composed_stage_to_json_ex_utf8(const FreeusdComposedStage* stage, unsigned flags) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_to_json_ex_utf8: null stage");
    return nullptr;
  }
  try {
    clear_error();
    freeusd::compose::JsonOptions options;
    options.schema = (flags & FREEUSD_COMPOSE_JSON_SCHEMA) != 0;
    return dup_cstr(freeusd::compose::ToJson(*stage->inner, options));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_composed_stage_is_a(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                const char* schema_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !schema_name_utf8 || !stage->inner->GetPrim(prim_path_utf8))
    return -1;
  return stage->inner->IsA(prim_path_utf8, schema_name_utf8) ? 1 : 0;
}

int freeusd_composed_stage_has_api(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                   const char* api_name_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8 || !api_name_utf8 || !stage->inner->GetPrim(prim_path_utf8))
    return -1;
  return stage->inner->HasAPI(prim_path_utf8, api_name_utf8) ? 1 : 0;
}

char* freeusd_composed_stage_value_or_fallback_json_utf8(const FreeusdComposedStage* stage,
                                                         const char* attr_path_utf8, double time) {
  if (!stage || !stage->inner || !attr_path_utf8) {
    set_error("freeusd_composed_stage_value_or_fallback_json_utf8: null argument");
    return nullptr;
  }
  freeusd::usdc::Value v;
  if (!stage->inner->ResolveAtTimeOrFallback(attr_path_utf8, time, &v)) {
    set_error("no value");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::compose::ValueToJson(v));
}

namespace {
std::string PathListJson(const std::vector<std::string>& paths) {
  std::string out = "[";
  for (std::size_t i = 0; i < paths.size(); ++i) {
    if (i) out += ",";
    out += "\"";
    for (char c : paths[i]) {
      if (c == '"' || c == '\\') out += '\\';
      out += c;
    }
    out += "\"";
  }
  return out + "]";
}
}  // namespace

char* freeusd_composed_stage_collection_paths_json_utf8(const FreeusdComposedStage* stage,
                                                        const char* collection_path_utf8) {
  if (!stage || !stage->inner || !collection_path_utf8) {
    set_error("freeusd_composed_stage_collection_paths_json_utf8: null argument");
    return nullptr;
  }
  std::string err;
  const auto paths = freeusd::compose::ComputeCollectionIncludedPaths(*stage->inner, collection_path_utf8, &err);
  if (!err.empty()) {
    set_error(err);
    return nullptr;
  }
  clear_error();
  return dup_cstr(PathListJson(paths));
}

int freeusd_composed_stage_collection_includes(const FreeusdComposedStage* stage, const char* collection_path_utf8,
                                               const char* path_utf8) {
  if (!stage || !stage->inner || !collection_path_utf8 || !path_utf8) return -1;
  std::string err;
  const bool in = freeusd::compose::CollectionIncludesPath(*stage->inner, collection_path_utf8, path_utf8, &err);
  if (!err.empty()) {
    set_error(err);
    return -1;
  }
  return in ? 1 : 0;
}

char* freeusd_composed_stage_match_path_expression_json_utf8(const FreeusdComposedStage* stage,
                                                             const char* expression_utf8, const char* anchor_utf8,
                                                             int include_properties) {
  if (!stage || !stage->inner || !expression_utf8) {
    set_error("freeusd_composed_stage_match_path_expression_json_utf8: null argument");
    return nullptr;
  }
  std::string err;
  const auto paths = freeusd::compose::MatchPathExpression(*stage->inner, expression_utf8,
                                                           anchor_utf8 ? anchor_utf8 : "/", include_properties != 0, &err);
  if (!err.empty()) {
    set_error(err);
    return nullptr;
  }
  clear_error();
  return dup_cstr(PathListJson(paths));
}

const char* freeusd_schema_registry_version(void) { return freeusd::compose::SchemaRegistry::SourceVersion(); }

char* freeusd_schema_registry_json_utf8(void) {
  try {
    clear_error();
    return dup_cstr(freeusd::compose::SchemaRegistryToJson());
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_layer_convert_file_utf8(const char* in_path_utf8, const char* out_path_utf8) {
  return freeusd_layer_convert_file_with_crate_version_utf8(in_path_utf8, out_path_utf8, nullptr);
}

char* freeusd_usdc_file_version_utf8(const char* path_utf8) {
  if (!path_utf8 || !*path_utf8) {
    set_error("freeusd_usdc_file_version_utf8: empty path");
    return nullptr;
  }
  std::FILE* f = std::fopen(path_utf8, "rb");
  unsigned char head[16] = {0};
  const std::size_t n = f ? std::fread(head, 1, sizeof head, f) : 0;
  if (f) std::fclose(f);
  if (n < 11 || std::memcmp(head, "PXR-USDC", 8) != 0) {
    set_error(std::string("not a .usdc file: ") + path_utf8);
    return nullptr;
  }
  clear_error();
  return dup_cstr(std::to_string(head[8]) + "." + std::to_string(head[9]) + "." + std::to_string(head[10]));
}

int freeusd_layer_convert_file_with_crate_version_utf8(const char* in_path_utf8, const char* out_path_utf8,
                                                       const char* crate_version_utf8) {
  if (!in_path_utf8 || !out_path_utf8 || !*in_path_utf8 || !*out_path_utf8) {
    set_error("freeusd_layer_convert_file_utf8: empty path");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  freeusd::usdc::WriteOptions wopts;
  if (crate_version_utf8 && *crate_version_utf8 && !freeusd::usdc::ParseCrateVersion(crate_version_utf8, &wopts.version)) {
    set_error(std::string("bad crate version '") + crate_version_utf8 + "'");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const std::string out = out_path_utf8;
    auto ends = [&](const char* ext) {
      const std::string e = ext;
      return out.size() >= e.size() && out.compare(out.size() - e.size(), e.size(), e) == 0;
    };
    if (!ends(".usda") && !ends(".usdc")) {
      set_error("output must end in .usda or .usdc");
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    freeusd::compose::LayerCache cache;
    std::string err;
    auto layer = cache.Open(in_path_utf8, "", &err);
    if (!layer) {
      set_error(err.empty() ? "cannot read layer" : err);
      return FREEUSD_ERR_PARSE;
    }
    if (ends(".usdc")) {
      if (!freeusd::usdc::WriteCrateFile(layer->Data(), out, &err, wopts)) {
        set_error(err);
        return FREEUSD_ERR_INTERNAL;
      }
    } else {
      const std::string text = freeusd::usdc::ExportToUsda(layer->Data());
      std::FILE* f = std::fopen(out.c_str(), "wb");
      if (!f || std::fwrite(text.data(), 1, text.size(), f) != text.size()) {
        if (f) std::fclose(f);
        set_error("cannot write " + out);
        return FREEUSD_ERR_INTERNAL;
      }
      std::fclose(f);
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_layer_load_file_utf8(FreeusdLayer* layer, const char* path_utf8) {
  if (!layer || !layer->inner || !path_utf8 || !*path_utf8) {
    set_error("freeusd_layer_load_file_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const auto r = freeusd::io::usda::LoadFromFile(path_utf8, layer->inner);
    if (!r.ok) {
      set_error(r.message.empty() ? "cannot load layer" : r.message);
      return FREEUSD_ERR_PARSE;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_layer_save_file_utf8(const FreeusdLayer* layer, const char* path_utf8) {
  if (!layer || !layer->inner || !path_utf8 || !*path_utf8) {
    set_error("freeusd_layer_save_file_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    const auto r = freeusd::io::usda::SaveToFile(path_utf8, *layer->inner);
    if (!r.ok) {
      set_error(r.message.empty() ? "cannot save layer" : r.message);
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  }
}

int freeusd_ar_is_package_relative_path_utf8(const char* path_utf8) {
  return path_utf8 && freeusd::ar::IsPackageRelativePath(path_utf8) ? 1 : 0;
}

char* freeusd_ar_join_package_relative_path_utf8(const char* package_utf8, const char* packaged_utf8) {
  if (!package_utf8 || !packaged_utf8) {
    set_error("freeusd_ar_join_package_relative_path_utf8: null argument");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::ar::JoinPackageRelativePath(package_utf8, packaged_utf8));
}

int freeusd_ar_split_package_relative_path_utf8(const char* path_utf8, int innermost, char** out_package,
                                                char** out_packaged) {
  if (!path_utf8 || !out_package || !out_packaged) {
    set_error("freeusd_ar_split_package_relative_path_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  const auto parts = innermost ? freeusd::ar::SplitPackageRelativePathInner(path_utf8)
                               : freeusd::ar::SplitPackageRelativePathOuter(path_utf8);
  *out_package = dup_cstr(parts.first);
  *out_packaged = dup_cstr(parts.second);
  clear_error();
  return FREEUSD_OK;
}

char* freeusd_ar_anchor_asset_path_utf8(const char* asset_path_utf8, const char* anchor_utf8) {
  if (!asset_path_utf8 || !anchor_utf8) {
    set_error("freeusd_ar_anchor_asset_path_utf8: null argument");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::ar::AnchorAssetPath(asset_path_utf8, anchor_utf8));
}

int freeusd_ar_asset_exists_utf8(const char* path_utf8) {
  return path_utf8 && freeusd::ar::AssetExists(path_utf8) ? 1 : 0;
}

char* freeusd_evaluate_variable_expression_json_utf8(const char* expression_utf8, const char* variables_usda_utf8) {
  if (!expression_utf8) {
    set_error("freeusd_evaluate_variable_expression_json_utf8: null expression");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::compose::EvaluateVariableExpressionJson(expression_utf8,
                                                                   variables_usda_utf8 ? variables_usda_utf8 : ""));
}

char* freeusd_spline_evaluate_json_utf8(const char* type_name_utf8, const char* spline_usda_utf8, const double* times,
                                        size_t count) {
  if (!type_name_utf8 || !spline_usda_utf8 || (count && !times)) {
    set_error("freeusd_spline_evaluate_json_utf8: null argument");
    return nullptr;
  }
  clear_error();
  return dup_cstr(freeusd::usdc::EvaluateSplineJson(type_name_utf8, spline_usda_utf8,
                                                    std::vector<double>(times, times + count)));
}

char* freeusd_composed_stage_evaluated_value_at_time_json_utf8(const FreeusdComposedStage* stage,
                                                              const char* attr_path_utf8, double time) {
  if (!stage || !stage->inner || !attr_path_utf8) {
    set_error("freeusd_composed_stage_evaluated_value_at_time_json_utf8: null argument");
    return nullptr;
  }
  freeusd::usdc::Value v;
  if (!stage->inner->ResolveAtTime(attr_path_utf8, time, &v)) {
    set_error("no value");
    return nullptr;
  }
  stage->inner->EvaluateAssetPaths(attr_path_utf8, &v);
  clear_error();
  return dup_cstr(freeusd::compose::ValueToJson(v));
}

}  // extern "C"

namespace {
FreeusdStageEditor* WrapEditor(std::unique_ptr<freeusd::compose::StageEditor> ed, const std::string& err) {
  if (!ed) {
    set_error(err.empty() ? "cannot open stage" : err);
    return nullptr;
  }
  clear_error();
  auto* out = new FreeusdStageEditor;
  out->inner = std::move(ed);
  return out;
}
}  // namespace

FreeusdStageEditor* freeusd_stage_editor_open_utf8(const char* root_path_utf8) {
  if (!root_path_utf8) {
    set_error("freeusd_stage_editor_open_utf8: null path");
    return nullptr;
  }
  try {
    std::string err;
    auto ed = freeusd::compose::StageEditor::Open(root_path_utf8, &err);
    return WrapEditor(std::move(ed), err);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

FreeusdStageEditor* freeusd_stage_editor_create_new_utf8(const char* root_path_utf8) {
  if (!root_path_utf8) {
    set_error("freeusd_stage_editor_create_new_utf8: null path");
    return nullptr;
  }
  try {
    std::string err;
    auto ed = freeusd::compose::StageEditor::CreateNew(root_path_utf8, &err);
    return WrapEditor(std::move(ed), err);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_stage_editor_apply_utf8(FreeusdStageEditor* editor, const char* const* words, size_t count) {
  if (!editor || !editor->inner || (!words && count)) {
    set_error("freeusd_stage_editor_apply_utf8: null argument");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    std::vector<std::string> cmd;
    for (size_t i = 0; i < count; ++i) cmd.emplace_back(words[i] ? words[i] : "");
    std::string err;
    if (!editor->inner->Apply(cmd, &err)) {
      set_error(err);
      return FREEUSD_ERR_INVALID_ARGUMENT;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  }
}

char* freeusd_stage_editor_export_usda_utf8(FreeusdStageEditor* editor, const char* layer_identifier_utf8) {
  if (!editor || !editor->inner) {
    set_error("freeusd_stage_editor_export_usda_utf8: null editor");
    return nullptr;
  }
  try {
    clear_error();
    return dup_cstr(editor->inner->ExportUsda(layer_identifier_utf8 ? layer_identifier_utf8 : ""));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_stage_editor_to_json_utf8(FreeusdStageEditor* editor) {
  if (!editor || !editor->inner) {
    set_error("freeusd_stage_editor_to_json_utf8: null editor");
    return nullptr;
  }
  try {
    clear_error();
    return dup_cstr(freeusd::compose::ToJson(editor->inner->Stage()));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_stage_editor_save(FreeusdStageEditor* editor) {
  if (!editor || !editor->inner) {
    set_error("freeusd_stage_editor_save: null editor");
    return FREEUSD_ERR_INVALID_ARGUMENT;
  }
  try {
    std::string err;
    if (!editor->inner->Save(&err)) {
      set_error(err);
      return FREEUSD_ERR_INTERNAL;
    }
    clear_error();
    return FREEUSD_OK;
  } catch (const std::exception& e) {
    set_error(e.what());
    return FREEUSD_ERR_INTERNAL;
  }
}

void freeusd_stage_editor_free(FreeusdStageEditor* editor) { delete editor; }

int freeusd_composed_stage_bound_material_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                               const char* purpose_utf8, char** out_material_utf8,
                                               char** out_binding_utf8) {
  if (out_material_utf8) *out_material_utf8 = nullptr;
  if (out_binding_utf8) *out_binding_utf8 = nullptr;
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_composed_stage_bound_material_utf8: null argument");
    return -1;
  }
  try {
    clear_error();
    if (!stage->inner->GetPrim(prim_path_utf8) || std::string(prim_path_utf8) == "/") return -1;
    freeusd::compose::BoundMaterial b;
    if (!freeusd::compose::ComputeBoundMaterial(*stage->inner, prim_path_utf8, purpose_utf8 ? purpose_utf8 : "", &b)) {
      return 0;
    }
    if (out_material_utf8 && !b.material.empty()) *out_material_utf8 = dup_cstr(b.material);
    if (out_binding_utf8) *out_binding_utf8 = dup_cstr(b.binding);
    return 1;
  } catch (const std::exception& e) {
    set_error(e.what());
    return -1;
  }
}

char* freeusd_composed_stage_material_bindings_json_utf8(const FreeusdComposedStage* stage, const char* purposes_utf8) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_material_bindings_json_utf8: null stage");
    return nullptr;
  }
  try {
    std::vector<std::string> ps;
    std::string cur;
    for (const char* c = purposes_utf8 ? purposes_utf8 : "";; ++c) {
      if (*c == ',' || *c == 0) {
        if (!cur.empty()) ps.push_back(cur);
        cur.clear();
        if (*c == 0) break;
      } else if (*c != ' ') {
        cur += *c;
      }
    }
    if (ps.empty()) ps.push_back("allPurpose");
    clear_error();
    return dup_cstr(freeusd::compose::MaterialBindingsToJson(*stage->inner, ps));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

namespace {
std::string JsonStrings(const std::vector<std::string>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) s += (i ? ",\"" : "\"") + v[i] + "\"";
  return s + "]";
}
}  // namespace

char* freeusd_composed_stage_value_producing_attributes_json_utf8(const FreeusdComposedStage* stage,
                                                                  const char* attr_path_utf8, int shader_outputs_only) {
  if (!stage || !stage->inner || !attr_path_utf8) {
    set_error("freeusd_composed_stage_value_producing_attributes_json_utf8: null argument");
    return nullptr;
  }
  try {
    clear_error();
    return dup_cstr(JsonStrings(
        freeusd::compose::ComputeValueProducingAttributes(*stage->inner, attr_path_utf8, shader_outputs_only != 0)));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_composed_stage_material_source_utf8(const FreeusdComposedStage* stage, const char* material_path_utf8,
                                                const char* terminal_utf8, const char* render_context_utf8,
                                                char** out_shader_utf8, char** out_output_name_utf8) {
  if (out_shader_utf8) *out_shader_utf8 = nullptr;
  if (out_output_name_utf8) *out_output_name_utf8 = nullptr;
  if (!stage || !stage->inner || !material_path_utf8 || !terminal_utf8) {
    set_error("freeusd_composed_stage_material_source_utf8: null argument");
    return -1;
  }
  try {
    freeusd::compose::MaterialSource s;
    clear_error();
    if (!freeusd::compose::ComputeMaterialSource(*stage->inner, material_path_utf8, terminal_utf8,
                                                 render_context_utf8 ? render_context_utf8 : "", &s)) {
      return 0;
    }
    if (out_shader_utf8) *out_shader_utf8 = dup_cstr(s.shader);
    if (out_output_name_utf8) *out_output_name_utf8 = dup_cstr(s.output_name);
    return 1;
  } catch (const std::exception& e) {
    set_error(e.what());
    return -1;
  }
}

char* freeusd_composed_stage_coord_sys_bindings_json_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_composed_stage_coord_sys_bindings_json_utf8: null argument");
    return nullptr;
  }
  try {
    std::string out = "[";
    bool first = true;
    for (const auto& b : freeusd::compose::ComputeCoordSysBindings(*stage->inner, prim_path_utf8)) {
      out += (first ? "" : ",") + JsonStrings({b.name, b.binding, b.target});
      first = false;
    }
    clear_error();
    return dup_cstr(out + "]");
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_shade_network_json_utf8(const FreeusdComposedStage* stage, const char* render_contexts_utf8) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_shade_network_json_utf8: null stage");
    return nullptr;
  }
  try {
    std::vector<std::string> ctxs;
    std::string cur;
    for (const char* c = render_contexts_utf8 ? render_contexts_utf8 : "";; ++c) {
      if (*c == ',' || *c == 0) {
        ctxs.push_back(cur);
        cur.clear();
        if (*c == 0) break;
      } else if (*c != ' ') {
        cur += *c;
      }
    }
    clear_error();
    return dup_cstr(freeusd::compose::ShadeNetworkToJson(*stage->inner, ctxs));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_skinned_points_json_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                      double time) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_composed_stage_skinned_points_json_utf8: null argument");
    return nullptr;
  }
  try {
    std::vector<std::array<double, 3>> pts;
    std::string err;
    if (!freeusd::compose::ComputeSkinnedPoints(*stage->inner, prim_path_utf8, time, &pts, &err)) {
      set_error(err);
      return nullptr;
    }
    std::string out = "[";
    char buf[96];
    for (std::size_t i = 0; i < pts.size(); ++i) {
      std::snprintf(buf, sizeof buf, "%s[%.17g,%.17g,%.17g]", i ? "," : "", pts[i][0], pts[i][1], pts[i][2]);
      out += buf;
    }
    clear_error();
    return dup_cstr(out + "]");
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_skinned_json_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                               double time) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_composed_stage_skinned_json_utf8: null argument");
    return nullptr;
  }
  try {
    const std::string out = freeusd::compose::SkinnedPrimToJson(*stage->inner, prim_path_utf8, time);
    if (out.empty()) {
      set_error(std::string(prim_path_utf8) + " is not skinned");
      return nullptr;
    }
    clear_error();
    return dup_cstr(out);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_skel_json_utf8(const FreeusdComposedStage* stage, const char* times_utf8) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_skel_json_utf8: null stage");
    return nullptr;
  }
  try {
    std::vector<double> times;
    std::string cur;
    for (const char* c = times_utf8 ? times_utf8 : "";; ++c) {
      if (*c == ',' || *c == 0) {
        if (!cur.empty()) times.push_back(std::stod(cur));
        cur.clear();
        if (*c == 0) break;
      } else if (*c != ' ') {
        cur += *c;
      }
    }
    if (times.empty()) times.push_back(0);
    clear_error();
    return dup_cstr(freeusd::compose::SkelToJson(*stage->inner, times));
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_composed_stage_light_link_utf8(const FreeusdComposedStage* stage, const char* light_path_utf8,
                                           const char* prim_path_utf8, int shadow) {
  if (!stage || !stage->inner || !light_path_utf8 || !prim_path_utf8) {
    set_error("freeusd_composed_stage_light_link_utf8: null argument");
    return -1;
  }
  try {
    clear_error();
    return shadow ? freeusd::compose::LightShadows(*stage->inner, light_path_utf8, prim_path_utf8)
                  : freeusd::compose::LightIlluminates(*stage->inner, light_path_utf8, prim_path_utf8);
  } catch (const std::exception& e) {
    set_error(e.what());
    return -1;
  }
}

char* freeusd_composed_stage_light_list_json_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                  int consult_model_hierarchy_cache) {
  if (!stage || !stage->inner || !prim_path_utf8) {
    set_error("freeusd_composed_stage_light_list_json_utf8: null argument");
    return nullptr;
  }
  try {
    const auto mode = consult_model_hierarchy_cache ? freeusd::compose::LightListMode::kConsultModelHierarchyCache
                                                    : freeusd::compose::LightListMode::kIgnoreCache;
    auto out = JsonStrings(freeusd::compose::ComputeLightList(*stage->inner, prim_path_utf8, mode));
    clear_error();
    return dup_cstr(out);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

int freeusd_composed_stage_collision_enabled_utf8(const FreeusdComposedStage* stage, const char* group_a_utf8,
                                                  const char* group_b_utf8) {
  if (!stage || !stage->inner || !group_a_utf8 || !group_b_utf8) {
    set_error("freeusd_composed_stage_collision_enabled_utf8: null argument");
    return -1;
  }
  try {
    clear_error();
    return freeusd::compose::ComputeCollisionGroupTable(*stage->inner).IsCollisionEnabled(group_a_utf8, group_b_utf8);
  } catch (const std::exception& e) {
    set_error(e.what());
    return -1;
  }
}

char* freeusd_composed_stage_render_settings_json_utf8(const FreeusdComposedStage* stage, const char* namespaces_csv_utf8) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_render_settings_json_utf8: null stage");
    return nullptr;
  }
  try {
    std::vector<std::string> ns;
    std::string cur;
    for (const char* c = namespaces_csv_utf8 ? namespaces_csv_utf8 : "";; ++c) {
      if (*c == ',' || *c == '\0') {
        if (!cur.empty()) ns.push_back(cur);
        cur.clear();
        if (*c == '\0') break;
      } else {
        cur += *c;
      }
    }
    auto out = freeusd::compose::RenderSettingsToJson(*stage->inner, ns);
    clear_error();
    return dup_cstr(out);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_render_settings_path_utf8(const FreeusdComposedStage* stage) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_render_settings_path_utf8: null stage");
    return nullptr;
  }
  try {
    auto out = freeusd::compose::StageRenderSettingsPath(*stage->inner);
    clear_error();
    return dup_cstr(out);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

char* freeusd_composed_stage_lux_physics_json_utf8(const FreeusdComposedStage* stage) {
  if (!stage || !stage->inner) {
    set_error("freeusd_composed_stage_lux_physics_json_utf8: null stage");
    return nullptr;
  }
  try {
    auto out = freeusd::compose::LuxPhysicsToJson(*stage->inner);
    clear_error();
    return dup_cstr(out);
  } catch (const std::exception& e) {
    set_error(e.what());
    return nullptr;
  }
}

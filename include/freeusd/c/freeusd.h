/**
 * @file freeusd.h
 * SPDX-License-Identifier: MIT
 *
 * @brief Stable C ABI for FreeUSD (implemented in C++; no OpenUSD/Pixar code).
 *
 * Threading: unless documented otherwise, do not use the same @c FreeusdLayer /
 * @c FreeusdStage from multiple threads concurrently. @c freeusd_last_error_message
 * is thread-local.
 *
 * String ownership: functions returning @c char* allocate with @c malloc; free with
 * @c freeusd_string_free. Functions taking @c const char* do not take ownership.
 */

#ifndef FREEUSD_C_FREEUSD_H
#define FREEUSD_C_FREEUSD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Symbol visibility for the C API (define @c FREEUSD_C_SHARED + platform exports when building a shared lib). */
#ifndef FREEUSD_C_API
#  define FREEUSD_C_API
#endif

/** Result / error code (0 = success). */
enum FreeusdResult {
  FREEUSD_OK = 0,
  FREEUSD_ERR_INVALID_ARGUMENT = 1,
  FREEUSD_ERR_PARSE = 2,
  FREEUSD_ERR_NOT_FOUND = 3,
  FREEUSD_ERR_INTERNAL = 4,
};

typedef struct FreeusdLayer FreeusdLayer;
typedef struct FreeusdLayerStack FreeusdLayerStack;
typedef struct FreeusdStage FreeusdStage;

/** Project version string (static storage; do not free). */
FREEUSD_C_API const char* freeusd_version_string(void);

/** USDC crate file magic / identifier prefix (``PXR-USDC``; static storage; do not free). */
FREEUSD_C_API const char* freeusd_usdc_crate_identifier_utf8(void);

/**
 * Sniff-only classification of a file on disk (reads a prefix; no full ``.usdc`` decode).
 * Values match @c freeusd::usd::crate::UsdFileKind.
 */
enum FreeusdUsdFileKind {
  FREEUSD_USD_FILE_IO_OR_EMPTY = 0,
  FREEUSD_USD_FILE_USDA_ASCII = 1,
  FREEUSD_USD_FILE_USDC_CRATE = 2,
  FREEUSD_USD_FILE_UNKNOWN = 3,
};

/**
 * Reads the first bytes of @p path_utf8. On @ref FREEUSD_OK, @p *out_kind is set to @ref FreeusdUsdFileKind.
 * When the kind is @ref FREEUSD_USD_FILE_IO_OR_EMPTY and diagnostics were recorded, @p *out_detail_utf8 may be a
 * malloc'd UTF-8 string (free with @ref freeusd_string_free); otherwise @p *out_detail_utf8 is NULL.
 * Pass @c NULL for @p out_detail_utf8 if details are not needed.
 */
FREEUSD_C_API int freeusd_detect_usd_file_kind_from_path_utf8(const char* path_utf8, int* out_kind,
                                                               char** out_detail_utf8);

/** Fixed-size USDC crate bootstrap (``ReadUsdCrateBootstrapFromPath``); matches C++ logical fields. */
typedef struct FreeusdUsdcBootstrap {
  uint8_t file_version_major;
  uint8_t file_version_minor;
  uint8_t file_version_patch;
  uint8_t reserved[5]; /**< Pad so @c toc_byte_offset is 8-byte aligned (portable C layout). */
  int64_t toc_byte_offset;
} FreeusdUsdcBootstrap;

#if defined(__cplusplus)
static_assert(sizeof(FreeusdUsdcBootstrap) == 16u, "FreeusdUsdcBootstrap must be 16 bytes (FFI)");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(FreeusdUsdcBootstrap) == 16u, "FreeusdUsdcBootstrap must be 16 bytes (FFI)");
#endif

/**
 * Reads the 88-byte USDC bootstrap from @p path_utf8 (little-endian TOC offset). On @ref FREEUSD_OK,
 * @p *out_bootstrap is filled; otherwise it is zeroed and @ref freeusd_last_error_message describes the failure.
 */
FREEUSD_C_API int freeusd_read_usdc_bootstrap_from_path_utf8(const char* path_utf8,
                                                              FreeusdUsdcBootstrap* out_bootstrap);

/** One USDC TOC section record on disk (``ReadUsdCrateTocFromPath``); **32** bytes per entry, little-endian ints. */
typedef struct FreeusdUsdcTocSection {
  char name[16]; /**< NUL-terminated or NUL-padded section key (at most 15 chars + NUL). */
  int64_t start_byte_offset;
  int64_t size_bytes;
} FreeusdUsdcTocSection;

#if defined(__cplusplus)
static_assert(sizeof(FreeusdUsdcTocSection) == 32u, "FreeusdUsdcTocSection must be 32 bytes (FFI)");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(FreeusdUsdcTocSection) == 32u, "FreeusdUsdcTocSection must be 32 bytes (FFI)");
#endif

/**
 * Reads the USDC table of contents after the bootstrap. On @ref FREEUSD_OK, @p *out_total_section_count is the
 * count from the file, @p *out_sections_returned equals that count, and @p *out_sections points to a malloc'd
 * array of @p *out_sections_returned elements (or NULL when the count is zero). Free with @ref freeusd_usdc_toc_sections_free.
 * Fails with @ref FREEUSD_ERR_INVALID_ARGUMENT if @p max_sections is zero, or @ref FREEUSD_ERR_PARSE if the file
 * count exceeds @p max_sections or the file is too short.
 */
FREEUSD_C_API int freeusd_read_usdc_toc_from_path_utf8(const char* path_utf8, uint64_t max_sections,
                                                       uint64_t* out_total_section_count,
                                                       FreeusdUsdcTocSection** out_sections,
                                                       uint64_t* out_sections_returned);

/** Frees @p sections from @ref freeusd_read_usdc_toc_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_usdc_toc_sections_free(FreeusdUsdcTocSection* sections);

/**
 * Reads one USDC TOC section payload by name. On @ref FREEUSD_OK, @p *out_bytes points to a malloc'd byte buffer of
 * @p *out_size bytes (or NULL when the section exists but is empty). Free the allocation with @ref freeusd_bytes_free.
 * Fails with @ref FREEUSD_ERR_NOT_FOUND if the section is absent, @ref FREEUSD_ERR_INVALID_ARGUMENT for null pointers
 * / empty names, or @ref FREEUSD_ERR_PARSE when the payload exceeds @p max_bytes or cannot be read fully.
 */
FREEUSD_C_API int freeusd_read_usdc_section_bytes_from_path_utf8(const char* path_utf8, const char* section_name_utf8,
                                                                 uint64_t max_bytes, uint8_t** out_bytes,
                                                                 uint64_t* out_size);

/** Frees byte buffers returned by @ref freeusd_read_usdc_section_bytes_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_bytes_free(void* bytes);

/**
 * Reads the validated ``TOKENS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_read_usdc_token_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                               uint64_t max_total_bytes, char*** out_strings,
                                                               size_t* out_count);

/**
 * Reads the validated ``STRINGS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_read_usdc_string_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                                uint64_t max_total_bytes, char*** out_strings,
                                                                size_t* out_count);

/**
 * Reads the validated ``PATHS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_read_usdc_path_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                              uint64_t max_total_bytes, char*** out_paths,
                                                              size_t* out_count);

/** One row from the validated fixture-oriented ``FIELDS`` table (``ReadUsdCrateFieldsTableFromPath``). */
typedef struct FreeusdUsdcFieldEntry {
  uint64_t token_index;
  uint64_t value_type_token_index;
} FreeusdUsdcFieldEntry;

#if defined(__cplusplus)
static_assert(sizeof(FreeusdUsdcFieldEntry) == 16u, "FreeusdUsdcFieldEntry must be 16 bytes (FFI)");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(FreeusdUsdcFieldEntry) == 16u, "FreeusdUsdcFieldEntry must be 16 bytes (FFI)");
#endif

/**
 * Reads the validated ``FIELDS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_entries / @p *out_count use @ref freeusd_usdc_fields_entries_free.
 */
FREEUSD_C_API int freeusd_read_usdc_fields_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                                uint64_t max_total_bytes,
                                                                FreeusdUsdcFieldEntry** out_entries, size_t* out_count);

/** Frees @p entries from @ref freeusd_read_usdc_fields_table_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_usdc_fields_entries_free(FreeusdUsdcFieldEntry* entries);

/** One row from the validated fixture-oriented ``SPECS`` table (``ReadUsdCrateSpecsTableFromPath``). */
typedef struct FreeusdUsdcSpecEntry {
  uint64_t path_index;
  uint64_t field_set_index;
  uint64_t spec_type;
} FreeusdUsdcSpecEntry;

#if defined(__cplusplus)
static_assert(sizeof(FreeusdUsdcSpecEntry) == 24u, "FreeusdUsdcSpecEntry must be 24 bytes (FFI)");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(FreeusdUsdcSpecEntry) == 24u, "FreeusdUsdcSpecEntry must be 24 bytes (FFI)");
#endif

/**
 * Reads the validated ``SPECS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_entries / @p *out_count use @ref freeusd_usdc_specs_entries_free.
 */
FREEUSD_C_API int freeusd_read_usdc_specs_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                               uint64_t max_total_bytes,
                                                               FreeusdUsdcSpecEntry** out_entries, size_t* out_count);

/** Frees @p entries from @ref freeusd_read_usdc_specs_table_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_usdc_specs_entries_free(FreeusdUsdcSpecEntry* entries);

/** One field set from the validated fixture-oriented ``FIELDSETS`` table. */
typedef struct FreeusdUsdcFieldSet {
  uint64_t field_count;
  uint64_t* field_indices;
} FreeusdUsdcFieldSet;

/**
 * Reads the validated ``FIELDSETS`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_sets / @p *out_count use @ref freeusd_usdc_fieldsets_free.
 */
FREEUSD_C_API int freeusd_read_usdc_fieldsets_table_from_path_utf8(const char* path_utf8, uint64_t max_field_sets,
                                                                   uint64_t max_fields_per_set,
                                                                   uint64_t max_total_bytes,
                                                                   FreeusdUsdcFieldSet** out_sets, size_t* out_count);

/** Frees @p sets from @ref freeusd_read_usdc_fieldsets_table_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_usdc_fieldsets_free(FreeusdUsdcFieldSet* sets, size_t count);

/** One opaque value blob from the validated fixture-oriented ``VALUES`` table. */
typedef struct FreeusdUsdcValueBlob {
  uint64_t byte_count;
  uint8_t* bytes;
} FreeusdUsdcValueBlob;

/**
 * Reads the validated ``VALUES`` table payload from a shared test fixture style ``.usdc`` file.
 * On @ref FREEUSD_OK, @p *out_blobs / @p *out_count use @ref freeusd_usdc_values_blobs_free.
 */
FREEUSD_C_API int freeusd_read_usdc_values_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                              uint64_t max_total_bytes,
                                                              FreeusdUsdcValueBlob** out_blobs, size_t* out_count);

/** Frees @p blobs from @ref freeusd_read_usdc_values_table_from_path_utf8 (safe on NULL). */
FREEUSD_C_API void freeusd_usdc_values_blobs_free(FreeusdUsdcValueBlob* blobs, size_t count);

/** Fixture-oriented typed value kinds in the ``VALUES`` table. */
typedef enum FreeusdUsdcTypedValueKind {
  FREEUSD_USDC_VALUE_OPAQUE = 0,
  FREEUSD_USDC_VALUE_INT32 = 1,
  FREEUSD_USDC_VALUE_FLOAT = 2,
  FREEUSD_USDC_VALUE_TOKEN_INDEX = 3,
  FREEUSD_USDC_VALUE_BOOL = 4,
  FREEUSD_USDC_VALUE_DOUBLE = 5,
  FREEUSD_USDC_VALUE_INT64 = 6,
  FREEUSD_USDC_VALUE_STRING_UTF8 = 7,
  FREEUSD_USDC_VALUE_VEC3F = 8,
  FREEUSD_USDC_VALUE_STRING_INDEX = 9,
  FREEUSD_USDC_VALUE_VEC3D = 10,
  FREEUSD_USDC_VALUE_INT32_ARRAY = 11,
  FREEUSD_USDC_VALUE_FLOAT_ARRAY = 12,
  FREEUSD_USDC_VALUE_DOUBLE_ARRAY = 13,
  FREEUSD_USDC_VALUE_VEC2F = 14,
  FREEUSD_USDC_VALUE_VEC4F = 15,
  FREEUSD_USDC_VALUE_VEC2D = 16,
  FREEUSD_USDC_VALUE_QUATF = 17,
  FREEUSD_USDC_VALUE_QUATD = 18,
  FREEUSD_USDC_VALUE_TOKEN_INDEX_ARRAY = 19,
} FreeusdUsdcTypedValueKind;

typedef struct FreeusdUsdcTypedValue {
  uint64_t kind;
  uint64_t byte_count;
  uint8_t* bytes;
  int32_t int32_value;
  float float_value;
  uint64_t token_index;
  int bool_value;
  double double_value;
  int64_t int64_value;
  char* string_utf8;
  float vec3f_value[3];
  uint64_t string_index;
  double vec3d_value[3];
  int32_t* int32_array;
  size_t int32_array_count;
  float* float_array;
  size_t float_array_count;
  double* double_array;
  size_t double_array_count;
  float vec2f_value[2];
  float vec4f_value[4];
  double vec2d_value[2];
  /** Quaternion components in ``(w, i, j, k)`` order. */
  float quatf_value[4];
  /** Double quaternion components in ``(w, i, j, k)`` order. */
  double quatd_value[4];
  uint64_t* token_index_array;
  size_t token_index_array_count;
} FreeusdUsdcTypedValue;

FREEUSD_C_API int freeusd_read_usdc_typed_values_table_from_path_utf8(const char* path_utf8, uint64_t max_entries,
                                                                      uint64_t max_total_bytes,
                                                                      FreeusdUsdcTypedValue** out_values,
                                                                      size_t* out_count);

FREEUSD_C_API void freeusd_usdc_typed_values_free(FreeusdUsdcTypedValue* values, size_t count);

/** Reads the embedded ``USDA`` crate section as UTF-8 text (fixture-oriented bridge). */
FREEUSD_C_API int freeusd_read_usdc_usda_section_from_path_utf8(const char* path_utf8, uint64_t max_text_bytes,
                                                              char** out_text_utf8);

/**
 * Last error message for the calling thread, valid until the next FreeUSD C API
 * call on this thread. Never null (empty string if no error was recorded).
 */
FREEUSD_C_API const char* freeusd_last_error_message(void);

/** Free strings returned by FreeUSD C API (e.g. @ref freeusd_layer_save_usda_to_string). */
FREEUSD_C_API void freeusd_string_free(char* s);

/** Create an anonymous in-memory layer. @p identifier may be NULL. */
FREEUSD_C_API FreeusdLayer* freeusd_layer_new_anonymous(const char* identifier);

FREEUSD_C_API void freeusd_layer_free(FreeusdLayer* layer);

/**
 * Replace layer contents by parsing @p usda_text (USDA subset supported by FreeUSD).
 * On failure the layer may be cleared; see @ref freeusd_last_error_message.
 */
FREEUSD_C_API int freeusd_layer_load_usda_from_string(FreeusdLayer* layer, const char* usda_text);

/**
 * Serialize layer to USDA text. Returns malloc'd UTF-8 string or NULL on failure.
 * Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_layer_save_usda_to_string(const FreeusdLayer* layer);

/** Layer identifier (may be empty). Returns malloc'd UTF-8; free with @ref freeusd_string_free. */
FREEUSD_C_API char* freeusd_layer_get_identifier_utf8(const FreeusdLayer* layer);

/**
 * All prim paths with authored data in this layer (stable sort).
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_layer_list_prim_paths(const FreeusdLayer* layer, char*** out_paths, size_t* out_count);

/** Layer `documentation` string (may be empty). Returns malloc'd UTF-8; free with @ref freeusd_string_free. */
FREEUSD_C_API char* freeusd_layer_get_documentation_utf8(const FreeusdLayer* layer);

/** 1 if the layer has @c defaultPrim, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_layer_has_default_prim(const FreeusdLayer* layer);

/**
 * Root @c defaultPrim name. On @ref FREEUSD_OK, @p *out_prim_name is malloc'd UTF-8; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unset.
 */
FREEUSD_C_API int freeusd_layer_get_default_prim_utf8(const FreeusdLayer* layer, char** out_prim_name);

/**
 * Layer @c subLayers asset paths (order preserved; may be empty).
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_layer_list_sub_layers(const FreeusdLayer* layer, char*** out_paths, size_t* out_count);

/**
 * Build a stage from a root layer (shares ownership of the layer; keep @p layer
 * alive for the stage lifetime, or attach and retain as needed).
 */
FREEUSD_C_API FreeusdStage* freeusd_stage_attach_root_layer(const FreeusdLayer* layer);

/**
 * Ordered layer stack (strongest first). Append layers with @ref freeusd_layer_stack_append
 * then @ref freeusd_stage_attach_layer_stack (layers remain owned by their @c FreeusdLayer handles).
 */
FREEUSD_C_API FreeusdLayerStack* freeusd_layer_stack_new(void);
FREEUSD_C_API void freeusd_layer_stack_free(FreeusdLayerStack* stack);
FREEUSD_C_API void freeusd_layer_stack_clear(FreeusdLayerStack* stack);
FREEUSD_C_API void freeusd_layer_stack_append(FreeusdLayerStack* stack, const FreeusdLayer* layer);

/** Strongest-first layer count for @p stage (same order as composition). */
FREEUSD_C_API int freeusd_stage_compose_layer_count(const FreeusdStage* stage, size_t* out_count);

/**
 * Build a stage from a non-empty stack (strongest layer is first appended). Returns NULL if empty.
 */
FREEUSD_C_API FreeusdStage* freeusd_stage_attach_layer_stack(const FreeusdLayerStack* stack);

/**
 * Open a USDA root file from disk and build a composed stage (optionally stacking authored @c subLayers).
 *
 * @p sublayer_policy: @c 0 = root file only (@c RootLayerSublayersPolicy::None), @c 1 = immediate @c subLayers only
 * (@c Shallow), @c 2 = depth-first nested @c subLayers (@c DepthFirst, default in C++).
 *
 * On success the stage owns all loaded layers internally (not exposed as @c FreeusdLayer). On failure returns NULL;
 * see @ref freeusd_last_error_message.
 */
FREEUSD_C_API FreeusdStage* freeusd_stage_open_from_root_file_utf8(const char* layer_path_utf8, int sublayer_policy);

FREEUSD_C_API void freeusd_stage_free(FreeusdStage* stage);

/**
 * Stage pseudo-root path (typically @c \"/\"). Returns malloc'd UTF-8; free with @ref freeusd_string_free.
 * Returns NULL on error.
 */
FREEUSD_C_API char* freeusd_stage_get_pseudo_root_path_utf8(const FreeusdStage* stage);

/**
 * Composed strongest-first @c startTimeCode (first layer that authors it).
 * On @ref FREEUSD_OK, @p *out_has is 1 and @p *out_value is set, or @p *out_has is 0 if unset.
 */
FREEUSD_C_API int freeusd_stage_get_start_time_code(const FreeusdStage* stage, double* out_value, int* out_has);

/** Composed @c endTimeCode (see @ref freeusd_stage_get_start_time_code). */
FREEUSD_C_API int freeusd_stage_get_end_time_code(const FreeusdStage* stage, double* out_value, int* out_has);

/** Composed @c timeCodesPerSecond (see @ref freeusd_stage_get_start_time_code). */
FREEUSD_C_API int freeusd_stage_get_time_codes_per_second(const FreeusdStage* stage, double* out_value, int* out_has);

/** Composed @c framesPerSecond (see @ref freeusd_stage_get_start_time_code). */
FREEUSD_C_API int freeusd_stage_get_frames_per_second(const FreeusdStage* stage, double* out_value, int* out_has);

/** Composed @c framePrecision (see @ref freeusd_stage_get_start_time_code; @p out_value is int64 for C ABI width). */
FREEUSD_C_API int freeusd_stage_get_frame_precision(const FreeusdStage* stage, int64_t* out_value, int* out_has);

/** Composed @c metersPerUnit (see @ref freeusd_stage_get_start_time_code). */
FREEUSD_C_API int freeusd_stage_get_meters_per_unit(const FreeusdStage* stage, double* out_value, int* out_has);

/**
 * Composed @c upAxis string (strongest layer that authors it).
 * On @ref FREEUSD_OK, @p *out_axis_utf8 is malloc'd UTF-8; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unset.
 */
FREEUSD_C_API int freeusd_stage_get_up_axis_utf8(const FreeusdStage* stage, char** out_axis_utf8);

/**
 * Composed @c primOrder from the strongest layer that authors a non-empty list.
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free (possibly empty).
 */
FREEUSD_C_API int freeusd_stage_list_prim_order_paths_utf8(const FreeusdStage* stage, char*** out_paths,
                                                          size_t* out_count);

/**
 * Sorted union of prim paths across all composed layers.
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_prim_paths(const FreeusdStage* stage, char*** out_paths,
                                                         size_t* out_count);

/** 1 if the root (strongest) layer has @c defaultPrim, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_default_prim(const FreeusdStage* stage);

/**
 * Root layer @c defaultPrim name. On @ref FREEUSD_OK, @p *out_prim_name is malloc'd; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unset.
 */
FREEUSD_C_API int freeusd_stage_get_default_prim_utf8(const FreeusdStage* stage, char** out_prim_name);

/**
 * List direct child prim paths under @p parent_prim_utf8 (union across composed layers; stable sort).
 * On @ref FREEUSD_OK, sets @p *out_paths to a malloc'd array of @p *out_count malloc'd UTF-8 strings.
 * Free with @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_child_paths(const FreeusdStage* stage, const char* parent_prim_utf8,
                                                  char*** out_paths, size_t* out_count);

FREEUSD_C_API void freeusd_path_list_free(char** paths, size_t count);

/** Free @p values from @ref freeusd_stage_list_field_sample_times (single malloc block). */
FREEUSD_C_API void freeusd_double_array_free(double* values);

/**
 * Concatenated relationship targets (strongest layer first, then next layer’s targets, etc.).
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count follow @ref freeusd_stage_list_child_paths ownership.
 */
FREEUSD_C_API int freeusd_stage_list_relationship_targets(const FreeusdStage* stage, const char* prim_path_utf8,
                                                          const char* rel_name_utf8, char*** out_paths,
                                                          size_t* out_count);

/** 1 if any composed layer authors @p rel_name_utf8 on @p prim_path_utf8, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_relationship(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* rel_name_utf8);

/** 1 iff any composed layer authors a layer @c relocates entry with source @p from_prim_utf8, 0 if not, negative on error. */
FREEUSD_C_API int freeusd_stage_relocate_source_in_any_layer(const FreeusdStage* stage, const char* from_prim_utf8);

/**
 * Composed relocate target for source @p from_prim_utf8 (strongest layer wins).
 * On @ref FREEUSD_OK, @p *out_target_utf8 is malloc'd absolute prim path; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if no relocate maps that source.
 */
FREEUSD_C_API int freeusd_stage_get_composed_relocate_target_utf8(const FreeusdStage* stage, const char* from_prim_utf8,
                                                                   char** out_target_utf8);

/**
 * Sorted composed relocate pairs (see @ref freeusd::usd::Stage::ListComposedRelocates).
 * Each string is @c "FROM" + U+001F + @c "TO" (UTF-8 prim paths). On @ref FREEUSD_OK, @p *out_strings / @p *out_count
 * use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_relocate_pairs_utf8(const FreeusdStage* stage, char*** out_strings,
                                                                  size_t* out_count);

/** 1 iff any composed layer authors @c prefixSubstitutions for @p from_prefix_utf8, 0 if not, negative on error. */
FREEUSD_C_API int freeusd_stage_prefix_substitution_key_in_any_layer(const FreeusdStage* stage,
                                                                       const char* from_prefix_utf8);

/**
 * Composed @c prefixSubstitutions target for @p from_prefix_utf8 (strongest layer wins).
 * On @ref FREEUSD_OK, @p *out_to_prefix_utf8 is malloc'd UTF-8; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unmapped; @ref FREEUSD_ERR_INVALID_ARGUMENT if @p from_prefix_utf8 is empty.
 */
FREEUSD_C_API int freeusd_stage_get_composed_prefix_substitution_utf8(const FreeusdStage* stage,
                                                                      const char* from_prefix_utf8,
                                                                      char** out_to_prefix_utf8);

/**
 * Sorted composed @c prefixSubstitutions pairs (see @ref freeusd::usd::Stage::ListComposedPrefixSubstitutions).
 * Each string is @c "FROM" + U+001F + @c "TO" (UTF-8 path prefixes). On @ref FREEUSD_OK, @p *out_strings / @p *out_count
 * use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_prefix_substitution_pairs_utf8(const FreeusdStage* stage,
                                                                             char*** out_strings, size_t* out_count);

/**
 * Concatenated prim @c references (strongest layer first). Each string is canonical authored form
 * (@c \@asset\@ optional @c \<\/PrimPath\> tail), matching @c PrimReference::FormatAuthoredForUsda.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_prim_references(const FreeusdStage* stage, const char* prim_path_utf8,
                                                     char*** out_strings, size_t* out_count);

/** 1 if @ref freeusd_stage_list_prim_references would return a non-empty list, 0 if empty, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_prim_references(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Concatenated @c inherits targets (absolute prim paths as UTF-8, strongest layer first).
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_prim_inherits(const FreeusdStage* stage, const char* prim_path_utf8,
                                                   char*** out_paths, size_t* out_count);

/** 1 if @ref freeusd_stage_list_prim_inherits would return a non-empty list, 0 if empty, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_prim_inherits(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Concatenated @c specializes targets (absolute prim paths as UTF-8, strongest layer first).
 * On @ref FREEUSD_OK, @p *out_paths / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_prim_specializes(const FreeusdStage* stage, const char* prim_path_utf8,
                                                      char*** out_paths, size_t* out_count);

/** 1 if @ref freeusd_stage_list_prim_specializes would return a non-empty list, 0 if empty, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_prim_specializes(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Concatenated @c payload entries (strongest layer first; same string encoding as @ref freeusd_stage_list_prim_references).
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_prim_payloads(const FreeusdStage* stage, const char* prim_path_utf8,
                                                   char*** out_strings, size_t* out_count);

/** 1 if @ref freeusd_stage_list_prim_payloads would return a non-empty list, 0 if empty, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_prim_payloads(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Sorted union of authored attribute field names on @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_names / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_field_names(const FreeusdStage* stage, const char* prim_path_utf8,
                                                          char*** out_names, size_t* out_count);

/**
 * Sorted union of relationship names on @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_names / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_relationship_names(const FreeusdStage* stage,
                                                                 const char* prim_path_utf8, char*** out_names,
                                                                 size_t* out_count);

/** 1 if prim path exists on the composed stage, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_prim_is_valid(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Compute the prim's local transform using the validated `usdGeom::Xformable` subset.
 * On @ref FREEUSD_OK, @p out_row_major receives 16 doubles in row-major order.
 * Returns @ref FREEUSD_ERR_NOT_FOUND for invalid prims.
 */
FREEUSD_C_API int freeusd_stage_compute_local_transform_matrix4d(const FreeusdStage* stage, const char* prim_path_utf8,
                                                                 double time, double* out_row_major);

/**
 * Compute the prim's local-to-world transform using the validated `usdGeom::Xformable` subset.
 * On @ref FREEUSD_OK, @p out_row_major receives 16 doubles in row-major order.
 * Returns @ref FREEUSD_ERR_NOT_FOUND for invalid prims.
 */
FREEUSD_C_API int freeusd_stage_compute_local_to_world_transform_matrix4d(const FreeusdStage* stage,
                                                                          const char* prim_path_utf8, double time,
                                                                          double* out_row_major);

/**
 * Compute inherited `visibility` using the validated `usdGeom::Imageable` subset.
 * On @ref FREEUSD_OK, @p out_visible receives 0 or 1.
 * Returns @ref FREEUSD_ERR_NOT_FOUND for invalid prims.
 */
FREEUSD_C_API int freeusd_stage_compute_imageable_visibility(const FreeusdStage* stage, const char* prim_path_utf8,
                                                             double time, int* out_visible);

/**
 * Compute inherited `purpose` using the validated `usdGeom::Imageable` subset.
 * On @ref FREEUSD_OK, @p *out_purpose_utf8 is malloc'd UTF-8; free with @ref freeusd_string_free.
 * Returns @ref FREEUSD_ERR_NOT_FOUND for invalid prims.
 */
FREEUSD_C_API int freeusd_stage_compute_imageable_purpose_utf8(const FreeusdStage* stage, const char* prim_path_utf8,
                                                               double time, char** out_purpose_utf8);

/**
 * Compute the prim's local-space bounds using the validated `usdGeom::Boundable` subset.
 * On @ref FREEUSD_OK, @p out_min_* and @p out_max_* receive the box corners. Empty boxes are reported as
 * @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_compute_boundable_local_bounds(const FreeusdStage* stage, const char* prim_path_utf8,
                                                               double time, double* out_min_x, double* out_min_y,
                                                               double* out_min_z, double* out_max_x, double* out_max_y,
                                                               double* out_max_z);

/**
 * Compute the prim's world-space bounds using the validated `usdGeom::Boundable` subset.
 * On @ref FREEUSD_OK, @p out_min_* and @p out_max_* receive the box corners. Empty boxes are reported as
 * @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_compute_boundable_world_bounds(const FreeusdStage* stage, const char* prim_path_utf8,
                                                               double time, double* out_min_x, double* out_min_y,
                                                               double* out_min_z, double* out_max_x, double* out_max_y,
                                                               double* out_max_z);

/**
 * Read evaluated attribute as double at @p time (strongest opinion; follows
 * attribute connections where implemented).
 * Succeeds for @c double payloads, or @c float / @c int32 / @c int64 coerced to @c double.
 * Missing prims, missing attributes, and unsupported coercions report @ref FREEUSD_ERR_NOT_FOUND.
 * @return @ref FREEUSD_OK or error code; @p out_value unchanged on failure.
 */
FREEUSD_C_API int freeusd_stage_read_field_double(const FreeusdStage* stage, const char* prim_path_utf8,
                                                  const char* attr_name_utf8, double time, double* out_value);

/**
 * Read evaluated attribute as @c float at @p time (strongest opinion; follows connections where implemented).
 * Succeeds for @c float payloads, or @c double / @c int32 / @c int64 / @c bool coerced to @c float.
 * Missing prims, missing attributes, and unsupported coercions report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_float(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, float* out_value);

/**
 * Sorted union of authored time-sample times for @p attr_name_utf8 on @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_times points to @p *out_count doubles (single malloc block); free with @ref freeusd_double_array_free.
 */
FREEUSD_C_API int freeusd_stage_list_field_sample_times(const FreeusdStage* stage, const char* prim_path_utf8,
                                                        const char* attr_name_utf8, double** out_times,
                                                        size_t* out_count);

/** 1 if any composed layer authors @p attr_name_utf8 on @p prim_path_utf8, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_field_opinion(const FreeusdStage* stage, const char* prim_path_utf8,
                                                  const char* attr_name_utf8);

/** 1 if any composed layer authors @c attr.connect for @p attr_name_utf8, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_has_attribute_connection(const FreeusdStage* stage, const char* prim_path_utf8,
                                                         const char* attr_name_utf8);

/**
 * Strongest composed @c .connect target for @p attr_name_utf8 (full property path as UTF-8).
 * On @ref FREEUSD_OK, @p *out_target_utf8 is malloc'd; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_get_attribute_connection_target(const FreeusdStage* stage,
                                                                const char* prim_path_utf8,
                                                                const char* attr_name_utf8, char** out_target_utf8);

/**
 * Read evaluated attribute as bool at @p time (payload must be bool).
 * Missing prims, missing attributes, and non-bool payloads report @ref FREEUSD_ERR_NOT_FOUND.
 * @p out_value receives 0 or 1.
 */
FREEUSD_C_API int freeusd_stage_read_field_bool(const FreeusdStage* stage, const char* prim_path_utf8,
                                                const char* attr_name_utf8, double time, int* out_value);

/**
 * Read evaluated attribute as integer at @p time (bool coerces to 0/1; int32/int64/float/double truncated toward zero).
 * Missing prims, missing attributes, and unsupported coercions report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_int64(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, int64_t* out_value);

/**
 * Read evaluated attribute as UTF-8 string at @p time (string payload, or token text).
 * Missing prims, missing attributes, and non-string/non-token payloads report @ref FREEUSD_ERR_NOT_FOUND.
 * On @ref FREEUSD_OK, @p *out_string is malloc'd UTF-8; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_read_field_string(const FreeusdStage* stage, const char* prim_path_utf8,
                                                  const char* attr_name_utf8, double time, char** out_string);

/**
 * Read evaluated attribute as @c double3 / Vec3d at @p time. All @p out_* pointers must be non-NULL.
 * Missing prims, missing attributes, and non-@c Vec3d payloads report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_vec3d(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, double* out_x,
                                                 double* out_y, double* out_z);

/**
 * Read evaluated attribute as @c float3 / Vec3f at @p time. All @p out_* pointers must be non-NULL.
 * Succeeds for @c Vec3f payloads, or @c Vec3d / @c double3 (components narrowed to @c float).
 * Missing prims, missing attributes, and unsupported coercions report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_vec3f(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, float* out_x,
                                                 float* out_y, float* out_z);

/**
 * Read evaluated @c matrix4d at @p time (strict; @c Matrix4d / @c double4x4 only).
 * Missing prims, missing attributes, and non-matrix payloads report @ref FREEUSD_ERR_NOT_FOUND.
 * @p out_row_major must point to 16 @c double values in row-major order @c m[row*4+col]
 * (row homogeneous vectors @c [x y z 1] * M).
 */
FREEUSD_C_API int freeusd_stage_read_field_matrix4d(const FreeusdStage* stage, const char* prim_path_utf8,
                                                    const char* attr_name_utf8, double time,
                                                    double* out_row_major);

/**
 * Read evaluated @c quatd at @p time (strict; @c quatd payload only). Components are @c (real, i, j, k).
 * Missing prims, missing attributes, and non-@c quatd payloads report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_quatd(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, double* out_real,
                                                 double* out_i, double* out_j, double* out_k);

/**
 * Read evaluated @c quatf at @p time (@c quatf payload, or @c quatd narrowed to @c float).
 * Missing prims, missing attributes, and unsupported coercions report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_field_quatf(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, float* out_real,
                                                 float* out_i, float* out_j, float* out_k);

/**
 * Read evaluated @c token at @p time (token payload only; fails for plain string).
 * Missing prims, missing attributes, and non-token payloads report @ref FREEUSD_ERR_NOT_FOUND.
 * On @ref FREEUSD_OK, @p *out_token_utf8 is malloc'd UTF-8; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_read_field_token(const FreeusdStage* stage, const char* prim_path_utf8,
                                                 const char* attr_name_utf8, double time, char** out_token_utf8);

/**
 * Read evaluated @c token[] at @p time.
 * Missing prims, missing attributes, and non-@c token[] payloads report @ref FREEUSD_ERR_NOT_FOUND.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free (possibly empty).
 */
FREEUSD_C_API int freeusd_stage_read_field_token_array(const FreeusdStage* stage, const char* prim_path_utf8,
                                                       const char* attr_name_utf8, double time, char*** out_strings,
                                                       size_t* out_count);

/**
 * Read ``joints`` token[] from a composed @c Skeleton prim.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_read_skel_joint_names(const FreeusdStage* stage, const char* skeleton_path_utf8,
                                                      char*** out_strings, size_t* out_count);

/**
 * Resolve a Material ``outputs:surface`` connection to the connected shader prim path.
 * On @ref FREEUSD_OK, @p *out_shader_path_utf8 is malloc'd; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_read_material_surface_shader_path(const FreeusdStage* stage,
                                                                  const char* material_path_utf8,
                                                                  char** out_shader_path_utf8);

/**
 * Read ``UsdPreviewSurface`` ``inputs:diffuseColor`` (color3f) at @p time from a shader prim.
 * @p out_rgb must point to three floats (r, g, b). Missing shader or input reports @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_preview_surface_diffuse_color(const FreeusdStage* stage,
                                                                 const char* shader_path_utf8, double time,
                                                                 float out_rgb[3]);

/** Read ``UsdPreviewSurface`` ``inputs:emissiveColor`` (color3f) at @p time from a shader prim. */
FREEUSD_C_API int freeusd_stage_read_preview_surface_emissive_color(const FreeusdStage* stage,
                                                                    const char* shader_path_utf8,
                                                                    double time,
                                                                    float out_rgb[3]);

/** Read scalar ``UsdPreviewSurface`` ``inputs:metallic`` at @p time from a shader prim. */
FREEUSD_C_API int freeusd_stage_read_preview_surface_metallic(const FreeusdStage* stage,
                                                              const char* shader_path_utf8, double time,
                                                              float* out_value);

/** Read scalar ``UsdPreviewSurface`` ``inputs:roughness`` at @p time from a shader prim. */
FREEUSD_C_API int freeusd_stage_read_preview_surface_roughness(const FreeusdStage* stage,
                                                               const char* shader_path_utf8, double time,
                                                               float* out_value);

/** Read scalar ``UsdPreviewSurface`` ``inputs:opacity`` at @p time from a shader prim. */
FREEUSD_C_API int freeusd_stage_read_preview_surface_opacity(const FreeusdStage* stage,
                                                             const char* shader_path_utf8, double time,
                                                             float* out_value);

/**
 * Read ``UsdPreviewSurface`` diffuse texture asset path (direct asset or connected ``inputs:file``).
 * On @ref FREEUSD_OK, @p *out_path_utf8 is malloc'd; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_read_preview_surface_diffuse_texture_asset_path(
    const FreeusdStage* stage, const char* shader_path_utf8, double time, char** out_path_utf8);

FREEUSD_C_API int freeusd_stage_read_preview_surface_normal_texture_asset_path(
    const FreeusdStage* stage, const char* shader_path_utf8, double time, char** out_path_utf8);

FREEUSD_C_API int freeusd_stage_read_preview_surface_occlusion_texture_asset_path(
    const FreeusdStage* stage, const char* shader_path_utf8, double time, char** out_path_utf8);

FREEUSD_C_API int freeusd_stage_read_preview_surface_metallic_texture_asset_path(
    const FreeusdStage* stage, const char* shader_path_utf8, double time, char** out_path_utf8);

FREEUSD_C_API int freeusd_stage_read_preview_surface_roughness_texture_asset_path(
    const FreeusdStage* stage, const char* shader_path_utf8, double time, char** out_path_utf8);

/** Evaluated ``UsdLuxDistantLight`` scalar inputs at a time code. */
typedef struct FreeusdLuxDistantLightSample {
  float intensity;
  float color[3];
  float angle;
} FreeusdLuxDistantLightSample;

/**
 * Read ``UsdLuxDistantLight`` ``inputs:intensity``, ``inputs:color``, and ``inputs:angle`` at @p time.
 * Missing light prims or missing inputs report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_lux_distant_light_sample(const FreeusdStage* stage,
                                                              const char* light_path_utf8, double time,
                                                              FreeusdLuxDistantLightSample* out_sample);

/** Evaluated ``UsdLuxSphereLight`` scalar inputs at a time code. */
typedef struct FreeusdLuxSphereLightSample {
  float intensity;
  float color[3];
  float radius;
} FreeusdLuxSphereLightSample;

FREEUSD_C_API int freeusd_stage_read_lux_sphere_light_sample(const FreeusdStage* stage,
                                                             const char* light_path_utf8, double time,
                                                             FreeusdLuxSphereLightSample* out_sample);

/** Evaluated ``UsdLuxRectLight`` scalar inputs at a time code. */
typedef struct FreeusdLuxRectLightSample {
  float intensity;
  float color[3];
  float width;
  float height;
} FreeusdLuxRectLightSample;

FREEUSD_C_API int freeusd_stage_read_lux_rect_light_sample(const FreeusdStage* stage,
                                                           const char* light_path_utf8, double time,
                                                           FreeusdLuxRectLightSample* out_sample);

/** Evaluated ``UsdLuxDiskLight`` scalar inputs at a time code. */
typedef struct FreeusdLuxDiskLightSample {
  float intensity;
  float color[3];
  float radius;
} FreeusdLuxDiskLightSample;

FREEUSD_C_API int freeusd_stage_read_lux_disk_light_sample(const FreeusdStage* stage,
                                                           const char* light_path_utf8, double time,
                                                           FreeusdLuxDiskLightSample* out_sample);

/** Evaluated ``UsdLuxCylinderLight`` scalar inputs at a time code. */
typedef struct FreeusdLuxCylinderLightSample {
  float intensity;
  float color[3];
  float length;
  float radius;
} FreeusdLuxCylinderLightSample;

FREEUSD_C_API int freeusd_stage_read_lux_cylinder_light_sample(const FreeusdStage* stage,
                                                               const char* light_path_utf8, double time,
                                                               FreeusdLuxCylinderLightSample* out_sample);

/** Evaluated ``UsdLuxDomeLight`` fields at a time code. */
typedef struct FreeusdLuxDomeLightSample {
  float intensity;
  float color[3];
  char* texture_file_asset_path_utf8;
  char* texture_format_utf8;
} FreeusdLuxDomeLightSample;

/**
 * Read ``UsdLuxDomeLight`` inputs at @p time.
 * On @ref FREEUSD_OK, string fields are malloc'd; free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_read_lux_dome_light_sample(const FreeusdStage* stage,
                                                           const char* light_path_utf8, double time,
                                                           FreeusdLuxDomeLightSample* out_sample);

/**
 * Read ``OpenVDBAsset`` ``filePath`` and ``fieldName`` at @p time.
 * On @ref FREEUSD_OK, @p *out_file_path_utf8 and @p *out_field_name_utf8 are malloc'd; free with
 * @ref freeusd_string_free. Missing asset prims or missing inputs report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_openvdb_asset_info(const FreeusdStage* stage,
                                                        const char* asset_path_utf8, double time,
                                                        char** out_file_path_utf8,
                                                        char** out_field_name_utf8);

/** Evaluated ``UsdPhysicsScene`` gravity inputs at a time code. */
typedef struct FreeusdPhysicsSceneSample {
  float gravity_direction[3];
  float gravity_magnitude;
} FreeusdPhysicsSceneSample;

/**
 * Read ``UsdPhysicsScene`` ``physics:gravityDirection`` and ``physics:gravityMagnitude`` at @p time.
 * Missing scene prims or missing inputs report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_physics_scene_sample(const FreeusdStage* stage,
                                                          const char* scene_path_utf8, double time,
                                                          FreeusdPhysicsSceneSample* out_sample);

/** Evaluated ``PhysicsRigidBodyAPI`` fields at a time code. */
typedef struct FreeusdPhysicsRigidBodySample {
  float mass;
  int has_kinematic_enabled;
  int kinematic_enabled;
} FreeusdPhysicsRigidBodySample;

/**
 * Read ``PhysicsRigidBodyAPI`` ``physics:mass`` and optional ``physics:kinematicEnabled`` at @p time.
 * Missing rigid-body prims or missing ``physics:mass`` report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_physics_rigid_body_sample(const FreeusdStage* stage,
                                                               const char* prim_path_utf8, double time,
                                                               FreeusdPhysicsRigidBodySample* out_sample);

/** Evaluated ``PhysicsCollisionAPI`` fields at a time code. */
typedef struct FreeusdPhysicsCollisionSample {
  int collision_enabled;
} FreeusdPhysicsCollisionSample;

/**
 * Read ``PhysicsCollisionAPI`` ``physics:collisionEnabled`` at @p time.
 * Missing collision prims or missing ``physics:collisionEnabled`` report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_physics_collision_sample(const FreeusdStage* stage,
                                                              const char* prim_path_utf8, double time,
                                                              FreeusdPhysicsCollisionSample* out_sample);

/** Evaluated ``PhysicsMassAPI`` fields at a time code. */
typedef struct FreeusdPhysicsMassSample {
  float density;
  float center_of_mass[3];
} FreeusdPhysicsMassSample;

/**
 * Read ``PhysicsMassAPI`` ``physics:density`` and ``physics:centerOfMass`` at @p time.
 * Missing mass prims or missing inputs report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_physics_mass_sample(const FreeusdStage* stage,
                                                         const char* prim_path_utf8, double time,
                                                         FreeusdPhysicsMassSample* out_sample);

/** Evaluated ``PhysicsFixedJoint`` fields at a time code. */
typedef struct FreeusdPhysicsFixedJointSample {
  char* body0_path_utf8;
  char* body1_path_utf8;
  int joint_enabled;
} FreeusdPhysicsFixedJointSample;

/**
 * Read ``PhysicsFixedJoint`` ``physics:body0``, ``physics:body1``, and ``physics:jointEnabled`` at @p time.
 * On @ref FREEUSD_OK, @p out_sample->body0_path_utf8 and @p out_sample->body1_path_utf8 are malloc'd; free with
 * @ref freeusd_string_free. Missing joint prims, missing body relationships, or missing ``physics:jointEnabled``
 * report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_physics_fixed_joint_sample(const FreeusdStage* stage,
                                                                const char* joint_path_utf8, double time,
                                                                FreeusdPhysicsFixedJointSample* out_sample);

/**
 * Count of bound blend-shape targets on a geom prim (``skel:blendShapes`` token count).
 * Missing geom or unbound prim reports @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_geom_blend_shape_target_count(const FreeusdStage* stage,
                                                                 const char* geom_path_utf8, size_t* out_count);

/**
 * Blend-shape weight at @p target_index for @p geom_path_utf8 at @p time (local or animation-remapped).
 * @p out_weight must be non-NULL. Index out of range reports @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_read_geom_blend_shape_weight(const FreeusdStage* stage, const char* geom_path_utf8,
                                                            size_t target_index, double time, float* out_weight);

/**
 * Build a joint skinning palette: ``out_palette[i] = joint_world[i] * inverse_bind[i]`` (row-major 4x4).
 * @p joint_count must be positive; each input/output matrix is 16 consecutive doubles.
 */
FREEUSD_C_API int freeusd_usdskel_compute_skinning_matrices(size_t joint_count, const double* joint_world_row_major,
                                                          const double* inverse_bind_row_major,
                                                          double* out_palette_row_major);

/**
 * CPU LBS using composed skeleton bind transforms and animation TRS at @p time.
 * @p in_points_xyz / @p out_points_xyz are @c 3 * @p point_count floats (xyz interleaved).
 * @p joint_indices / @p joint_weights length is @p point_count * @p influences_per_point.
 */
FREEUSD_C_API int freeusd_stage_deform_points_with_skeleton(const FreeusdStage* stage,
                                                            const char* skeleton_path_utf8,
                                                            const char* animation_path_utf8, double time,
                                                            size_t point_count, const float* in_points_xyz,
                                                            const int* joint_indices, const float* joint_weights,
                                                            size_t influences_per_point, float* out_points_xyz);

/** Recommended engine runtime mode (matches @c freeusd::usdUtils::EngineRuntimeMode). */
enum FreeusdEngineRuntimeMode {
  FREEUSD_ENGINE_RUNTIME_PREBAKED = 0,
  FREEUSD_ENGINE_RUNTIME_HYBRID = 1,
  FREEUSD_ENGINE_RUNTIME_EXPERIMENTAL_LIVE = 2,
};

/** Feature flags from @c freeusd::usdUtils::AssessEngineRuntimeSupport (0/1 fields). */
typedef struct FreeusdEngineRuntimeSupport {
  int recommended_mode;
  int uses_composed_layer_stack;
  int uses_references;
  int uses_payloads;
  int uses_inherits;
  int uses_specializes;
  int uses_variant_selection;
  int uses_variant_sets;
  int uses_relocates;
  int uses_prefix_substitutions;
  int uses_time_samples;
  int uses_relationships;
  int uses_custom_data;
  int uses_attribute_connections;
  int uses_skel_bound_meshes;
  int uses_blend_shapes;
  int uses_skel_animation;
  int uses_material_bindings;
  int uses_preview_surface;
  int uses_preview_surface_textures;
  int uses_lux_lights;
  int uses_composed_prim_kind;
  int uses_prim_active_opinions;
  int uses_kind_active_through_arcs;
  int uses_custom_data_through_arcs;
  int uses_physics_scenes;
  int uses_rigid_body_api;
  int uses_collision_api;
  int uses_physics_fixed_joints;
  int uses_open_vdb_assets;
  int uses_volumes;
  int uses_semantic_labels;
} FreeusdEngineRuntimeSupport;

/**
 * Assess which engine runtime integration mode fits the composed stage.
 * @p out must be non-NULL.
 */
FREEUSD_C_API int freeusd_usdutils_assess_engine_runtime_support(const FreeusdStage* stage,
                                                                 FreeusdEngineRuntimeSupport* out);

/** One authored semantic label set owned by @ref FreeusdSpatialGroundingRecord. */
typedef struct FreeusdSemanticLabelSet {
  char* name_utf8;
  char** labels_utf8;
  size_t label_count;
} FreeusdSemanticLabelSet;

/** One spatial/text grounding cue record from @c freeusd::usdUtils::BuildEngineSpatialGroundingContext. */
typedef struct FreeusdSpatialGroundingRecord {
  char* path_utf8;
  char* name_utf8;
  char* parent_path_utf8;
  char** sibling_names_utf8;
  size_t sibling_name_count;
  FreeusdSemanticLabelSet* semantic_label_sets;
  size_t semantic_label_set_count;
  double world_position[3];
  int has_world_bound;
  double world_bound_dimensions[3];
  int has_mass_kg;
  double mass_kg;
} FreeusdSpatialGroundingRecord;

/**
 * Extract USD-derived text/spatial grounding cues for every traversed prim at @p time.
 * On @ref FREEUSD_OK, @p *out_records is a malloc'd array with @p *out_count records.
 * Free with @ref freeusd_usdutils_spatial_grounding_records_free.
 */
FREEUSD_C_API int freeusd_usdutils_build_spatial_grounding_context(const FreeusdStage* stage, double time,
                                                                   FreeusdSpatialGroundingRecord** out_records,
                                                                   size_t* out_count);

/** Frees records returned by @ref freeusd_usdutils_build_spatial_grounding_context (safe on NULL). */
FREEUSD_C_API void freeusd_usdutils_spatial_grounding_records_free(FreeusdSpatialGroundingRecord* records,
                                                                   size_t count);

/**
 * Authored semantic label set names on @p prim_path_utf8 (from ``semantics:labels:<set>`` attributes).
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_semantic_label_sets(const FreeusdStage* stage, const char* prim_path_utf8,
                                                         char*** out_strings, size_t* out_count);

/**
 * Authored semantic labels for one label set on @p prim_path_utf8.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 * Missing sets return @ref FREEUSD_OK with an empty list.
 */
FREEUSD_C_API int freeusd_stage_read_semantic_labels(const FreeusdStage* stage, const char* prim_path_utf8,
                                                     const char* instance_name_utf8, char*** out_strings,
                                                     size_t* out_count);

/**
 * Composed prim active flag (strongest opinion; default true if no opinion).
 * @p out_active receives 0 or 1.
 */
FREEUSD_C_API int freeusd_stage_resolve_prim_active(const FreeusdStage* stage, const char* prim_path_utf8,
                                                    int* out_active);

/** 1 if any composed layer authors @c active on the prim, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_resolve_has_prim_active_opinion(const FreeusdStage* stage,
                                                                const char* prim_path_utf8);

/** Composed USDA prim @c def / @c class / @c over marker (strongest authored non-@c def opinion wins). */
enum FreeusdPrimSpecifierKind {
  FREEUSD_PRIM_SPECIFIER_DEFAULT = 0,
  FREEUSD_PRIM_SPECIFIER_DEF = 1,
  FREEUSD_PRIM_SPECIFIER_CLASS = 2,
  FREEUSD_PRIM_SPECIFIER_OVER = 3,
};

/**
 * Composed prim specifier kind for @p prim_path_utf8 (see @ref FreeusdPrimSpecifierKind).
 * On success returns @c 0-@c 3. On error returns the negation of a @ref FreeusdResult code (e.g. @c -1 invalid argument).
 */
FREEUSD_C_API int freeusd_stage_resolve_prim_specifier_kind(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Composed prim schema kind (e.g. "Xform"). Returns malloc'd UTF-8 or NULL if none / error.
 * Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_stage_resolve_prim_kind(const FreeusdStage* stage, const char* prim_path_utf8);

/** 1 if composed prim has a schema kind opinion, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_resolve_has_prim_kind(const FreeusdStage* stage, const char* prim_path_utf8);

/**
 * Composed @c customData entry for @p key (strongest layer wins). On @ref FREEUSD_OK, @p *out_value
 * is malloc'd UTF-8 (from string-typed stored values). Free with @ref freeusd_string_free.
 */
FREEUSD_C_API int freeusd_stage_get_composed_prim_custom_data(const FreeusdStage* stage, const char* prim_path_utf8,
                                                                const char* key_utf8, char** out_value);

/**
 * Composed @c customData entry as integer (@c int32 / @c int64 / @c bool coerced to @c int64).
 * Missing keys and non-integer payloads report @ref FREEUSD_ERR_NOT_FOUND.
 */
FREEUSD_C_API int freeusd_stage_get_composed_prim_custom_data_int64(const FreeusdStage* stage,
                                                                    const char* prim_path_utf8,
                                                                    const char* key_utf8, int64_t* out_value);

/** 1 if any composed layer authors @p key_utf8 in prim @c customData, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_prim_custom_data_key_in_any_layer(const FreeusdStage* stage,
                                                                   const char* prim_path_utf8,
                                                                   const char* key_utf8);

/**
 * Sorted union of @c customData keys for @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_keys / @p *out_count follow @ref freeusd_stage_list_child_paths ownership.
 */
FREEUSD_C_API int freeusd_stage_list_composed_prim_custom_data_keys(const FreeusdStage* stage,
                                                                    const char* prim_path_utf8, char*** out_keys,
                                                                    size_t* out_count);

/**
 * Composed root @c customLayerData entry for @p key_utf8 (strongest layer wins).
 * On @ref FREEUSD_OK, @p *out_value is malloc'd UTF-8 for string- or token-typed values only; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unset or value is not string/token (use C++ for other types).
 * @ref FREEUSD_ERR_INVALID_ARGUMENT if @p key_utf8 is empty.
 */
FREEUSD_C_API int freeusd_stage_get_composed_custom_layer_data_utf8(const FreeusdStage* stage, const char* key_utf8,
                                                                    char** out_value);

/** 1 if any composed layer authors @p key_utf8 in @c customLayerData, 0 if not, negative @ref FreeusdResult on error. */
FREEUSD_C_API int freeusd_stage_custom_layer_data_key_in_any_layer(const FreeusdStage* stage, const char* key_utf8);

/**
 * Sorted union of @c customLayerData keys across the composed layer stack.
 * On @ref FREEUSD_OK, @p *out_keys / @p *out_count follow @ref freeusd_stage_list_child_paths ownership.
 */
FREEUSD_C_API int freeusd_stage_list_composed_custom_layer_data_keys(const FreeusdStage* stage, char*** out_keys,
                                                                     size_t* out_count);

/**
 * Composed @c variantSelection name for @p variant_set_utf8 on @p prim_path_utf8 (strongest layer wins).
 * On @ref FREEUSD_OK, @p *out_selected_utf8 is malloc'd UTF-8; free with @ref freeusd_string_free.
 * @ref FREEUSD_ERR_NOT_FOUND if unset.
 * @ref FREEUSD_ERR_INVALID_ARGUMENT if @p variant_set_utf8 is empty or @p prim_path_utf8 is not a valid prim path.
 */
FREEUSD_C_API int freeusd_stage_get_composed_prim_variant_selection_utf8(const FreeusdStage* stage,
                                                                         const char* prim_path_utf8,
                                                                         const char* variant_set_utf8,
                                                                         char** out_selected_utf8);

/** 1 if any composed layer authors @p variant_set_utf8 in @c variantSelection on @p prim_path_utf8, 0 if not. */
FREEUSD_C_API int freeusd_stage_prim_variant_selection_set_in_any_layer(const FreeusdStage* stage,
                                                                          const char* prim_path_utf8,
                                                                          const char* variant_set_utf8);

/**
 * Sorted union of @c variantSelection set names on @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_prim_variant_selection_sets_utf8(const FreeusdStage* stage,
                                                                                const char* prim_path_utf8,
                                                                                char*** out_strings, size_t* out_count);

/**
 * Sorted union of @c variantSets keys declared on @p prim_path_utf8 across composed layers.
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_stage_list_composed_prim_variant_set_names_utf8(const FreeusdStage* stage,
                                                                            const char* prim_path_utf8,
                                                                            char*** out_strings, size_t* out_count);

/** 1 if any composed layer declares @p variant_set_name_utf8 in @c variantSets on @p prim_path_utf8, 0 if not. */
FREEUSD_C_API int freeusd_stage_prim_variant_set_declared_in_any_layer(const FreeusdStage* stage,
                                                                       const char* prim_path_utf8,
                                                                       const char* variant_set_name_utf8);

/**
 * Variant names for @p variant_set_name_utf8 from the strongest composed layer that declares that set (authored order).
 * On @ref FREEUSD_OK, @p *out_strings / @p *out_count use @ref freeusd_path_list_free.
 * @ref FREEUSD_ERR_NOT_FOUND if the set is not declared on any composed layer (or @p variant_set_name_utf8 is empty).
 */
FREEUSD_C_API int freeusd_stage_list_composed_prim_variant_names_utf8(const FreeusdStage* stage,
                                                                      const char* prim_path_utf8,
                                                                      const char* variant_set_name_utf8,
                                                                      char*** out_strings, size_t* out_count);


/* ---- Spec-driven composition engine (freeusd::compose) and format conversion ---- */

typedef struct FreeusdComposedStage FreeusdComposedStage;

/**
 * Open @p root_path_utf8 (.usda, .usdc or .usdz) with the spec-driven composition engine.
 * @p load_payloads is 0 or 1. Returns NULL on failure (see @ref freeusd_last_error_message).
 * Composition errors that do not stop composition are listed by
 * @ref freeusd_composed_stage_error_count / @ref freeusd_composed_stage_error_utf8.
 */
FREEUSD_C_API FreeusdComposedStage* freeusd_composed_stage_open_utf8(const char* root_path_utf8, int load_payloads);

/**
 * Open with payload load rules and a population mask. @p load_rules_utf8 lists rules as
 * "/A:all,/A/B:none,/C:only" (later rules at the same path replace earlier ones; "/:none" first
 * starts from nothing loaded); @p population_mask_utf8 lists paths as "/A,/B" (only prims at,
 * above or below them are populated). Either may be NULL or empty. Returns NULL on failure.
 */
FREEUSD_C_API FreeusdComposedStage* freeusd_composed_stage_open_ex_utf8(const char* root_path_utf8,
                                                                       const char* load_rules_utf8,
                                                                       const char* population_mask_utf8);

/**
 * Load state of a prim: bit 1 set when it is loaded (no unloaded payload on it or an ancestor),
 * bit 2 set when it has a payload arc. -1 if the prim is not on the stage.
 */
FREEUSD_C_API int freeusd_composed_stage_prim_load_state(const FreeusdComposedStage* stage, const char* prim_path_utf8);

FREEUSD_C_API void freeusd_composed_stage_free(FreeusdComposedStage* stage);

/*
 * UsdGeom transforms and bounds (see docs/geom-bounds.md). Matrices are 16 doubles, row major,
 * for row vectors (a point p maps to p * M). @p purposes_utf8 lists purposes counted by bounds as
 * "default,render" (NULL or empty means "default").
 */

/** Local transform at @p time; @p out_resets (may be NULL) is set to 1 when the prim resets the
 * transform stack. Returns 0, or -1 if the prim is not on the stage. */
FREEUSD_C_API int freeusd_composed_stage_local_transform(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                         double time, double out_matrix[16], int* out_resets);

/** Local-to-world transform at @p time. Returns 0, or -1 if the prim is not on the stage. */
FREEUSD_C_API int freeusd_composed_stage_local_to_world(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                        double time, double out_matrix[16]);

/** World bound of a prim and its descendants, aligned to the world axes. Returns 1 with
 * @p out_min / @p out_max set, 0 when the bound is empty, -1 if the prim is not on the stage. */
FREEUSD_C_API int freeusd_composed_stage_world_bound(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                     double time, const char* purposes_utf8, double out_min[3],
                                                     double out_max[3]);

/** Transforms, bounds, purpose and visibility of every prim as JSON (see
 * include/freeusd/compose/geom.hpp). Free with @ref freeusd_string_free. */
FREEUSD_C_API char* freeusd_composed_stage_geom_json_utf8(const FreeusdComposedStage* stage, double time,
                                                          const char* purposes_utf8);

/*
 * Stage authoring (see docs/authoring.md). An editor opens a stage, writes opinions into an
 * edit target layer with OpenUSD's rules, and saves the edited layers.
 */
typedef struct FreeusdStageEditor FreeusdStageEditor;

/** Open @p root_path_utf8 for editing. NULL on failure (see @ref freeusd_last_error_message). */
FREEUSD_C_API FreeusdStageEditor* freeusd_stage_editor_open_utf8(const char* root_path_utf8);

/** Start a new, empty root layer to be saved at @p root_path_utf8. NULL on failure. */
FREEUSD_C_API FreeusdStageEditor* freeusd_stage_editor_create_new_utf8(const char* root_path_utf8);

/**
 * Run one edit command given as @p count words, e.g. {"define", "/World", "Xform"} or
 * {"set", "/World.size", "2"}. The commands are listed in docs/authoring.md. Returns
 * @ref FREEUSD_OK, or an error code with the reason in @ref freeusd_last_error_message.
 */
FREEUSD_C_API int freeusd_stage_editor_apply_utf8(FreeusdStageEditor* editor, const char* const* words, size_t count);

/**
 * USDA text of an edited layer (@p layer_identifier_utf8 NULL or empty: the root layer). Free
 * with @ref freeusd_string_free. NULL on failure.
 */
FREEUSD_C_API char* freeusd_stage_editor_export_usda_utf8(FreeusdStageEditor* editor, const char* layer_identifier_utf8);

/** JSON snapshot of the edited, recomposed stage (same format as freeusd_composed_stage_to_json_utf8). */
FREEUSD_C_API char* freeusd_stage_editor_to_json_utf8(FreeusdStageEditor* editor);

/** Write every edited layer back to its file. */
FREEUSD_C_API int freeusd_stage_editor_save(FreeusdStageEditor* editor);

FREEUSD_C_API void freeusd_stage_editor_free(FreeusdStageEditor* editor);

/*
 * UsdShade material binding resolution (see docs/material-binding.md). @p purpose_utf8 is
 * "allPurpose" (or NULL / empty), "full", "preview" or another material purpose.
 */

/**
 * Material bound to a prim. Returns 1 when a binding applies (@p *out_material_utf8 is the
 * material path, or NULL when the winning binding targets no Material; @p *out_binding_utf8 is
 * the winning binding relationship; free both with @ref freeusd_string_free), 0 when none
 * applies, -1 when the prim is not on the stage. Either out pointer may be NULL.
 */
FREEUSD_C_API int freeusd_composed_stage_bound_material_utf8(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                             const char* purpose_utf8, char** out_material_utf8,
                                                             char** out_binding_utf8);

/** Bound material and binding of every prim for each of the comma-separated @p purposes_utf8, as JSON. */
FREEUSD_C_API char* freeusd_composed_stage_material_bindings_json_utf8(const FreeusdComposedStage* stage,
                                                                       const char* purposes_utf8);

/*
 * UsdShade networks (see docs/shading-networks.md): value-producing attributes, material
 * terminal sources per render context, coordinate system bindings.
 */

/**
 * Attributes that produce the value of a shading input or output, as a JSON array of attribute
 * paths. With @p shader_outputs_only nonzero only shader outputs are listed. Free with
 * @ref freeusd_string_free. NULL on a null argument.
 */
FREEUSD_C_API char* freeusd_composed_stage_value_producing_attributes_json_utf8(const FreeusdComposedStage* stage,
                                                                                const char* attr_path_utf8,
                                                                                int shader_outputs_only);

/**
 * Shader output driving a Material terminal ("surface", "displacement", "volume") for a render
 * context ("" or NULL for the universal one). Returns 1 and sets @p *out_shader_utf8 and
 * @p *out_output_name_utf8 (free both with @ref freeusd_string_free; either may be NULL), 0
 * when there is none, -1 on a null argument.
 */
FREEUSD_C_API int freeusd_composed_stage_material_source_utf8(const FreeusdComposedStage* stage,
                                                              const char* material_path_utf8, const char* terminal_utf8,
                                                              const char* render_context_utf8, char** out_shader_utf8,
                                                              char** out_output_name_utf8);

/**
 * Coordinate system bindings that apply to a prim (its own, then inherited), as JSON
 * [[name, binding relationship, target], ...]. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_coord_sys_bindings_json_utf8(const FreeusdComposedStage* stage,
                                                                        const char* prim_path_utf8);

/**
 * Value-producing attributes, material sources for the comma-separated render contexts
 * (an empty entry is the universal context, as in ",ri,mtlx") and coordinate system bindings of
 * the whole stage, as JSON. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_shade_network_json_utf8(const FreeusdComposedStage* stage,
                                                                   const char* render_contexts_utf8);

/*
 * UsdLux light linking and light lists, UsdPhysics collision groups (see docs/lights-physics.md).
 */

/**
 * 1 when the light at @p light_path_utf8 reaches @p prim_path_utf8 through its lightLink
 * collection (@p shadow 0) or casts shadows on it through its shadowLink collection (@p shadow
 * non-zero), 0 when not, -1 on error (see @ref freeusd_last_error_message).
 */
FREEUSD_C_API int freeusd_composed_stage_light_link_utf8(const FreeusdComposedStage* stage, const char* light_path_utf8,
                                                         const char* prim_path_utf8, int shadow);

/**
 * Lights and light filters found from @p prim_path_utf8 as a sorted JSON array of paths. With
 * @p consult_model_hierarchy_cache non-zero the search walks the model hierarchy and uses authored
 * lightList caches. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_light_list_json_utf8(const FreeusdComposedStage* stage,
                                                                const char* prim_path_utf8,
                                                                int consult_model_hierarchy_cache);

/**
 * 1 when the two PhysicsCollisionGroup prims may collide, 0 when filtered, -1 on error. Paths that
 * are not collision groups always collide.
 */
FREEUSD_C_API int freeusd_composed_stage_collision_enabled_utf8(const FreeusdComposedStage* stage,
                                                                const char* group_a_utf8, const char* group_b_utf8);

/**
 * Light links, light lists (both modes) and the collision group table of the whole stage as JSON.
 * Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_lux_physics_json_utf8(const FreeusdComposedStage* stage);

/**
 * Render spec of every RenderSettings prim as JSON: {"stageSettings", "specs": {path: {
 * "includedPurposes", "materialBindingPurposes", "namespacedSettings", "products", "renderVars"}}}.
 * @p namespaces_csv_utf8 lists the extra-setting namespaces ("ri,arnold"); empty or NULL returns
 * every namespaced attribute the prim's schema does not define. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_render_settings_json_utf8(const FreeusdComposedStage* stage,
                                                                     const char* namespaces_csv_utf8);

/** The root layer's renderSettingsPrimPath metadata ("" when unset). Free with @ref freeusd_string_free. */
FREEUSD_C_API char* freeusd_composed_stage_render_settings_path_utf8(const FreeusdComposedStage* stage);

/*
 * UsdSkel evaluation (see docs/skel-evaluation.md): skeleton poses, blend shapes, linear blend
 * and dual quaternion skinning.
 */

/**
 * Skinned points of a point-based prim at @p time, in the prim's own space, as JSON
 * ("[[x,y,z],...]"). NULL (see @ref freeusd_last_error_message) when the prim is not skinned.
 * Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_skinned_points_json_utf8(const FreeusdComposedStage* stage,
                                                                    const char* prim_path_utf8, double time);

/**
 * Everything skinned about a prim at @p time as JSON, with the keys that apply: "points" and
 * "normals" (prim space), "extent" ([[min],[max]]) and, for rigid (constant influence) skinning
 * of any boundable prim, "transform" (16 numbers, the skinned local-to-world). Joint influences
 * may be inherited from an ancestor. NULL when the prim is not skinned. Free with
 * @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_skinned_json_utf8(const FreeusdComposedStage* stage,
                                                             const char* prim_path_utf8, double time);

/**
 * Skeleton-space joint transforms of every Skeleton and skinned points of every skinned prim at
 * the comma-separated @p times_utf8 ("0,1,2"), as JSON. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_skel_json_utf8(const FreeusdComposedStage* stage, const char* times_utf8);

/**
 * JSON snapshot of the composed stage (see include/freeusd/compose/json.hpp). Every binding
 * returns this text unchanged, which makes it the cross-language contract. Free with
 * @ref freeusd_string_free. NULL on failure.
 */
FREEUSD_C_API char* freeusd_composed_stage_to_json_utf8(const FreeusdComposedStage* stage);

FREEUSD_C_API size_t freeusd_composed_stage_error_count(const FreeusdComposedStage* stage);

/** Composition error @p index. Free with @ref freeusd_string_free; NULL when out of range. */
FREEUSD_C_API char* freeusd_composed_stage_error_utf8(const FreeusdComposedStage* stage, size_t index);

/**
 * Paths of all populated prims in depth-first order (pseudo-root excluded). On
 * @ref FREEUSD_OK, free @p *out_paths / @p *out_count with @ref freeusd_path_list_free.
 */
FREEUSD_C_API int freeusd_composed_stage_prim_paths_utf8(const FreeusdComposedStage* stage, char*** out_paths,
                                                         size_t* out_count);

/** Resolved specifier of a prim: 0 def, 1 over, 2 class; -1 if the prim is not on the stage. */
FREEUSD_C_API int freeusd_composed_stage_specifier(const FreeusdComposedStage* stage, const char* prim_path_utf8);

/**
 * Attribute value at a stage time as JSON (same encoding as the snapshot). Free with
 * @ref freeusd_string_free. Returns NULL (with @ref FREEUSD_ERR_NOT_FOUND recorded) when the
 * attribute has no value at that time.
 */
FREEUSD_C_API char* freeusd_composed_stage_value_at_time_json_utf8(const FreeusdComposedStage* stage,
                                                                   const char* attr_path_utf8, double time);

/** Flags for @ref freeusd_composed_stage_to_json_ex_utf8. */
#define FREEUSD_COMPOSE_JSON_SCHEMA 1u /**< add per prim "isA", "propertyNames", "schemaValues" */

/** Like @ref freeusd_composed_stage_to_json_utf8 with options (FREEUSD_COMPOSE_JSON_* flags). */
FREEUSD_C_API char* freeusd_composed_stage_to_json_ex_utf8(const FreeusdComposedStage* stage, unsigned flags);

/**
 * 1 when the prim's type is @p schema_name or derives from it (e.g. "Gprim"), 0 when not, -1 when
 * the prim is not on the stage.
 */
FREEUSD_C_API int freeusd_composed_stage_is_a(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                              const char* schema_name_utf8);

/**
 * 1 when the prim has API schema @p api_name applied ("CollectionAPI" matches any instance,
 * "CollectionAPI:lights" one instance; built-in API schemas count), 0 when not, -1 when the prim
 * is not on the stage.
 */
FREEUSD_C_API int freeusd_composed_stage_has_api(const FreeusdComposedStage* stage, const char* prim_path_utf8,
                                                 const char* api_name_utf8);

/**
 * Like @ref freeusd_composed_stage_value_at_time_json_utf8, but falls back to the schema's
 * fallback value when nothing is authored.
 */
FREEUSD_C_API char* freeusd_composed_stage_value_or_fallback_json_utf8(const FreeusdComposedStage* stage,
                                                                       const char* attr_path_utf8, double time);

/**
 * Paths a collection includes, as a JSON array of strings, sorted (UsdCollectionAPI
 * ComputeIncludedPaths with the default traversal). @p collection_path_utf8 is
 * "/Prim.collection:name". NULL with an error message when the collection or its membership
 * expression cannot be read. Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_composed_stage_collection_paths_json_utf8(const FreeusdComposedStage* stage,
                                                                      const char* collection_path_utf8);

/** 1 when @p path_utf8 (prim or property) is in the collection, 0 when not, -1 on error. */
FREEUSD_C_API int freeusd_composed_stage_collection_includes(const FreeusdComposedStage* stage,
                                                             const char* collection_path_utf8, const char* path_utf8);

/**
 * Stage prims (and, when @p include_properties is nonzero, their properties) that a path
 * expression matches, as a sorted JSON array. Relative patterns are anchored at
 * @p anchor_utf8 (NULL means "/"). NULL with an error message on a syntax error.
 */
FREEUSD_C_API char* freeusd_composed_stage_match_path_expression_json_utf8(const FreeusdComposedStage* stage,
                                                                           const char* expression_utf8,
                                                                           const char* anchor_utf8,
                                                                           int include_properties);

/** OpenUSD version the embedded schema data was taken from (static string, e.g. "26.11"). */
FREEUSD_C_API const char* freeusd_schema_registry_version(void);

/**
 * The whole schema registry as JSON (see include/freeusd/compose/json.hpp,
 * SchemaRegistryToJson). Free with @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_schema_registry_json_utf8(void);

/**
 * Convert a layer file between formats, chosen by extension: input .usda, .usdc or .usdz (its
 * root layer); output .usda or .usdc. Lossless between USDA and USDC.
 */
FREEUSD_C_API int freeusd_layer_convert_file_utf8(const char* in_path_utf8, const char* out_path_utf8);

/**
 * Like @ref freeusd_layer_convert_file_utf8, writing .usdc output at crate version
 * @p crate_version_utf8 ("0.4.0" to "0.15.0"; NULL or empty for the default 0.8.0). The version is
 * raised when the layer holds values that need a newer one.
 */
FREEUSD_C_API int freeusd_layer_convert_file_with_crate_version_utf8(const char* in_path_utf8, const char* out_path_utf8,
                                                                     const char* crate_version_utf8);

/**
 * Crate version of a .usdc file ("0.8.0"), or NULL when the file is not a crate file. Free with
 * @ref freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_usdc_file_version_utf8(const char* path_utf8);

/**
 * Load a layer file into @p layer: .usda, .usdc, a .usdz package (its root layer), or a
 * package-relative path such as "pkg.usdz[inner/layer.usda]" (packages may be nested).
 */
FREEUSD_C_API int freeusd_layer_load_file_utf8(FreeusdLayer* layer, const char* path_utf8);

/**
 * Save @p layer, choosing the format by extension: ".usdc" and ".usd" write a binary crate,
 * ".usda" writes text. ".usdz" is refused.
 */
FREEUSD_C_API int freeusd_layer_save_file_utf8(const FreeusdLayer* layer, const char* path_utf8);

/** 1 when @p path_utf8 is package-relative ("outer[inner]"), else 0. */
FREEUSD_C_API int freeusd_ar_is_package_relative_path_utf8(const char* path_utf8);

/** Join a package path and a packaged path ("a.usdz" + "b.usda" -> "a.usdz[b.usda]"). Free with freeusd_string_free. */
FREEUSD_C_API char* freeusd_ar_join_package_relative_path_utf8(const char* package_utf8, const char* packaged_utf8);

/**
 * Split a package-relative path. @p innermost 0 splits at the outermost package
 * ("a.usdz[b.usdz[c]]" -> "a.usdz", "b.usdz[c]"), 1 at the innermost ("a.usdz[b.usdz]", "c").
 * Both outputs are freed with freeusd_string_free.
 */
FREEUSD_C_API int freeusd_ar_split_package_relative_path_utf8(const char* path_utf8, int innermost,
                                                             char** out_package, char** out_packaged);

/** Anchor an asset path to a layer identifier, inside packages when the anchor is package-relative. */
FREEUSD_C_API char* freeusd_ar_anchor_asset_path_utf8(const char* asset_path_utf8, const char* anchor_utf8);

/** 1 when the file or (possibly nested) packaged file exists, else 0. */
FREEUSD_C_API int freeusd_ar_asset_exists_utf8(const char* path_utf8);

/**
 * Evaluate a variable expression (for example "`\"${ASSET}/model.usda\"`") against
 * variables given as USDA dictionary text (for example "{ string ASSET = \"chair\" }"; may be
 * empty). Returns JSON {"value": ..., "errors": [...]}; free with freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_evaluate_variable_expression_json_utf8(const char* expression_utf8,
                                                                  const char* variables_usda_utf8);

/**
 * Parse spline text (the "{ ... }" after ".spline =") for an attribute of type
 * \p type_name_utf8 ("double", "float", "half" or "timecode") and evaluate it at \p count
 * times. Returns JSON {"curveType", "preExtrapolation", "postExtrapolation", "innerLoop",
 * "knots": [...], "values": [...]} with null where the spline has no value, or
 * {"error": "..."}; free with freeusd_string_free.
 */
FREEUSD_C_API char* freeusd_spline_evaluate_json_utf8(const char* type_name_utf8, const char* spline_usda_utf8,
                                                      const double* times, size_t count);

/**
 * Like freeusd_composed_stage_value_at_time_json_utf8, with variable expressions in asset
 * values evaluated using the expressionVariables of the layer stack that authored the value.
 */
FREEUSD_C_API char* freeusd_composed_stage_evaluated_value_at_time_json_utf8(const FreeusdComposedStage* stage,
                                                                            const char* attr_path_utf8, double time);

#ifdef __cplusplus
}
#endif

#endif /* FREEUSD_C_FREEUSD_H */

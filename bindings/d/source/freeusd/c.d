module freeusd.c;

import core.stdc.config : c_ulong;

extern(C):

enum FREEUSD_OK = 0;
enum FREEUSD_ERR_INVALID_ARGUMENT = 1;
enum FREEUSD_ERR_PARSE = 2;
enum FREEUSD_ERR_NOT_FOUND = 3;
enum FREEUSD_ERR_INTERNAL = 4;

enum RootSublayersNone = 0;
enum RootSublayersShallow = 1;
enum RootSublayersDepthFirst = 2;

enum PrimSpecifierDefault = 0;
enum PrimSpecifierDef = 1;
enum PrimSpecifierClass = 2;
enum PrimSpecifierOver = 3;

struct FreeusdStage;

struct FreeusdPhysicsMassSample {
    float density;
    float[3] center_of_mass;
}

struct FreeusdPhysicsSceneSample {
    float[3] gravity_direction;
    float gravity_magnitude;
}

struct FreeusdPhysicsRigidBodySample {
    float mass;
    int has_kinematic_enabled;
    int kinematic_enabled;
}

struct FreeusdPhysicsCollisionSample {
    int collision_enabled;
}

struct FreeusdPhysicsFixedJointSample {
    char* body0_path_utf8;
    char* body1_path_utf8;
    int joint_enabled;
}

struct FreeusdLuxDistantLightSample {
    float intensity;
    float[3] color;
    float angle;
}

struct FreeusdLuxSphereLightSample {
    float intensity;
    float[3] color;
    float radius;
}

struct FreeusdLuxRectLightSample {
    float intensity;
    float[3] color;
    float width;
    float height;
}

struct FreeusdLuxDiskLightSample {
    float intensity;
    float[3] color;
    float radius;
}

struct FreeusdLuxCylinderLightSample {
    float intensity;
    float[3] color;
    float length;
    float radius;
}

struct FreeusdLuxDomeLightSample {
    float intensity;
    float[3] color;
    char* texture_file_asset_path_utf8;
    char* texture_format_utf8;
}

const(char)* freeusd_version_string();
const(char)* freeusd_usdc_crate_identifier_utf8();
const(char)* freeusd_last_error_message();

void freeusd_string_free(char* s);

FreeusdStage* freeusd_stage_open_from_root_file_utf8(const(char)* layer_path_utf8, int sublayer_policy);
void freeusd_stage_free(FreeusdStage* stage);
int freeusd_stage_prim_is_valid(const(FreeusdStage)* stage, const(char)* prim_path_utf8);

int freeusd_stage_resolve_prim_active(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    int* out_active);

int freeusd_stage_resolve_has_prim_active_opinion(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8);

int freeusd_stage_resolve_prim_specifier_kind(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8);

char* freeusd_stage_resolve_prim_kind(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8);

int freeusd_stage_resolve_has_prim_kind(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8);

int freeusd_stage_compute_local_transform_matrix4d(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    double* out_row_major);

int freeusd_stage_compute_local_to_world_transform_matrix4d(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    double* out_row_major);

int freeusd_stage_compute_imageable_visibility(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    int* out_visible);

int freeusd_stage_compute_imageable_purpose_utf8(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    char** out_purpose_utf8);

int freeusd_stage_compute_boundable_local_bounds(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    double* out_min_x,
    double* out_min_y,
    double* out_min_z,
    double* out_max_x,
    double* out_max_y,
    double* out_max_z);

int freeusd_stage_compute_boundable_world_bounds(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    double* out_min_x,
    double* out_min_y,
    double* out_min_z,
    double* out_max_x,
    double* out_max_y,
    double* out_max_z);

int freeusd_stage_read_field_double(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    const(char)* attr_name_utf8,
    double time,
    double* out_value);

int freeusd_stage_read_field_string(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    const(char)* attr_name_utf8,
    double time,
    char** out_string);

int freeusd_stage_read_material_surface_shader_path(
    const(FreeusdStage)* stage,
    const(char)* material_path_utf8,
    char** out_shader_path_utf8);

int freeusd_stage_read_preview_surface_diffuse_color(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    float* out_rgb);

int freeusd_stage_read_preview_surface_emissive_color(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    float* out_rgb);

int freeusd_stage_read_preview_surface_metallic(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    float* out_value);

int freeusd_stage_read_preview_surface_roughness(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    float* out_value);

int freeusd_stage_read_preview_surface_opacity(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    float* out_value);

int freeusd_stage_read_preview_surface_diffuse_texture_asset_path(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    char** out_path_utf8);

int freeusd_stage_read_preview_surface_normal_texture_asset_path(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    char** out_path_utf8);

int freeusd_stage_read_preview_surface_occlusion_texture_asset_path(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    char** out_path_utf8);

int freeusd_stage_read_preview_surface_metallic_texture_asset_path(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    char** out_path_utf8);

int freeusd_stage_read_preview_surface_roughness_texture_asset_path(
    const(FreeusdStage)* stage,
    const(char)* shader_path_utf8,
    double time,
    char** out_path_utf8);

int freeusd_stage_read_physics_mass_sample(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    FreeusdPhysicsMassSample* out_sample);

int freeusd_stage_read_physics_scene_sample(
    const(FreeusdStage)* stage,
    const(char)* scene_path_utf8,
    double time,
    FreeusdPhysicsSceneSample* out_sample);

int freeusd_stage_read_physics_rigid_body_sample(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    FreeusdPhysicsRigidBodySample* out_sample);

int freeusd_stage_read_physics_collision_sample(
    const(FreeusdStage)* stage,
    const(char)* prim_path_utf8,
    double time,
    FreeusdPhysicsCollisionSample* out_sample);

int freeusd_stage_read_physics_fixed_joint_sample(
    const(FreeusdStage)* stage,
    const(char)* joint_path_utf8,
    double time,
    FreeusdPhysicsFixedJointSample* out_sample);

int freeusd_stage_read_lux_distant_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxDistantLightSample* out_sample);

int freeusd_stage_read_lux_sphere_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxSphereLightSample* out_sample);

int freeusd_stage_read_lux_rect_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxRectLightSample* out_sample);

int freeusd_stage_read_lux_disk_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxDiskLightSample* out_sample);

int freeusd_stage_read_lux_cylinder_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxCylinderLightSample* out_sample);

int freeusd_stage_read_lux_dome_light_sample(
    const(FreeusdStage)* stage,
    const(char)* light_path_utf8,
    double time,
    FreeusdLuxDomeLightSample* out_sample);

int freeusd_stage_read_openvdb_asset_info(
    const(FreeusdStage)* stage,
    const(char)* asset_path_utf8,
    double time,
    char** out_file_path_utf8,
    char** out_field_name_utf8);

// Spec-driven composition engine (freeusd::compose) and format conversion.
struct FreeusdComposedStage;

void freeusd_path_list_free(char** paths, size_t count);
FreeusdComposedStage* freeusd_composed_stage_open_utf8(const(char)* root_path_utf8, int load_payloads);
void freeusd_composed_stage_free(FreeusdComposedStage* stage);
char* freeusd_composed_stage_to_json_utf8(const(FreeusdComposedStage)* stage);
size_t freeusd_composed_stage_error_count(const(FreeusdComposedStage)* stage);
char* freeusd_composed_stage_error_utf8(const(FreeusdComposedStage)* stage, size_t index);
int freeusd_composed_stage_prim_paths_utf8(const(FreeusdComposedStage)* stage, char*** out_paths, size_t* out_count);
FreeusdComposedStage* freeusd_composed_stage_open_ex_utf8(const(char)* root_path_utf8, const(char)* load_rules_utf8,
                                                          const(char)* population_mask_utf8);
int freeusd_composed_stage_prim_load_state(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8);
int freeusd_composed_stage_local_transform(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8, double time,
                                           double* out_matrix, int* out_resets);
int freeusd_composed_stage_local_to_world(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8, double time,
                                          double* out_matrix);
int freeusd_composed_stage_world_bound(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8, double time,
                                       const(char)* purposes_utf8, double* out_min, double* out_max);
char* freeusd_composed_stage_geom_json_utf8(const(FreeusdComposedStage)* stage, double time, const(char)* purposes_utf8);
int freeusd_composed_stage_specifier(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8);
char* freeusd_composed_stage_value_at_time_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* attr_path_utf8, double time);
struct FreeusdStageEditor;
FreeusdStageEditor* freeusd_stage_editor_open_utf8(const(char)* root_path_utf8);
FreeusdStageEditor* freeusd_stage_editor_create_new_utf8(const(char)* root_path_utf8);
int freeusd_stage_editor_apply_utf8(FreeusdStageEditor* editor, const(char*)* words, size_t count);
char* freeusd_stage_editor_export_usda_utf8(FreeusdStageEditor* editor, const(char)* layer_identifier_utf8);
char* freeusd_stage_editor_to_json_utf8(FreeusdStageEditor* editor);
int freeusd_stage_editor_save(FreeusdStageEditor* editor);
void freeusd_stage_editor_free(FreeusdStageEditor* editor);
int freeusd_composed_stage_bound_material_utf8(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    const(char)* purpose_utf8, char** out_material_utf8, char** out_binding_utf8);
char* freeusd_composed_stage_value_producing_attributes_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* attr_path_utf8, int shader_outputs_only);
int freeusd_composed_stage_material_source_utf8(const(FreeusdComposedStage)* stage, const(char)* material_path_utf8,
    const(char)* terminal_utf8, const(char)* render_context_utf8, char** out_shader_utf8, char** out_output_name_utf8);
char* freeusd_composed_stage_coord_sys_bindings_json_utf8(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8);
char* freeusd_composed_stage_shade_network_json_utf8(const(FreeusdComposedStage)* stage, const(char)* render_contexts_utf8);
int freeusd_composed_stage_light_link_utf8(const(FreeusdComposedStage)* stage, const(char)* light_path_utf8,
    const(char)* prim_path_utf8, int shadow);
char* freeusd_composed_stage_light_list_json_utf8(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    int consult_model_hierarchy_cache);
int freeusd_composed_stage_collision_enabled_utf8(const(FreeusdComposedStage)* stage, const(char)* group_a_utf8,
    const(char)* group_b_utf8);
char* freeusd_composed_stage_lux_physics_json_utf8(const(FreeusdComposedStage)* stage);
char* freeusd_composed_stage_render_settings_json_utf8(const(FreeusdComposedStage)* stage, const(char)* namespaces_csv_utf8);
char* freeusd_composed_stage_render_settings_path_utf8(const(FreeusdComposedStage)* stage);
char* freeusd_composed_stage_material_bindings_json_utf8(const(FreeusdComposedStage)* stage, const(char)* purposes_utf8);
char* freeusd_composed_stage_skinned_json_utf8(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    double time);
char* freeusd_composed_stage_skinned_points_json_utf8(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    double time);
char* freeusd_composed_stage_skel_json_utf8(const(FreeusdComposedStage)* stage, const(char)* times_utf8);
int freeusd_layer_convert_file_with_crate_version_utf8(const(char)* in_path_utf8, const(char)* out_path_utf8,
    const(char)* crate_version_utf8);
char* freeusd_usdc_file_version_utf8(const(char)* path_utf8);
int freeusd_layer_convert_file_utf8(const(char)* in_path_utf8, const(char)* out_path_utf8);
int freeusd_ar_is_package_relative_path_utf8(const(char)* path_utf8);
char* freeusd_ar_join_package_relative_path_utf8(const(char)* package_utf8, const(char)* packaged_utf8);
int freeusd_ar_split_package_relative_path_utf8(const(char)* path_utf8, int innermost, char** out_package,
    char** out_packaged);
char* freeusd_ar_anchor_asset_path_utf8(const(char)* asset_path_utf8, const(char)* anchor_utf8);
int freeusd_ar_asset_exists_utf8(const(char)* path_utf8);
char* freeusd_spline_evaluate_json_utf8(const(char)* type_name_utf8, const(char)* spline_usda_utf8,
    const(double)* times, size_t count);
char* freeusd_evaluate_variable_expression_json_utf8(const(char)* expression_utf8, const(char)* variables_usda_utf8);
char* freeusd_composed_stage_evaluated_value_at_time_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* attr_path_utf8, double time);
enum uint FREEUSD_COMPOSE_JSON_SCHEMA = 1;
char* freeusd_composed_stage_to_json_ex_utf8(const(FreeusdComposedStage)* stage, uint flags);
int freeusd_composed_stage_is_a(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    const(char)* schema_name_utf8);
int freeusd_composed_stage_has_api(const(FreeusdComposedStage)* stage, const(char)* prim_path_utf8,
    const(char)* api_name_utf8);
char* freeusd_composed_stage_value_or_fallback_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* attr_path_utf8, double time);
char* freeusd_composed_stage_collection_paths_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* collection_path_utf8);
int freeusd_composed_stage_collection_includes(const(FreeusdComposedStage)* stage,
    const(char)* collection_path_utf8, const(char)* path_utf8);
char* freeusd_composed_stage_match_path_expression_json_utf8(const(FreeusdComposedStage)* stage,
    const(char)* expression_utf8, const(char)* anchor_utf8, int include_properties);
const(char)* freeusd_schema_registry_version();
char* freeusd_schema_registry_json_utf8();

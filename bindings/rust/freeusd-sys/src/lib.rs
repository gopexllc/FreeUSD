//! Minimal safe wrappers over the FreeUSD C ABI (`freeusd.h`).
//!
//! Build the C++ project first so `build/src/libfreeusd_*.a` exist, then:
//! `cargo test --manifest-path bindings/rust/Cargo.toml`

#![allow(non_upper_case_globals)]
#![allow(non_camel_case_types)]

use std::ffi::{c_char, c_double, c_float, c_int, CStr, CString};
use std::ptr;

#[repr(C)]
pub struct FreeusdUsdcTocSection {
    pub name: [c_char; 16],
    pub start_byte_offset: i64,
    pub size_bytes: i64,
}

const _: () = assert!(std::mem::size_of::<FreeusdUsdcTocSection>() == 32);

#[repr(C)]
pub struct FreeusdUsdcBootstrap {
    pub file_version_major: u8,
    pub file_version_minor: u8,
    pub file_version_patch: u8,
    pub reserved: [u8; 5],
    pub toc_byte_offset: i64,
}

const _: () = assert!(std::mem::size_of::<FreeusdUsdcBootstrap>() == 16);
const _: () = assert!(std::mem::offset_of!(FreeusdUsdcBootstrap, toc_byte_offset) == 8);

#[repr(C)]
pub struct FreeusdUsdcFieldEntry {
    pub token_index: u64,
    pub value_type_token_index: u64,
}

const _: () = assert!(std::mem::size_of::<FreeusdUsdcFieldEntry>() == 16);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UsdcFieldEntry {
    pub token_index: u64,
    pub value_type_token_index: u64,
}

#[repr(C)]
pub struct FreeusdUsdcSpecEntry {
    pub path_index: u64,
    pub field_set_index: u64,
    pub spec_type: u64,
}

const _: () = assert!(std::mem::size_of::<FreeusdUsdcSpecEntry>() == 24);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UsdcSpecEntry {
    pub path_index: u64,
    pub field_set_index: u64,
    pub spec_type: u64,
}

#[repr(C)]
pub struct FreeusdUsdcFieldSet {
    pub field_count: u64,
    pub field_indices: *mut u64,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UsdcFieldSet {
    pub field_indices: Vec<u64>,
}

#[repr(C)]
pub struct FreeusdUsdcValueBlob {
    pub byte_count: u64,
    pub bytes: *mut u8,
}

#[derive(Debug, Clone, PartialEq)]
pub struct UsdcValueBlob {
    pub bytes: Vec<u8>,
}

#[repr(C)]
pub struct FreeusdUsdcTypedValue {
    pub kind: u64,
    pub byte_count: u64,
    pub bytes: *mut u8,
    pub int32_value: i32,
    pub float_value: f32,
    pub token_index: u64,
    pub bool_value: i32,
    pub double_value: f64,
    pub int64_value: i64,
    pub string_utf8: *mut c_char,
    pub vec3f_value: [f32; 3],
    pub string_index: u64,
    pub vec3d_value: [f64; 3],
    pub int32_array: *mut i32,
    pub int32_array_count: usize,
    pub float_array: *mut f32,
    pub float_array_count: usize,
    pub double_array: *mut f64,
    pub double_array_count: usize,
    pub vec2f_value: [f32; 2],
    pub vec4f_value: [f32; 4],
    pub vec2d_value: [f64; 2],
    pub quatf_value: [f32; 4],
    pub quatd_value: [f64; 4],
    pub token_index_array: *mut u64,
    pub token_index_array_count: usize,
}

#[derive(Debug, Clone, PartialEq)]
pub struct UsdcTypedValue {
    pub kind: u64,
    pub bytes: Vec<u8>,
    pub int32_value: i32,
    pub float_value: f32,
    pub token_index: u64,
    pub bool_value: bool,
    pub double_value: f64,
    pub int64_value: i64,
    pub string_utf8: Option<String>,
    pub vec3f_value: [f32; 3],
    pub string_index: u64,
    pub vec3d_value: [f64; 3],
    pub int32_array: Vec<i32>,
    pub float_array: Vec<f32>,
    pub double_array: Vec<f64>,
    pub vec2f_value: [f32; 2],
    pub vec4f_value: [f32; 4],
    pub vec2d_value: [f64; 2],
    pub quatf_value: [f32; 4],
    pub quatd_value: [f64; 4],
    pub token_index_array: Vec<u64>,
}

unsafe fn usdc_typed_value_from_c(value: &FreeusdUsdcTypedValue) -> UsdcTypedValue {
    let bytes = if value.byte_count == 0 || value.bytes.is_null() {
        Vec::new()
    } else {
        std::slice::from_raw_parts(value.bytes, value.byte_count as usize).to_vec()
    };
    let string_utf8 = if value.string_utf8.is_null() {
        None
    } else {
        Some(
            CStr::from_ptr(value.string_utf8)
                .to_string_lossy()
                .into_owned(),
        )
    };
    let int32_array = if value.int32_array_count == 0 || value.int32_array.is_null() {
        Vec::new()
    } else {
        std::slice::from_raw_parts(value.int32_array, value.int32_array_count).to_vec()
    };
    let float_array = if value.float_array_count == 0 || value.float_array.is_null() {
        Vec::new()
    } else {
        std::slice::from_raw_parts(value.float_array, value.float_array_count).to_vec()
    };
    let double_array = if value.double_array_count == 0 || value.double_array.is_null() {
        Vec::new()
    } else {
        std::slice::from_raw_parts(value.double_array, value.double_array_count).to_vec()
    };
    let token_index_array = if value.token_index_array_count == 0
        || value.token_index_array.is_null()
    {
        Vec::new()
    } else {
        std::slice::from_raw_parts(value.token_index_array, value.token_index_array_count).to_vec()
    };
    UsdcTypedValue {
        kind: value.kind,
        bytes,
        int32_value: value.int32_value,
        float_value: value.float_value,
        token_index: value.token_index,
        bool_value: value.bool_value != 0,
        double_value: value.double_value,
        int64_value: value.int64_value,
        string_utf8,
        vec3f_value: value.vec3f_value,
        string_index: value.string_index,
        vec3d_value: value.vec3d_value,
        int32_array,
        float_array,
        double_array,
        vec2f_value: value.vec2f_value,
        vec4f_value: value.vec4f_value,
        vec2d_value: value.vec2d_value,
        quatf_value: value.quatf_value,
        quatd_value: value.quatd_value,
        token_index_array,
    }
}

#[repr(C)]
pub struct FreeusdLayer {
    _private: [u8; 0],
}

#[repr(C)]
pub struct FreeusdStage {
    _private: [u8; 0],
}

extern "C" {
    fn freeusd_version_string() -> *const c_char;
    fn freeusd_usdc_crate_identifier_utf8() -> *const c_char;
    fn freeusd_detect_usd_file_kind_from_path_utf8(
        path: *const c_char,
        out_kind: *mut c_int,
        out_detail: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_read_usdc_bootstrap_from_path_utf8(
        path: *const c_char,
        out: *mut FreeusdUsdcBootstrap,
    ) -> c_int;
    fn freeusd_read_usdc_toc_from_path_utf8(
        path: *const c_char,
        max_sections: u64,
        out_total: *mut u64,
        out_sections: *mut *mut FreeusdUsdcTocSection,
        out_returned: *mut u64,
    ) -> c_int;
    fn freeusd_usdc_toc_sections_free(sections: *mut FreeusdUsdcTocSection);
    fn freeusd_read_usdc_section_bytes_from_path_utf8(
        path: *const c_char,
        section_name: *const c_char,
        max_bytes: u64,
        out_bytes: *mut *mut u8,
        out_size: *mut u64,
    ) -> c_int;
    fn freeusd_read_usdc_token_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_read_usdc_string_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_read_usdc_path_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_paths: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_read_usdc_fields_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_entries: *mut *mut FreeusdUsdcFieldEntry,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdc_fields_entries_free(entries: *mut FreeusdUsdcFieldEntry);
    fn freeusd_read_usdc_specs_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_entries: *mut *mut FreeusdUsdcSpecEntry,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdc_specs_entries_free(entries: *mut FreeusdUsdcSpecEntry);
    fn freeusd_read_usdc_fieldsets_table_from_path_utf8(
        path: *const c_char,
        max_field_sets: u64,
        max_fields_per_set: u64,
        max_total_bytes: u64,
        out_sets: *mut *mut FreeusdUsdcFieldSet,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdc_fieldsets_free(sets: *mut FreeusdUsdcFieldSet, count: usize);
    fn freeusd_read_usdc_values_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_blobs: *mut *mut FreeusdUsdcValueBlob,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdc_values_blobs_free(blobs: *mut FreeusdUsdcValueBlob, count: usize);
    fn freeusd_read_usdc_typed_values_table_from_path_utf8(
        path: *const c_char,
        max_entries: u64,
        max_total_bytes: u64,
        out_values: *mut *mut FreeusdUsdcTypedValue,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdc_typed_values_free(values: *mut FreeusdUsdcTypedValue, count: usize);
    fn freeusd_bytes_free(bytes: *mut std::ffi::c_void);
    fn freeusd_last_error_message() -> *const c_char;

    fn freeusd_layer_new_anonymous(identifier: *const c_char) -> *mut FreeusdLayer;
    fn freeusd_layer_free(layer: *mut FreeusdLayer);
    fn freeusd_layer_load_usda_from_string(layer: *mut FreeusdLayer, text: *const c_char) -> c_int;

    fn freeusd_stage_attach_root_layer(layer: *const FreeusdLayer) -> *mut FreeusdStage;
    fn freeusd_stage_open_from_root_file_utf8(
        path: *const c_char,
        sublayer_policy: c_int,
    ) -> *mut FreeusdStage;
    fn freeusd_stage_free(stage: *mut FreeusdStage);
    fn freeusd_stage_prim_is_valid(stage: *const FreeusdStage, prim_path: *const c_char) -> c_int;
    fn freeusd_stage_resolve_prim_specifier_kind(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_resolve_prim_active(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_active: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_resolve_has_prim_active_opinion(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_resolve_prim_kind(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> *mut c_char;
    fn freeusd_stage_resolve_has_prim_kind(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_relocate_source_in_any_layer(
        stage: *const FreeusdStage,
        from_prim: *const c_char,
    ) -> c_int;
    fn freeusd_stage_get_composed_relocate_target_utf8(
        stage: *const FreeusdStage,
        from_prim: *const c_char,
        out_target: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_relocate_pairs_utf8(
        stage: *const FreeusdStage,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_prefix_substitution_key_in_any_layer(
        stage: *const FreeusdStage,
        from_prefix: *const c_char,
    ) -> c_int;
    fn freeusd_stage_get_composed_prefix_substitution_utf8(
        stage: *const FreeusdStage,
        from_prefix: *const c_char,
        out_to: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_prefix_substitution_pairs_utf8(
        stage: *const FreeusdStage,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_get_composed_custom_layer_data_utf8(
        stage: *const FreeusdStage,
        key_utf8: *const c_char,
        out_value: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_custom_layer_data_key_in_any_layer(
        stage: *const FreeusdStage,
        key_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_custom_layer_data_keys(
        stage: *const FreeusdStage,
        out_keys: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_get_composed_prim_variant_selection_utf8(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        variant_set: *const c_char,
        out_selected: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_prim_variant_selection_set_in_any_layer(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        variant_set: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_prim_variant_selection_sets_utf8(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_list_composed_prim_variant_set_names_utf8(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_prim_variant_set_declared_in_any_layer(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        variant_set_name: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_prim_variant_names_utf8(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        variant_set_name: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_get_start_time_code(
        stage: *const FreeusdStage,
        out_value: *mut c_double,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_end_time_code(
        stage: *const FreeusdStage,
        out_value: *mut c_double,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_time_codes_per_second(
        stage: *const FreeusdStage,
        out_value: *mut c_double,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_frames_per_second(
        stage: *const FreeusdStage,
        out_value: *mut c_double,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_frame_precision(
        stage: *const FreeusdStage,
        out_value: *mut i64,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_meters_per_unit(
        stage: *const FreeusdStage,
        out_value: *mut c_double,
        out_has: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_get_up_axis_utf8(
        stage: *const FreeusdStage,
        out_axis: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_list_prim_order_paths_utf8(
        stage: *const FreeusdStage,
        out_paths: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_string_free(s: *mut c_char);
    fn freeusd_path_list_free(paths: *mut *mut c_char, count: usize);
    fn freeusd_stage_read_field_double(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_read_field_float(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_field_bool(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_read_field_int64(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out: *mut i64,
    ) -> c_int;
    fn freeusd_stage_read_field_string(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_string: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_field_vec3d(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_x: *mut c_double,
        out_y: *mut c_double,
        out_z: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_read_field_vec3f(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_x: *mut c_float,
        out_y: *mut c_float,
        out_z: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_field_matrix4d(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_row_major: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_read_field_quatd(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_real: *mut c_double,
        out_i: *mut c_double,
        out_j: *mut c_double,
        out_k: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_read_field_quatf(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_real: *mut c_float,
        out_i: *mut c_float,
        out_j: *mut c_float,
        out_k: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_field_token(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_token: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_field_token_array(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr: *const c_char,
        time: c_double,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_double_array_free(values: *mut c_double);
    fn freeusd_stage_list_field_sample_times(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr_name: *const c_char,
        out_times: *mut *mut c_double,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_has_field_opinion(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr_name: *const c_char,
    ) -> c_int;
    fn freeusd_stage_has_attribute_connection(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr_name: *const c_char,
    ) -> c_int;
    fn freeusd_stage_get_attribute_connection_target(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        attr_name: *const c_char,
        out_target: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_list_prim_references(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_has_prim_references(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_prim_inherits(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_paths: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_has_prim_inherits(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_prim_specializes(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_paths: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_has_prim_specializes(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_prim_payloads(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_has_prim_payloads(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
    ) -> c_int;
    fn freeusd_stage_get_composed_prim_custom_data(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        key: *const c_char,
        out_value: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_get_composed_prim_custom_data_int64(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        key: *const c_char,
        out_value: *mut i64,
    ) -> c_int;
    fn freeusd_stage_prim_custom_data_key_in_any_layer(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        key: *const c_char,
    ) -> c_int;
    fn freeusd_stage_list_composed_prim_custom_data_keys(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_keys: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_compute_local_transform_matrix4d(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_row_major: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_compute_local_to_world_transform_matrix4d(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_row_major: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_compute_imageable_visibility(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_visible: *mut c_int,
    ) -> c_int;
    fn freeusd_stage_compute_imageable_purpose_utf8(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_purpose: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_compute_boundable_local_bounds(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_min_x: *mut c_double,
        out_min_y: *mut c_double,
        out_min_z: *mut c_double,
        out_max_x: *mut c_double,
        out_max_y: *mut c_double,
        out_max_z: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_compute_boundable_world_bounds(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_min_x: *mut c_double,
        out_min_y: *mut c_double,
        out_min_z: *mut c_double,
        out_max_x: *mut c_double,
        out_max_y: *mut c_double,
        out_max_z: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_read_skel_joint_names(
        stage: *const FreeusdStage,
        skeleton_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_read_material_surface_shader_path(
        stage: *const FreeusdStage,
        material_path: *const c_char,
        out_shader_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_diffuse_color(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_rgb: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_emissive_color(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_rgb: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_metallic(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_value: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_roughness(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_value: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_opacity(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_value: *mut c_float,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_diffuse_texture_asset_path(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_normal_texture_asset_path(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_occlusion_texture_asset_path(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_metallic_texture_asset_path(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_preview_surface_roughness_texture_asset_path(
        stage: *const FreeusdStage,
        shader_path: *const c_char,
        time: c_double,
        out_path: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_lux_distant_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxDistantLightSample,
    ) -> c_int;
    fn freeusd_stage_read_lux_sphere_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxSphereLightSample,
    ) -> c_int;
    fn freeusd_stage_read_lux_rect_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxRectLightSample,
    ) -> c_int;
    fn freeusd_stage_read_lux_disk_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxDiskLightSample,
    ) -> c_int;
    fn freeusd_stage_read_lux_cylinder_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxCylinderLightSample,
    ) -> c_int;
    fn freeusd_stage_read_lux_dome_light_sample(
        stage: *const FreeusdStage,
        light_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdLuxDomeLightSample,
    ) -> c_int;
    fn freeusd_stage_read_openvdb_asset_info(
        stage: *const FreeusdStage,
        asset_path: *const c_char,
        time: c_double,
        out_file_path: *mut *mut c_char,
        out_field_name: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_stage_read_physics_scene_sample(
        stage: *const FreeusdStage,
        scene_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdPhysicsSceneSample,
    ) -> c_int;
    fn freeusd_stage_read_physics_rigid_body_sample(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdPhysicsRigidBodySample,
    ) -> c_int;
    fn freeusd_stage_read_physics_collision_sample(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdPhysicsCollisionSample,
    ) -> c_int;
    fn freeusd_stage_read_physics_mass_sample(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdPhysicsMassSample,
    ) -> c_int;
    fn freeusd_stage_read_physics_fixed_joint_sample(
        stage: *const FreeusdStage,
        joint_path: *const c_char,
        time: c_double,
        out_sample: *mut FreeusdPhysicsFixedJointSample,
    ) -> c_int;
    fn freeusd_usdskel_compute_skinning_matrices(
        joint_count: usize,
        joint_world_row_major: *const c_double,
        inverse_bind_row_major: *const c_double,
        out_palette_row_major: *mut c_double,
    ) -> c_int;
    fn freeusd_stage_deform_points_with_skeleton(
        stage: *const FreeusdStage,
        skeleton_path: *const c_char,
        animation_path: *const c_char,
        time: c_double,
        point_count: usize,
        in_points_xyz: *const f32,
        joint_indices: *const c_int,
        joint_weights: *const f32,
        influences_per_point: usize,
        out_points_xyz: *mut f32,
    ) -> c_int;
    fn freeusd_usdutils_assess_engine_runtime_support(
        stage: *const FreeusdStage,
        out: *mut FreeusdEngineRuntimeSupport,
    ) -> c_int;
    fn freeusd_usdutils_build_spatial_grounding_context(
        stage: *const FreeusdStage,
        time: c_double,
        out_records: *mut *mut FreeusdSpatialGroundingRecord,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_usdutils_spatial_grounding_records_free(
        records: *mut FreeusdSpatialGroundingRecord,
        count: usize,
    );
    fn freeusd_stage_list_semantic_label_sets(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_stage_read_semantic_labels(
        stage: *const FreeusdStage,
        prim_path: *const c_char,
        instance_name: *const c_char,
        out_strings: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdEngineRuntimeSupport {
    pub recommended_mode: c_int,
    pub uses_composed_layer_stack: c_int,
    pub uses_references: c_int,
    pub uses_payloads: c_int,
    pub uses_inherits: c_int,
    pub uses_specializes: c_int,
    pub uses_variant_selection: c_int,
    pub uses_variant_sets: c_int,
    pub uses_relocates: c_int,
    pub uses_prefix_substitutions: c_int,
    pub uses_time_samples: c_int,
    pub uses_relationships: c_int,
    pub uses_custom_data: c_int,
    pub uses_attribute_connections: c_int,
    pub uses_skel_bound_meshes: c_int,
    pub uses_blend_shapes: c_int,
    pub uses_skel_animation: c_int,
    pub uses_material_bindings: c_int,
    pub uses_preview_surface: c_int,
    pub uses_preview_surface_textures: c_int,
    pub uses_lux_lights: c_int,
    pub uses_composed_prim_kind: c_int,
    pub uses_prim_active_opinions: c_int,
    pub uses_kind_active_through_arcs: c_int,
    pub uses_custom_data_through_arcs: c_int,
    pub uses_physics_scenes: c_int,
    pub uses_rigid_body_api: c_int,
    pub uses_collision_api: c_int,
    pub uses_physics_fixed_joints: c_int,
    pub uses_open_vdb_assets: c_int,
    pub uses_volumes: c_int,
    pub uses_semantic_labels: c_int,
}

pub type EngineRuntimeSupport = FreeusdEngineRuntimeSupport;

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FreeusdSemanticLabelSet {
    pub name_utf8: *mut c_char,
    pub labels_utf8: *mut *mut c_char,
    pub label_count: usize,
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FreeusdSpatialGroundingRecord {
    pub path_utf8: *mut c_char,
    pub name_utf8: *mut c_char,
    pub parent_path_utf8: *mut c_char,
    pub sibling_names_utf8: *mut *mut c_char,
    pub sibling_name_count: usize,
    pub semantic_label_sets: *mut FreeusdSemanticLabelSet,
    pub semantic_label_set_count: usize,
    pub world_position: [c_double; 3],
    pub has_world_bound: c_int,
    pub world_bound_dimensions: [c_double; 3],
    pub has_mass_kg: c_int,
    pub mass_kg: c_double,
}

#[derive(Debug, Clone, PartialEq)]
pub struct SemanticLabelSet {
    pub name: String,
    pub labels: Vec<String>,
}

#[derive(Debug, Clone, PartialEq)]
pub struct SpatialGroundingRecord {
    pub path: String,
    pub name: String,
    pub parent_path: String,
    pub sibling_names: Vec<String>,
    pub semantic_label_sets: Vec<SemanticLabelSet>,
    pub world_position: [f64; 3],
    pub has_world_bound: bool,
    pub world_bound_dimensions: [f64; 3],
    pub mass_kg: Option<f64>,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdLuxDistantLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub angle: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LuxDistantLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub angle: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdLuxSphereLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub radius: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LuxSphereLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub radius: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdLuxRectLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub width: c_float,
    pub height: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LuxRectLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub width: f32,
    pub height: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdLuxDiskLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub radius: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LuxDiskLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub radius: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdLuxCylinderLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub length: c_float,
    pub radius: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LuxCylinderLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub length: f32,
    pub radius: f32,
}

#[repr(C)]
#[derive(Debug)]
pub struct FreeusdLuxDomeLightSample {
    pub intensity: c_float,
    pub color: [c_float; 3],
    pub texture_file_asset_path_utf8: *mut c_char,
    pub texture_format_utf8: *mut c_char,
}

impl Default for FreeusdLuxDomeLightSample {
    fn default() -> Self {
        Self {
            intensity: 0.0,
            color: [0.0; 3],
            texture_file_asset_path_utf8: ptr::null_mut(),
            texture_format_utf8: ptr::null_mut(),
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct LuxDomeLightSample {
    pub intensity: f32,
    pub color: [f32; 3],
    pub texture_file_asset_path: String,
    pub texture_format: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct OpenVDBAssetInfo {
    pub file_path: String,
    pub field_name: String,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdPhysicsSceneSample {
    pub gravity_direction: [c_float; 3],
    pub gravity_magnitude: c_float,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct PhysicsSceneSample {
    pub gravity_direction: [f32; 3],
    pub gravity_magnitude: f32,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdPhysicsRigidBodySample {
    pub mass: c_float,
    pub has_kinematic_enabled: c_int,
    pub kinematic_enabled: c_int,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct PhysicsRigidBodySample {
    pub mass: f32,
    pub has_kinematic_enabled: bool,
    pub kinematic_enabled: bool,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdPhysicsCollisionSample {
    pub collision_enabled: c_int,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct PhysicsCollisionSample {
    pub collision_enabled: bool,
}

#[repr(C)]
#[derive(Debug, Clone, Copy, Default)]
pub struct FreeusdPhysicsMassSample {
    pub density: c_float,
    pub center_of_mass: [c_float; 3],
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct PhysicsMassSample {
    pub density: f32,
    pub center_of_mass: [f32; 3],
}

#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub struct FreeusdPhysicsFixedJointSample {
    pub body0_path_utf8: *mut c_char,
    pub body1_path_utf8: *mut c_char,
    pub joint_enabled: c_int,
}

impl Default for FreeusdPhysicsFixedJointSample {
    fn default() -> Self {
        Self {
            body0_path_utf8: ptr::null_mut(),
            body1_path_utf8: ptr::null_mut(),
            joint_enabled: 0,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PhysicsFixedJointSample {
    pub body0_path: String,
    pub body1_path: String,
    pub joint_enabled: bool,
}

/// C API `FREEUSD_ERR_NOT_FOUND` (e.g. unmapped relocate / prefix substitution / customLayerData string read).
pub const ERR_NOT_FOUND: i32 = 3;

/// Matches C `FreeusdPrimSpecifierKind` / `freeusd::sdf::Layer::PrimSpecifierKind` order.
#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PrimSpecifierKind {
    Default = 0,
    Def = 1,
    Class = 2,
    Over = 3,
}

/// Project version string (borrowed from C static storage).
pub fn version_string() -> &'static str {
    unsafe {
        let p = freeusd_version_string();
        CStr::from_ptr(p).to_str().unwrap_or("")
    }
}

/// USDC crate file magic prefix (`PXR-USDC`; borrowed from C static storage).
pub fn usdc_crate_identifier() -> &'static str {
    unsafe {
        let p = freeusd_usdc_crate_identifier_utf8();
        CStr::from_ptr(p).to_str().unwrap_or("")
    }
}

/// Sniff-only USD container kind (matches C `FreeusdUsdFileKind`).
#[repr(i32)]
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum UsdFileKind {
    IoOrEmpty = 0,
    UsdaAscii = 1,
    UsdcCrate = 2,
    Unknown = 3,
}

/// Reads the first bytes of `path` (no full USDC decode). Returns `(kind, optional_detail)` or a non-zero C API code.
pub fn detect_usd_file_kind_from_path(path: &str) -> Result<(UsdFileKind, Option<String>), i32> {
    let c = CString::new(path).map_err(|_| 1i32)?;
    let mut kind: c_int = 0;
    let mut detail: *mut c_char = ptr::null_mut();
    let rc =
        unsafe { freeusd_detect_usd_file_kind_from_path_utf8(c.as_ptr(), &mut kind, &mut detail) };
    if rc != 0 {
        return Err(rc);
    }
    let k = match kind {
        0 => UsdFileKind::IoOrEmpty,
        1 => UsdFileKind::UsdaAscii,
        2 => UsdFileKind::UsdcCrate,
        _ => UsdFileKind::Unknown,
    };
    let detail_opt = if detail.is_null() {
        None
    } else {
        let s = unsafe { CStr::from_ptr(detail) }
            .to_string_lossy()
            .into_owned();
        unsafe { freeusd_string_free(detail) };
        Some(s)
    };
    Ok((k, detail_opt))
}

/// Decoded USDC bootstrap (matches C `FreeusdUsdcBootstrap` layout).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UsdcBootstrap {
    pub file_version_major: u8,
    pub file_version_minor: u8,
    pub file_version_patch: u8,
    pub toc_byte_offset: i64,
}

/// Reads the 88-byte USDC bootstrap from `path`.
pub fn read_usdc_bootstrap_from_path(path: &str) -> Result<UsdcBootstrap, i32> {
    let c = CString::new(path).map_err(|_| 1i32)?;
    let mut raw = FreeusdUsdcBootstrap {
        file_version_major: 0,
        file_version_minor: 0,
        file_version_patch: 0,
        reserved: [0; 5],
        toc_byte_offset: 0,
    };
    let rc = unsafe { freeusd_read_usdc_bootstrap_from_path_utf8(c.as_ptr(), &mut raw) };
    if rc != 0 {
        return Err(rc);
    }
    Ok(UsdcBootstrap {
        file_version_major: raw.file_version_major,
        file_version_minor: raw.file_version_minor,
        file_version_patch: raw.file_version_patch,
        toc_byte_offset: raw.toc_byte_offset,
    })
}

/// One TOC section (name + byte range in the crate file).
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UsdcTocSection {
    pub name: String,
    pub start_byte_offset: i64,
    pub size_bytes: i64,
}

fn toc_section_from_raw(raw: &FreeusdUsdcTocSection) -> UsdcTocSection {
    let bytes: &[u8] =
        unsafe { std::slice::from_raw_parts(raw.name.as_ptr() as *const u8, raw.name.len()) };
    let end = bytes.iter().position(|&b| b == 0).unwrap_or(bytes.len());
    let name = String::from_utf8_lossy(&bytes[..end]).into_owned();
    UsdcTocSection {
        name,
        start_byte_offset: raw.start_byte_offset,
        size_bytes: raw.size_bytes,
    }
}

/// Reads the USDC table of contents (section names and file ranges). `max_sections` caps how many
/// sections the file may declare (pass at least the expected count).
pub fn read_usdc_toc_from_path(
    path: &str,
    max_sections: u64,
) -> Result<(u64, Vec<UsdcTocSection>), i32> {
    let c = CString::new(path).map_err(|_| 1i32)?;
    let mut total: u64 = 0;
    let mut returned: u64 = 0;
    let mut raw_ptr: *mut FreeusdUsdcTocSection = ptr::null_mut();
    let rc = unsafe {
        freeusd_read_usdc_toc_from_path_utf8(
            c.as_ptr(),
            max_sections,
            &mut total,
            &mut raw_ptr,
            &mut returned,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    let mut out = Vec::new();
    if !raw_ptr.is_null() && returned > 0 {
        for i in 0..returned {
            let raw = unsafe { &*raw_ptr.add(i as usize) };
            out.push(toc_section_from_raw(raw));
        }
        unsafe { freeusd_usdc_toc_sections_free(raw_ptr) };
    }
    Ok((total, out))
}

/// Reads one raw USDC section payload by name. The returned bytes are copied into Rust-owned memory.
pub fn read_usdc_section_bytes_from_path(
    path: &str,
    section_name: &str,
    max_bytes: u64,
) -> Result<Vec<u8>, i32> {
    let c_path = CString::new(path).map_err(|_| 1i32)?;
    let c_name = CString::new(section_name).map_err(|_| 1i32)?;
    let mut raw_ptr: *mut u8 = ptr::null_mut();
    let mut size: u64 = 0;
    let rc = unsafe {
        freeusd_read_usdc_section_bytes_from_path_utf8(
            c_path.as_ptr(),
            c_name.as_ptr(),
            max_bytes,
            &mut raw_ptr,
            &mut size,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw_ptr.is_null() || size == 0 {
        return Ok(Vec::new());
    }
    let out = unsafe { std::slice::from_raw_parts(raw_ptr as *const u8, size as usize) }.to_vec();
    unsafe { freeusd_bytes_free(raw_ptr.cast()) };
    Ok(out)
}

fn read_usdc_string_list(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
    f: unsafe extern "C" fn(*const c_char, u64, u64, *mut *mut *mut c_char, *mut usize) -> c_int,
) -> Result<Vec<String>, i32> {
    let c_path = CString::new(path).map_err(|_| 1i32)?;
    let mut raw_ptr: *mut *mut c_char = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        f(
            c_path.as_ptr(),
            max_entries,
            max_total_bytes,
            &mut raw_ptr,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    let mut out = Vec::new();
    if !raw_ptr.is_null() && count > 0 {
        for i in 0..count {
            let s = unsafe { CStr::from_ptr(*raw_ptr.add(i)) }
                .to_string_lossy()
                .into_owned();
            out.push(s);
        }
        unsafe { freeusd_path_list_free(raw_ptr, count) };
    }
    Ok(out)
}

pub fn read_usdc_token_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<String>, i32> {
    read_usdc_string_list(
        path,
        max_entries,
        max_total_bytes,
        freeusd_read_usdc_token_table_from_path_utf8,
    )
}

pub fn read_usdc_string_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<String>, i32> {
    read_usdc_string_list(
        path,
        max_entries,
        max_total_bytes,
        freeusd_read_usdc_string_table_from_path_utf8,
    )
}

pub fn read_usdc_path_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<String>, i32> {
    read_usdc_string_list(
        path,
        max_entries,
        max_total_bytes,
        freeusd_read_usdc_path_table_from_path_utf8,
    )
}

pub fn read_usdc_fields_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<UsdcFieldEntry>, i32> {
    let cpath = CString::new(path).map_err(|_| 1i32)?;
    let mut raw: *mut FreeusdUsdcFieldEntry = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        freeusd_read_usdc_fields_table_from_path_utf8(
            cpath.as_ptr(),
            max_entries,
            max_total_bytes,
            &mut raw,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw.is_null() || count == 0 {
        return Ok(Vec::new());
    }
    let slice = unsafe { std::slice::from_raw_parts(raw, count) };
    let out = slice
        .iter()
        .map(|e| UsdcFieldEntry {
            token_index: e.token_index,
            value_type_token_index: e.value_type_token_index,
        })
        .collect();
    unsafe { freeusd_usdc_fields_entries_free(raw) };
    Ok(out)
}

pub fn read_usdc_specs_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<UsdcSpecEntry>, i32> {
    let cpath = CString::new(path).map_err(|_| 1i32)?;
    let mut raw: *mut FreeusdUsdcSpecEntry = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        freeusd_read_usdc_specs_table_from_path_utf8(
            cpath.as_ptr(),
            max_entries,
            max_total_bytes,
            &mut raw,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw.is_null() || count == 0 {
        return Ok(Vec::new());
    }
    let slice = unsafe { std::slice::from_raw_parts(raw, count) };
    let out = slice
        .iter()
        .map(|e| UsdcSpecEntry {
            path_index: e.path_index,
            field_set_index: e.field_set_index,
            spec_type: e.spec_type,
        })
        .collect();
    unsafe { freeusd_usdc_specs_entries_free(raw) };
    Ok(out)
}

pub fn read_usdc_fieldsets_table_from_path(
    path: &str,
    max_field_sets: u64,
    max_fields_per_set: u64,
    max_total_bytes: u64,
) -> Result<Vec<UsdcFieldSet>, i32> {
    let cpath = CString::new(path).map_err(|_| 1i32)?;
    let mut raw: *mut FreeusdUsdcFieldSet = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        freeusd_read_usdc_fieldsets_table_from_path_utf8(
            cpath.as_ptr(),
            max_field_sets,
            max_fields_per_set,
            max_total_bytes,
            &mut raw,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw.is_null() || count == 0 {
        return Ok(Vec::new());
    }
    let mut out = Vec::with_capacity(count);
    for i in 0..count {
        let set = unsafe { &*raw.add(i) };
        let slice = if set.field_count == 0 || set.field_indices.is_null() {
            &[]
        } else {
            unsafe { std::slice::from_raw_parts(set.field_indices, set.field_count as usize) }
        };
        out.push(UsdcFieldSet {
            field_indices: slice.to_vec(),
        });
    }
    unsafe { freeusd_usdc_fieldsets_free(raw, count) };
    Ok(out)
}

pub fn read_usdc_values_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<UsdcValueBlob>, i32> {
    let cpath = CString::new(path).map_err(|_| 1i32)?;
    let mut raw: *mut FreeusdUsdcValueBlob = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        freeusd_read_usdc_values_table_from_path_utf8(
            cpath.as_ptr(),
            max_entries,
            max_total_bytes,
            &mut raw,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw.is_null() || count == 0 {
        return Ok(Vec::new());
    }
    let out = (0..count)
        .map(|i| {
            let blob = unsafe { &*raw.add(i) };
            if blob.byte_count == 0 || blob.bytes.is_null() {
                return UsdcValueBlob { bytes: Vec::new() };
            }
            let slice = unsafe { std::slice::from_raw_parts(blob.bytes, blob.byte_count as usize) };
            UsdcValueBlob {
                bytes: slice.to_vec(),
            }
        })
        .collect();
    unsafe { freeusd_usdc_values_blobs_free(raw, count) };
    Ok(out)
}

pub fn read_usdc_typed_values_table_from_path(
    path: &str,
    max_entries: u64,
    max_total_bytes: u64,
) -> Result<Vec<UsdcTypedValue>, i32> {
    let cpath = CString::new(path).map_err(|_| 1i32)?;
    let mut raw: *mut FreeusdUsdcTypedValue = ptr::null_mut();
    let mut count: usize = 0;
    let rc = unsafe {
        freeusd_read_usdc_typed_values_table_from_path_utf8(
            cpath.as_ptr(),
            max_entries,
            max_total_bytes,
            &mut raw,
            &mut count,
        )
    };
    if rc != 0 {
        return Err(rc);
    }
    if raw.is_null() || count == 0 {
        return Ok(Vec::new());
    }
    let out = (0..count)
        .map(|i| unsafe { usdc_typed_value_from_c(&*raw.add(i)) })
        .collect();
    unsafe { freeusd_usdc_typed_values_free(raw, count) };
    Ok(out)
}

/// Thread-local last error from the C API.
pub fn last_error_message() -> &'static str {
    unsafe {
        let p = freeusd_last_error_message();
        CStr::from_ptr(p).to_str().unwrap_or("")
    }
}

pub struct Layer {
    ptr: *mut FreeusdLayer,
}

impl Drop for Layer {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe { freeusd_layer_free(self.ptr) };
            self.ptr = ptr::null_mut();
        }
    }
}

impl Layer {
    pub fn new_anonymous(identifier: Option<&str>) -> Option<Self> {
        let c = identifier.map(|s| std::ffi::CString::new(s).ok()).flatten();
        let p = unsafe {
            freeusd_layer_new_anonymous(match &c {
                Some(s) => s.as_ptr(),
                None => ptr::null(),
            })
        };
        if p.is_null() {
            None
        } else {
            Some(Self { ptr: p })
        }
    }

    pub fn load_usda(&mut self, text: &str) -> i32 {
        let cs = match std::ffi::CString::new(text) {
            Ok(s) => s,
            Err(_) => return 1,
        };
        unsafe { freeusd_layer_load_usda_from_string(self.ptr, cs.as_ptr()) }
    }

    /// Replace the contents from a .usda/.usdc/.usdz file or a package-relative path.
    pub fn load_file(&mut self, path: &str) -> Result<(), String> {
        let p = CString::new(path).map_err(|e| e.to_string())?;
        if unsafe { freeusd_layer_load_file_utf8(self.ptr, p.as_ptr()) } != 0 {
            return Err(last_error_message().to_string());
        }
        Ok(())
    }

    /// Save; ".usdc" and ".usd" write a binary crate, ".usda" writes text.
    pub fn save_file(&self, path: &str) -> Result<(), String> {
        let p = CString::new(path).map_err(|e| e.to_string())?;
        if unsafe { freeusd_layer_save_file_utf8(self.ptr, p.as_ptr()) } != 0 {
            return Err(last_error_message().to_string());
        }
        Ok(())
    }
}

/// Evaluate a variable expression against variables given as a USDA dictionary (may be empty).
/// Returns JSON {"value": ..., "errors": [...]}.
pub fn evaluate_variable_expression_json(expression: &str, variables_usda: &str) -> Option<String> {
    let e = CString::new(expression).ok()?;
    let v = CString::new(variables_usda).ok()?;
    take_c_string(unsafe { freeusd_evaluate_variable_expression_json_utf8(e.as_ptr(), v.as_ptr()) })
}

/// Parse spline text (the "{ ... }" after ".spline =") for an attribute of type `type_name`
/// (double, float, half or timecode) and evaluate it at `times`. JSON with the parsed spline
/// and "values" (null where there is no value), or {"error": ...}.
pub fn evaluate_spline_json(type_name: &str, spline_usda: &str, times: &[f64]) -> Option<String> {
    let t = CString::new(type_name).ok()?;
    let s = CString::new(spline_usda).ok()?;
    take_c_string(unsafe { freeusd_spline_evaluate_json_utf8(t.as_ptr(), s.as_ptr(), times.as_ptr(), times.len()) })
}

/// True for package-relative paths ("outer[inner]").
pub fn is_package_relative_path(path: &str) -> bool {
    match CString::new(path) {
        Ok(p) => (unsafe { freeusd_ar_is_package_relative_path_utf8(p.as_ptr()) }) != 0,
        Err(_) => false,
    }
}

/// Join a package path and a packaged path.
pub fn join_package_relative_path(package: &str, packaged: &str) -> Option<String> {
    let a = CString::new(package).ok()?;
    let b = CString::new(packaged).ok()?;
    take_c_string(unsafe { freeusd_ar_join_package_relative_path_utf8(a.as_ptr(), b.as_ptr()) })
}

/// Split at the outermost package, or the innermost when `innermost` is true.
pub fn split_package_relative_path(path: &str, innermost: bool) -> Option<(String, String)> {
    let p = CString::new(path).ok()?;
    let mut a: *mut c_char = ptr::null_mut();
    let mut b: *mut c_char = ptr::null_mut();
    if unsafe { freeusd_ar_split_package_relative_path_utf8(p.as_ptr(), innermost as c_int, &mut a, &mut b) } != 0 {
        return None;
    }
    Some((take_c_string(a)?, take_c_string(b)?))
}

/// Anchor an asset path to a layer identifier (inside packages when needed).
pub fn anchor_asset_path(asset_path: &str, anchor: &str) -> Option<String> {
    let a = CString::new(asset_path).ok()?;
    let b = CString::new(anchor).ok()?;
    take_c_string(unsafe { freeusd_ar_anchor_asset_path_utf8(a.as_ptr(), b.as_ptr()) })
}

/// True when the file or (possibly nested) packaged file exists.
pub fn asset_exists(path: &str) -> bool {
    match CString::new(path) {
        Ok(p) => (unsafe { freeusd_ar_asset_exists_utf8(p.as_ptr()) }) != 0,
        Err(_) => false,
    }
}

pub struct Stage {
    ptr: *mut FreeusdStage,
}

impl Drop for Stage {
    fn drop(&mut self) {
        if !self.ptr.is_null() {
            unsafe { freeusd_stage_free(self.ptr) };
            self.ptr = ptr::null_mut();
        }
    }
}

/// Policy for `Stage::open_from_root_file` (matches C ABI integers and C++ `RootLayerSublayersPolicy`).
pub mod root_sublayers {
    pub const NONE: i32 = 0;
    pub const SHALLOW: i32 = 1;
    pub const DEPTH_FIRST: i32 = 2;
}

impl Stage {
    pub fn attach_root_layer(layer: &Layer) -> Option<Self> {
        let p = unsafe { freeusd_stage_attach_root_layer(layer.ptr as *const FreeusdLayer) };
        if p.is_null() {
            None
        } else {
            Some(Self { ptr: p })
        }
    }

    /// Open a USDA root file from disk (`sublayer_policy`: see [`root_sublayers`]).
    pub fn open_from_root_file(path: &str, sublayer_policy: i32) -> Option<Self> {
        let cs = std::ffi::CString::new(path).ok()?;
        let p = unsafe {
            freeusd_stage_open_from_root_file_utf8(cs.as_ptr(), sublayer_policy as c_int)
        };
        if p.is_null() {
            None
        } else {
            Some(Self { ptr: p })
        }
    }

    fn optional_layer_double(
        &self,
        f: unsafe extern "C" fn(*const FreeusdStage, *mut c_double, *mut c_int) -> c_int,
    ) -> Result<Option<f64>, i32> {
        let mut v: c_double = 0.0;
        let mut has: c_int = 0;
        let rc = unsafe { f(self.ptr as *const FreeusdStage, &mut v, &mut has) };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(if has != 0 { Some(v as f64) } else { None })
    }

    pub fn start_time_code(&self) -> Result<Option<f64>, i32> {
        self.optional_layer_double(freeusd_stage_get_start_time_code)
    }

    pub fn end_time_code(&self) -> Result<Option<f64>, i32> {
        self.optional_layer_double(freeusd_stage_get_end_time_code)
    }

    pub fn time_codes_per_second(&self) -> Result<Option<f64>, i32> {
        self.optional_layer_double(freeusd_stage_get_time_codes_per_second)
    }

    pub fn frames_per_second(&self) -> Result<Option<f64>, i32> {
        self.optional_layer_double(freeusd_stage_get_frames_per_second)
    }

    pub fn meters_per_unit(&self) -> Result<Option<f64>, i32> {
        self.optional_layer_double(freeusd_stage_get_meters_per_unit)
    }

    pub fn frame_precision(&self) -> Result<Option<i64>, i32> {
        let mut v: i64 = 0;
        let mut has: c_int = 0;
        let rc = unsafe {
            freeusd_stage_get_frame_precision(self.ptr as *const FreeusdStage, &mut v, &mut has)
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(if has != 0 { Some(v) } else { None })
    }

    pub fn up_axis(&self) -> Result<Option<String>, i32> {
        let mut out: *mut c_char = ptr::null_mut();
        let rc =
            unsafe { freeusd_stage_get_up_axis_utf8(self.ptr as *const FreeusdStage, &mut out) };
        if rc as i32 == ERR_NOT_FOUND {
            return Ok(None);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    pub fn prim_order_paths(&self) -> Result<Vec<String>, i32> {
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_prim_order_paths_utf8(
                self.ptr as *const FreeusdStage,
                &mut rows,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            v.push(s);
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }

    /// Composed USDA `def` / `class` / `over` specifier for `prim_path`.
    pub fn resolve_prim_specifier_kind(&self, prim_path: &str) -> Result<PrimSpecifierKind, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_resolve_prim_specifier_kind(self.ptr as *const FreeusdStage, pp.as_ptr())
        };
        if rc < 0 {
            return Err(-rc);
        }
        match rc {
            0 => Ok(PrimSpecifierKind::Default),
            1 => Ok(PrimSpecifierKind::Def),
            2 => Ok(PrimSpecifierKind::Class),
            3 => Ok(PrimSpecifierKind::Over),
            _ => Err(rc as i32),
        }
    }

    /// Composed prim active flag (defaults to true when no opinion exists).
    pub fn resolve_prim_active(&self, prim_path: &str) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut out: c_int = 0;
        let rc = unsafe {
            freeusd_stage_resolve_prim_active(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out != 0)
        }
    }

    /// True if any composed layer authors an `active` opinion for `prim_path`.
    pub fn resolve_has_prim_active_opinion(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_resolve_has_prim_active_opinion)
    }

    /// Composed schema kind token text (for example, `Xform`) for `prim_path`.
    pub fn resolve_prim_kind(&self, prim_path: &str) -> Result<Option<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let out = unsafe {
            freeusd_stage_resolve_prim_kind(self.ptr as *const FreeusdStage, pp.as_ptr())
        };
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    /// True if the composed prim has a schema kind opinion.
    pub fn resolve_has_prim_kind(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_resolve_has_prim_kind)
    }

    /// True if `prim_path` exists in the composed stage (maps to `freeusd_stage_prim_is_valid`).
    pub fn prim_path_in_use(&self, prim_path: &str) -> Result<bool, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let rc =
            unsafe { freeusd_stage_prim_is_valid(self.ptr as *const FreeusdStage, pp.as_ptr()) };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    pub fn read_field_double(&self, prim_path: &str, attr: &str, time: f64) -> Result<f64, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut out: c_double = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_double(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out as f64)
        }
    }

    /// Composed scalar as `f32` (`float` or coerced from double / int / bool).
    pub fn read_field_float(&self, prim_path: &str, attr: &str, time: f64) -> Result<f32, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut out: c_float = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_float(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out as f32)
        }
    }

    /// Composed `bool` at `time` (strict; bool payload only).
    pub fn read_field_bool(&self, prim_path: &str, attr: &str, time: f64) -> Result<bool, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut out: c_int = 0;
        let rc = unsafe {
            freeusd_stage_read_field_bool(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out != 0)
        }
    }

    /// Composed integer (`int64` / coerced scalars per C ABI) at `time`.
    pub fn read_field_int64(&self, prim_path: &str, attr: &str, time: f64) -> Result<i64, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut out: i64 = 0;
        let rc = unsafe {
            freeusd_stage_read_field_int64(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out)
        }
    }

    /// Composed `string` or token-as-string at `time` (matches C `read_field_string`).
    pub fn read_field_string(&self, prim_path: &str, attr: &str, time: f64) -> Result<String, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut p: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_read_field_string(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut p,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if p.is_null() {
            return Ok(String::new());
        }
        let s = unsafe {
            let out = CStr::from_ptr(p).to_string_lossy().into_owned();
            freeusd_string_free(p);
            out
        };
        Ok(s)
    }

    /// Composed `double3` / `Vec3d` at `time` (strict; no `Vec3f` promotion).
    pub fn read_field_vec3d(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<(f64, f64, f64), i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut x: c_double = 0.0;
        let mut y: c_double = 0.0;
        let mut z: c_double = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_vec3d(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut x,
                &mut y,
                &mut z,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok((x as f64, y as f64, z as f64))
        }
    }

    /// Composed `float3` / `Vec3f` (or `Vec3d` narrowed to `f32`) at `time`.
    pub fn read_field_vec3f(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<(f32, f32, f32), i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut x: c_float = 0.0;
        let mut y: c_float = 0.0;
        let mut z: c_float = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_vec3f(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut x,
                &mut y,
                &mut z,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok((x as f32, y as f32, z as f32))
        }
    }

    /// Composed `matrix4d` at `time` as 16 `f64` values, row-major `m[row * 4 + col]`.
    pub fn read_field_matrix4d(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<[f64; 16], i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut m = [0.0_f64; 16];
        let rc = unsafe {
            freeusd_stage_read_field_matrix4d(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                m.as_mut_ptr(),
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(m)
        }
    }

    /// Composed `quatd` at `time` as `(real, i, j, k)`.
    pub fn read_field_quatd(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<(f64, f64, f64, f64), i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut r: c_double = 0.0;
        let mut i: c_double = 0.0;
        let mut j: c_double = 0.0;
        let mut k: c_double = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_quatd(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut r,
                &mut i,
                &mut j,
                &mut k,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok((r as f64, i as f64, j as f64, k as f64))
        }
    }

    /// Composed `quatf` (or `quatd` narrowed) at `time`.
    pub fn read_field_quatf(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<(f32, f32, f32, f32), i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut r: c_float = 0.0;
        let mut i: c_float = 0.0;
        let mut j: c_float = 0.0;
        let mut k: c_float = 0.0;
        let rc = unsafe {
            freeusd_stage_read_field_quatf(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut r,
                &mut i,
                &mut j,
                &mut k,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok((r as f32, i as f32, j as f32, k as f32))
        }
    }

    /// Composed `token` (not a plain string) at `time`.
    pub fn read_field_token(&self, prim_path: &str, attr: &str, time: f64) -> Result<String, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut p: *mut c_char = std::ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_read_field_token(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut p,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if p.is_null() {
            return Ok(String::new());
        }
        let s = unsafe {
            let out = std::ffi::CStr::from_ptr(p).to_string_lossy().into_owned();
            freeusd_string_free(p);
            out
        };
        Ok(s)
    }

    /// Composed `token[]` at `time` (empty vec is ok).
    pub fn read_field_token_array(
        &self,
        prim_path: &str,
        attr: &str,
        time: f64,
    ) -> Result<Vec<String>, i32> {
        let pp = std::ffi::CString::new(prim_path).map_err(|_| 1)?;
        let an = std::ffi::CString::new(attr).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = std::ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_read_field_token_array(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                time as c_double,
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if n == 0 || arr.is_null() {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { std::ffi::CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe {
            freeusd_path_list_free(arr, n);
        }
        Ok(out)
    }

    fn stage_query_bool(
        &self,
        prim_path: &str,
        f: unsafe extern "C" fn(*const FreeusdStage, *const c_char) -> c_int,
    ) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let rc = unsafe { f(self.ptr as *const FreeusdStage, pp.as_ptr()) };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    fn stage_query_bool_attr(
        &self,
        prim_path: &str,
        attr: &str,
        f: unsafe extern "C" fn(*const FreeusdStage, *const c_char, *const c_char) -> c_int,
    ) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let an = CString::new(attr).map_err(|_| 1)?;
        let rc = unsafe { f(self.ptr as *const FreeusdStage, pp.as_ptr(), an.as_ptr()) };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    fn stage_list_prim_strings(
        &self,
        prim_path: &str,
        f: unsafe extern "C" fn(
            *const FreeusdStage,
            *const c_char,
            *mut *mut *mut c_char,
            *mut usize,
        ) -> c_int,
    ) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            f(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if n == 0 || arr.is_null() {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe {
            freeusd_path_list_free(arr, n);
        }
        Ok(out)
    }

    /// Sorted composed time-sample times for an attribute.
    pub fn list_field_sample_times(&self, prim_path: &str, attr: &str) -> Result<Vec<f64>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let an = CString::new(attr).map_err(|_| 1)?;
        let mut raw: *mut c_double = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_field_sample_times(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                &mut raw,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if n == 0 || raw.is_null() {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(raw, n) };
        let out: Vec<f64> = slice.iter().map(|&t| t as f64).collect();
        unsafe {
            freeusd_double_array_free(raw);
        }
        Ok(out)
    }

    pub fn has_field_opinion(&self, prim_path: &str, attr: &str) -> Result<bool, i32> {
        self.stage_query_bool_attr(prim_path, attr, freeusd_stage_has_field_opinion)
    }

    pub fn has_attribute_connection(&self, prim_path: &str, attr: &str) -> Result<bool, i32> {
        self.stage_query_bool_attr(prim_path, attr, freeusd_stage_has_attribute_connection)
    }

    pub fn attribute_connection_target(&self, prim_path: &str, attr: &str) -> Result<String, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let an = CString::new(attr).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_attribute_connection_target(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                an.as_ptr(),
                &mut out,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(String::new());
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe {
            freeusd_string_free(out);
        }
        Ok(s)
    }

    pub fn list_prim_references(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        self.stage_list_prim_strings(prim_path, freeusd_stage_list_prim_references)
    }

    pub fn has_prim_references(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_has_prim_references)
    }

    pub fn list_prim_inherits(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        self.stage_list_prim_strings(prim_path, freeusd_stage_list_prim_inherits)
    }

    pub fn has_prim_inherits(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_has_prim_inherits)
    }

    pub fn list_prim_specializes(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        self.stage_list_prim_strings(prim_path, freeusd_stage_list_prim_specializes)
    }

    pub fn has_prim_specializes(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_has_prim_specializes)
    }

    pub fn list_prim_payloads(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        self.stage_list_prim_strings(prim_path, freeusd_stage_list_prim_payloads)
    }

    pub fn has_prim_payloads(&self, prim_path: &str) -> Result<bool, i32> {
        self.stage_query_bool(prim_path, freeusd_stage_has_prim_payloads)
    }

    pub fn composed_prim_custom_data_utf8(
        &self,
        prim_path: &str,
        key: &str,
    ) -> Result<String, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let k = CString::new(key).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_composed_prim_custom_data(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                k.as_ptr(),
                &mut out,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(String::new());
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe {
            freeusd_string_free(out);
        }
        Ok(s)
    }

    pub fn composed_prim_custom_data_int64(&self, prim_path: &str, key: &str) -> Result<i64, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let k = CString::new(key).map_err(|_| 1)?;
        let mut out: i64 = 0;
        let rc = unsafe {
            freeusd_stage_get_composed_prim_custom_data_int64(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                k.as_ptr(),
                &mut out,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(out)
        }
    }

    pub fn prim_custom_data_key_in_any_layer(
        &self,
        prim_path: &str,
        key: &str,
    ) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let k = CString::new(key).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_prim_custom_data_key_in_any_layer(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                k.as_ptr(),
            )
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    pub fn list_composed_prim_custom_data_keys(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_composed_prim_custom_data_keys(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if n == 0 || arr.is_null() {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe {
            freeusd_path_list_free(arr, n);
        }
        Ok(out)
    }

    /// Local transform matrix (row-major 16 doubles) via validated `usdGeom::Xformable`.
    pub fn compute_local_transform_matrix4d(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<[f64; 16], i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut m = [0.0f64; 16];
        let rc = unsafe {
            freeusd_stage_compute_local_transform_matrix4d(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                m.as_mut_ptr(),
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(m)
    }

    /// Local-to-world transform matrix (row-major 16 doubles) via validated `usdGeom::Xformable`.
    pub fn compute_local_to_world_transform_matrix4d(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<[f64; 16], i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut m = [0.0f64; 16];
        let rc = unsafe {
            freeusd_stage_compute_local_to_world_transform_matrix4d(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                m.as_mut_ptr(),
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(m)
    }

    /// Inherited visibility via validated `usdGeom::Imageable`.
    pub fn compute_imageable_visibility(&self, prim_path: &str, time: f64) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut vis: c_int = 0;
        let rc = unsafe {
            freeusd_stage_compute_imageable_visibility(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut vis,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(vis != 0)
    }

    /// Inherited purpose via validated `usdGeom::Imageable`.
    pub fn compute_imageable_purpose(&self, prim_path: &str, time: f64) -> Result<String, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_compute_imageable_purpose_utf8(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(String::new());
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(s)
    }

    /// Local-space bounds via validated `usdGeom::Boundable`.
    pub fn compute_boundable_local_bounds(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<(f64, f64, f64, f64, f64, f64), i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let (mut min_x, mut min_y, mut min_z, mut max_x, mut max_y, mut max_z) =
            (0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
        let rc = unsafe {
            freeusd_stage_compute_boundable_local_bounds(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut min_x,
                &mut min_y,
                &mut min_z,
                &mut max_x,
                &mut max_y,
                &mut max_z,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok((min_x, min_y, min_z, max_x, max_y, max_z))
    }

    /// World-space bounds via validated `usdGeom::Boundable`.
    pub fn compute_boundable_world_bounds(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<(f64, f64, f64, f64, f64, f64), i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let (mut min_x, mut min_y, mut min_z, mut max_x, mut max_y, mut max_z) =
            (0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
        let rc = unsafe {
            freeusd_stage_compute_boundable_world_bounds(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut min_x,
                &mut min_y,
                &mut min_z,
                &mut max_x,
                &mut max_y,
                &mut max_z,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok((min_x, min_y, min_z, max_x, max_y, max_z))
    }

    pub fn read_skel_joint_names(&self, skeleton_path: &str) -> Result<Vec<String>, i32> {
        let sp = CString::new(skeleton_path).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_read_skel_joint_names(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if n == 0 || arr.is_null() {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe {
            freeusd_path_list_free(arr, n);
        }
        Ok(out)
    }

    pub fn assess_engine_runtime_support(&self) -> Result<EngineRuntimeSupport, i32> {
        let mut raw = FreeusdEngineRuntimeSupport::default();
        let rc = unsafe {
            freeusd_usdutils_assess_engine_runtime_support(
                self.ptr as *const FreeusdStage,
                &mut raw,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(raw)
        }
    }

    pub fn build_spatial_grounding_context(
        &self,
        time: f64,
    ) -> Result<Vec<SpatialGroundingRecord>, i32> {
        fn string_from_ptr(p: *const c_char) -> String {
            if p.is_null() {
                String::new()
            } else {
                unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() }
            }
        }

        let mut raw: *mut FreeusdSpatialGroundingRecord = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_usdutils_build_spatial_grounding_context(
                self.ptr as *const FreeusdStage,
                time as c_double,
                &mut raw,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if raw.is_null() || count == 0 {
            return Ok(Vec::new());
        }
        let rows = unsafe { std::slice::from_raw_parts(raw, count) };
        let mut out = Vec::with_capacity(count);
        for row in rows {
            let siblings = if row.sibling_names_utf8.is_null() || row.sibling_name_count == 0 {
                Vec::new()
            } else {
                let sibling_ptrs = unsafe {
                    std::slice::from_raw_parts(row.sibling_names_utf8, row.sibling_name_count)
                };
                sibling_ptrs
                    .iter()
                    .filter_map(|&p| {
                        if p.is_null() {
                            None
                        } else {
                            Some(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() })
                        }
                    })
                    .collect()
            };
            let semantic_label_sets =
                if row.semantic_label_sets.is_null() || row.semantic_label_set_count == 0 {
                    Vec::new()
                } else {
                    let set_rows = unsafe {
                        std::slice::from_raw_parts(
                            row.semantic_label_sets,
                            row.semantic_label_set_count,
                        )
                    };
                    set_rows
                        .iter()
                        .map(|set| {
                            let labels = if set.labels_utf8.is_null() || set.label_count == 0 {
                                Vec::new()
                            } else {
                                let label_ptrs = unsafe {
                                    std::slice::from_raw_parts(set.labels_utf8, set.label_count)
                                };
                                label_ptrs
                                    .iter()
                                    .filter_map(|&p| {
                                        if p.is_null() {
                                            None
                                        } else {
                                            Some(unsafe {
                                                CStr::from_ptr(p).to_string_lossy().into_owned()
                                            })
                                        }
                                    })
                                    .collect()
                            };
                            SemanticLabelSet {
                                name: string_from_ptr(set.name_utf8),
                                labels,
                            }
                        })
                        .collect()
                };
            out.push(SpatialGroundingRecord {
                path: string_from_ptr(row.path_utf8),
                name: string_from_ptr(row.name_utf8),
                parent_path: string_from_ptr(row.parent_path_utf8),
                sibling_names: siblings,
                semantic_label_sets,
                world_position: [
                    row.world_position[0],
                    row.world_position[1],
                    row.world_position[2],
                ],
                has_world_bound: row.has_world_bound != 0,
                world_bound_dimensions: [
                    row.world_bound_dimensions[0],
                    row.world_bound_dimensions[1],
                    row.world_bound_dimensions[2],
                ],
                mass_kg: if row.has_mass_kg != 0 {
                    Some(row.mass_kg)
                } else {
                    None
                },
            });
        }
        unsafe {
            freeusd_usdutils_spatial_grounding_records_free(raw, count);
        }
        Ok(out)
    }

    pub fn list_semantic_label_sets(&self, prim_path: &str) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_semantic_label_sets(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if arr.is_null() || n == 0 {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe { freeusd_path_list_free(arr, n) };
        Ok(out)
    }

    pub fn read_semantic_labels(
        &self,
        prim_path: &str,
        instance_name: &str,
    ) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let inst = CString::new(instance_name).map_err(|_| 1)?;
        let mut arr: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        let rc = unsafe {
            freeusd_stage_read_semantic_labels(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                inst.as_ptr(),
                &mut arr,
                &mut n,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if arr.is_null() || n == 0 {
            return Ok(Vec::new());
        }
        let slice = unsafe { std::slice::from_raw_parts(arr, n) };
        let mut out = Vec::with_capacity(n);
        for &p in slice {
            if !p.is_null() {
                out.push(unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() });
            }
        }
        unsafe { freeusd_path_list_free(arr, n) };
        Ok(out)
    }

    /// Resolve a Material `outputs:surface` connection to the connected shader prim path.
    pub fn read_material_surface_shader_path(&self, material_path: &str) -> Result<String, i32> {
        let mp = CString::new(material_path).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_read_material_surface_shader_path(
                self.ptr as *const FreeusdStage,
                mp.as_ptr(),
                &mut out,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(String::new());
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(s)
    }

    /// Read `UsdPreviewSurface` `inputs:diffuseColor` from a shader prim.
    pub fn read_preview_surface_diffuse_color(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<[f32; 3], i32> {
        self.read_preview_surface_color_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_diffuse_color,
        )
    }

    /// Read `UsdPreviewSurface` `inputs:emissiveColor` from a shader prim.
    pub fn read_preview_surface_emissive_color(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<[f32; 3], i32> {
        self.read_preview_surface_color_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_emissive_color,
        )
    }

    fn read_preview_surface_color_with(
        &self,
        shader_path: &str,
        time: f64,
        f: unsafe extern "C" fn(
            *const FreeusdStage,
            *const c_char,
            c_double,
            *mut c_float,
        ) -> c_int,
    ) -> Result<[f32; 3], i32> {
        let sp = CString::new(shader_path).map_err(|_| 1)?;
        let mut rgb = [0.0f32; 3];
        let rc = unsafe {
            f(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                time as c_double,
                rgb.as_mut_ptr(),
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(rgb)
        }
    }

    /// Read `UsdPreviewSurface` `inputs:metallic` from a shader prim.
    pub fn read_preview_surface_metallic(&self, shader_path: &str, time: f64) -> Result<f32, i32> {
        self.read_preview_surface_scalar_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_metallic,
        )
    }

    /// Read `UsdPreviewSurface` `inputs:roughness` from a shader prim.
    pub fn read_preview_surface_roughness(&self, shader_path: &str, time: f64) -> Result<f32, i32> {
        self.read_preview_surface_scalar_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_roughness,
        )
    }

    /// Read `UsdPreviewSurface` `inputs:opacity` from a shader prim.
    pub fn read_preview_surface_opacity(&self, shader_path: &str, time: f64) -> Result<f32, i32> {
        self.read_preview_surface_scalar_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_opacity,
        )
    }

    fn read_preview_surface_scalar_with(
        &self,
        shader_path: &str,
        time: f64,
        f: unsafe extern "C" fn(
            *const FreeusdStage,
            *const c_char,
            c_double,
            *mut c_float,
        ) -> c_int,
    ) -> Result<f32, i32> {
        let sp = CString::new(shader_path).map_err(|_| 1)?;
        let mut value = 0.0f32;
        let rc = unsafe {
            f(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                time as c_double,
                &mut value,
            )
        };
        if rc != 0 {
            Err(rc as i32)
        } else {
            Ok(value)
        }
    }

    /// Read a direct or connected diffuse texture asset path from a preview-surface shader.
    pub fn read_preview_surface_diffuse_texture_asset_path(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<String, i32> {
        self.read_preview_surface_texture_asset_path_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_diffuse_texture_asset_path,
        )
    }

    /// Read a connected normal texture asset path from a preview-surface shader.
    pub fn read_preview_surface_normal_texture_asset_path(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<String, i32> {
        self.read_preview_surface_texture_asset_path_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_normal_texture_asset_path,
        )
    }

    /// Read a connected occlusion texture asset path from a preview-surface shader.
    pub fn read_preview_surface_occlusion_texture_asset_path(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<String, i32> {
        self.read_preview_surface_texture_asset_path_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_occlusion_texture_asset_path,
        )
    }

    /// Read a connected metallic texture asset path from a preview-surface shader.
    pub fn read_preview_surface_metallic_texture_asset_path(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<String, i32> {
        self.read_preview_surface_texture_asset_path_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_metallic_texture_asset_path,
        )
    }

    /// Read a connected roughness texture asset path from a preview-surface shader.
    pub fn read_preview_surface_roughness_texture_asset_path(
        &self,
        shader_path: &str,
        time: f64,
    ) -> Result<String, i32> {
        self.read_preview_surface_texture_asset_path_with(
            shader_path,
            time,
            freeusd_stage_read_preview_surface_roughness_texture_asset_path,
        )
    }

    fn read_preview_surface_texture_asset_path_with(
        &self,
        shader_path: &str,
        time: f64,
        f: unsafe extern "C" fn(
            *const FreeusdStage,
            *const c_char,
            c_double,
            *mut *mut c_char,
        ) -> c_int,
    ) -> Result<String, i32> {
        let sp = CString::new(shader_path).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            f(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                time as c_double,
                &mut out,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(String::new());
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(s)
    }

    /// Read `UsdLuxDistantLight` intensity, color, and angle from a light prim.
    pub fn read_lux_distant_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxDistantLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxDistantLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_distant_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(LuxDistantLightSample {
            intensity: raw.intensity,
            color: raw.color,
            angle: raw.angle,
        })
    }

    /// Read `UsdLuxSphereLight` intensity, color, and radius from a light prim.
    pub fn read_lux_sphere_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxSphereLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxSphereLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_sphere_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(LuxSphereLightSample {
            intensity: raw.intensity,
            color: raw.color,
            radius: raw.radius,
        })
    }

    /// Read `UsdLuxRectLight` intensity, color, width, and height from a light prim.
    pub fn read_lux_rect_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxRectLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxRectLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_rect_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(LuxRectLightSample {
            intensity: raw.intensity,
            color: raw.color,
            width: raw.width,
            height: raw.height,
        })
    }

    /// Read `UsdLuxDiskLight` intensity, color, and radius from a light prim.
    pub fn read_lux_disk_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxDiskLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxDiskLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_disk_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(LuxDiskLightSample {
            intensity: raw.intensity,
            color: raw.color,
            radius: raw.radius,
        })
    }

    /// Read `UsdLuxCylinderLight` intensity, color, length, and radius from a light prim.
    pub fn read_lux_cylinder_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxCylinderLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxCylinderLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_cylinder_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(LuxCylinderLightSample {
            intensity: raw.intensity,
            color: raw.color,
            length: raw.length,
            radius: raw.radius,
        })
    }

    /// Read `UsdLuxDomeLight` common inputs from a light prim.
    pub fn read_lux_dome_light_sample(
        &self,
        light_path: &str,
        time: f64,
    ) -> Result<LuxDomeLightSample, i32> {
        let lp = CString::new(light_path).map_err(|_| 1)?;
        let mut raw = FreeusdLuxDomeLightSample::default();
        let rc = unsafe {
            freeusd_stage_read_lux_dome_light_sample(
                self.ptr as *const FreeusdStage,
                lp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        let texture_file_asset_path = if raw.texture_file_asset_path_utf8.is_null() {
            String::new()
        } else {
            let value = unsafe {
                CStr::from_ptr(raw.texture_file_asset_path_utf8)
                    .to_string_lossy()
                    .into_owned()
            };
            unsafe { freeusd_string_free(raw.texture_file_asset_path_utf8) };
            value
        };
        let texture_format = if raw.texture_format_utf8.is_null() {
            String::new()
        } else {
            let value = unsafe {
                CStr::from_ptr(raw.texture_format_utf8)
                    .to_string_lossy()
                    .into_owned()
            };
            unsafe { freeusd_string_free(raw.texture_format_utf8) };
            value
        };
        Ok(LuxDomeLightSample {
            intensity: raw.intensity,
            color: raw.color,
            texture_file_asset_path,
            texture_format,
        })
    }

    /// Read `OpenVDBAsset` file path and field name from an asset prim.
    pub fn read_openvdb_asset_info(
        &self,
        asset_path: &str,
        time: f64,
    ) -> Result<OpenVDBAssetInfo, i32> {
        let ap = CString::new(asset_path).map_err(|_| 1)?;
        let mut file_path: *mut c_char = ptr::null_mut();
        let mut field_name: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_read_openvdb_asset_info(
                self.ptr as *const FreeusdStage,
                ap.as_ptr(),
                time as c_double,
                &mut file_path,
                &mut field_name,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        let file_path_string = if file_path.is_null() {
            String::new()
        } else {
            let s = unsafe { CStr::from_ptr(file_path).to_string_lossy().into_owned() };
            unsafe { freeusd_string_free(file_path) };
            s
        };
        let field_name_string = if field_name.is_null() {
            String::new()
        } else {
            let s = unsafe { CStr::from_ptr(field_name).to_string_lossy().into_owned() };
            unsafe { freeusd_string_free(field_name) };
            s
        };
        Ok(OpenVDBAssetInfo {
            file_path: file_path_string,
            field_name: field_name_string,
        })
    }

    /// Read `UsdPhysicsScene` gravity direction and magnitude from a physics scene prim.
    pub fn read_physics_scene_sample(
        &self,
        scene_path: &str,
        time: f64,
    ) -> Result<PhysicsSceneSample, i32> {
        let sp = CString::new(scene_path).map_err(|_| 1)?;
        let mut raw = FreeusdPhysicsSceneSample::default();
        let rc = unsafe {
            freeusd_stage_read_physics_scene_sample(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(PhysicsSceneSample {
            gravity_direction: raw.gravity_direction,
            gravity_magnitude: raw.gravity_magnitude,
        })
    }

    /// Read `PhysicsRigidBodyAPI` mass and optional kinematicEnabled from a prim.
    pub fn read_physics_rigid_body_sample(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<PhysicsRigidBodySample, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut raw = FreeusdPhysicsRigidBodySample::default();
        let rc = unsafe {
            freeusd_stage_read_physics_rigid_body_sample(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(PhysicsRigidBodySample {
            mass: raw.mass,
            has_kinematic_enabled: raw.has_kinematic_enabled != 0,
            kinematic_enabled: raw.kinematic_enabled != 0,
        })
    }

    /// Read `PhysicsCollisionAPI` collisionEnabled from a prim.
    pub fn read_physics_collision_sample(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<PhysicsCollisionSample, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut raw = FreeusdPhysicsCollisionSample::default();
        let rc = unsafe {
            freeusd_stage_read_physics_collision_sample(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(PhysicsCollisionSample {
            collision_enabled: raw.collision_enabled != 0,
        })
    }

    /// Read `PhysicsMassAPI` density and centerOfMass from a prim.
    pub fn read_physics_mass_sample(
        &self,
        prim_path: &str,
        time: f64,
    ) -> Result<PhysicsMassSample, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut raw = FreeusdPhysicsMassSample::default();
        let rc = unsafe {
            freeusd_stage_read_physics_mass_sample(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        Ok(PhysicsMassSample {
            density: raw.density,
            center_of_mass: raw.center_of_mass,
        })
    }

    /// Read `PhysicsFixedJoint` body targets and jointEnabled from a prim.
    pub fn read_physics_fixed_joint_sample(
        &self,
        joint_path: &str,
        time: f64,
    ) -> Result<PhysicsFixedJointSample, i32> {
        let jp = CString::new(joint_path).map_err(|_| 1)?;
        let mut raw = FreeusdPhysicsFixedJointSample::default();
        let rc = unsafe {
            freeusd_stage_read_physics_fixed_joint_sample(
                self.ptr as *const FreeusdStage,
                jp.as_ptr(),
                time as c_double,
                &mut raw,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        let body0_path = if raw.body0_path_utf8.is_null() {
            String::new()
        } else {
            let s = unsafe {
                CStr::from_ptr(raw.body0_path_utf8)
                    .to_string_lossy()
                    .into_owned()
            };
            unsafe { freeusd_string_free(raw.body0_path_utf8) };
            s
        };
        let body1_path = if raw.body1_path_utf8.is_null() {
            String::new()
        } else {
            let s = unsafe {
                CStr::from_ptr(raw.body1_path_utf8)
                    .to_string_lossy()
                    .into_owned()
            };
            unsafe { freeusd_string_free(raw.body1_path_utf8) };
            s
        };
        Ok(PhysicsFixedJointSample {
            body0_path,
            body1_path,
            joint_enabled: raw.joint_enabled != 0,
        })
    }

    pub fn deform_points_with_skeleton(
        &self,
        skeleton_path: &str,
        animation_path: &str,
        time: f64,
        points: &[[f32; 3]],
        indices: &[i32],
        weights: &[f32],
        influences_per_point: usize,
    ) -> Result<Vec<[f32; 3]>, i32> {
        let sp = CString::new(skeleton_path).map_err(|_| 1)?;
        let ap = CString::new(animation_path).map_err(|_| 1)?;
        let mut in_xyz = Vec::with_capacity(points.len() * 3);
        for p in points {
            in_xyz.extend_from_slice(p);
        }
        let mut out_xyz = vec![0.0f32; points.len() * 3];
        let rc = unsafe {
            freeusd_stage_deform_points_with_skeleton(
                self.ptr as *const FreeusdStage,
                sp.as_ptr(),
                ap.as_ptr(),
                time as c_double,
                points.len(),
                in_xyz.as_ptr(),
                indices.as_ptr(),
                weights.as_ptr(),
                influences_per_point,
                out_xyz.as_mut_ptr(),
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        let mut out = Vec::with_capacity(points.len());
        for i in 0..points.len() {
            out.push([out_xyz[i * 3], out_xyz[i * 3 + 1], out_xyz[i * 3 + 2]]);
        }
        Ok(out)
    }

    /// True if any composed layer authors `relocates` with this source prim path.
    pub fn relocate_source_in_any_layer(&self, from_prim: &str) -> Result<bool, i32> {
        let pp = CString::new(from_prim).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_relocate_source_in_any_layer(self.ptr as *const FreeusdStage, pp.as_ptr())
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    /// Composed relocate target for `from_prim`, or `None` if unmapped (`ERR_NOT_FOUND`).
    pub fn composed_relocate_target(&self, from_prim: &str) -> Result<Option<String>, i32> {
        let pp = CString::new(from_prim).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_composed_relocate_target_utf8(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut out,
            )
        };
        if rc as i32 == ERR_NOT_FOUND {
            return Ok(None);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    /// Sorted composed relocate pairs `(from, to)` (layer stack / USD rules).
    pub fn list_composed_relocate_pairs(&self) -> Result<Vec<(String, String)>, i32> {
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_composed_relocate_pairs_utf8(
                self.ptr as *const FreeusdStage,
                &mut rows,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            if let Some((a, b)) = s.split_once('\x1f') {
                v.push((a.to_string(), b.to_string()));
            }
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }

    pub fn prefix_substitution_key_in_any_layer(&self, from_prefix: &str) -> Result<bool, i32> {
        let pp = CString::new(from_prefix).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_prefix_substitution_key_in_any_layer(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
            )
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    pub fn composed_prefix_substitution(&self, from_prefix: &str) -> Result<Option<String>, i32> {
        let pp = CString::new(from_prefix).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_composed_prefix_substitution_utf8(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut out,
            )
        };
        if rc as i32 == ERR_NOT_FOUND {
            return Ok(None);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    pub fn list_composed_prefix_substitution_pairs(&self) -> Result<Vec<(String, String)>, i32> {
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_composed_prefix_substitution_pairs_utf8(
                self.ptr as *const FreeusdStage,
                &mut rows,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            if let Some((a, b)) = s.split_once('\x1f') {
                v.push((a.to_string(), b.to_string()));
            }
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }

    pub fn custom_layer_data_key_in_any_layer(&self, key: &str) -> Result<bool, i32> {
        let k = CString::new(key).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_custom_layer_data_key_in_any_layer(
                self.ptr as *const FreeusdStage,
                k.as_ptr(),
            )
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    pub fn composed_custom_layer_data(&self, key: &str) -> Result<Option<String>, i32> {
        let k = CString::new(key).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_composed_custom_layer_data_utf8(
                self.ptr as *const FreeusdStage,
                k.as_ptr(),
                &mut out,
            )
        };
        if rc as i32 == ERR_NOT_FOUND {
            return Ok(None);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    pub fn list_composed_custom_layer_data_keys(&self) -> Result<Vec<String>, i32> {
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_composed_custom_layer_data_keys(
                self.ptr as *const FreeusdStage,
                &mut rows,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            v.push(s);
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }

    pub fn composed_prim_variant_selection(
        &self,
        prim_path: &str,
        variant_set: &str,
    ) -> Result<Option<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let vs = CString::new(variant_set).map_err(|_| 1)?;
        let mut out: *mut c_char = ptr::null_mut();
        let rc = unsafe {
            freeusd_stage_get_composed_prim_variant_selection_utf8(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                vs.as_ptr(),
                &mut out,
            )
        };
        if rc as i32 == ERR_NOT_FOUND {
            return Ok(None);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if out.is_null() {
            return Ok(None);
        }
        let s = unsafe { CStr::from_ptr(out).to_string_lossy().into_owned() };
        unsafe { freeusd_string_free(out) };
        Ok(Some(s))
    }

    pub fn prim_variant_selection_set_in_any_layer(
        &self,
        prim_path: &str,
        variant_set: &str,
    ) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let vs = CString::new(variant_set).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_prim_variant_selection_set_in_any_layer(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                vs.as_ptr(),
            )
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    fn string_list_from_stage_path(
        &self,
        f: unsafe extern "C" fn(
            *const FreeusdStage,
            *const c_char,
            *mut *mut *mut c_char,
            *mut usize,
        ) -> c_int,
        prim_path: &str,
    ) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            f(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                &mut rows,
                &mut count,
            )
        };
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            v.push(s);
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }

    pub fn list_composed_prim_variant_selection_sets(
        &self,
        prim_path: &str,
    ) -> Result<Vec<String>, i32> {
        self.string_list_from_stage_path(
            freeusd_stage_list_composed_prim_variant_selection_sets_utf8,
            prim_path,
        )
    }

    pub fn list_composed_prim_variant_set_names(
        &self,
        prim_path: &str,
    ) -> Result<Vec<String>, i32> {
        self.string_list_from_stage_path(
            freeusd_stage_list_composed_prim_variant_set_names_utf8,
            prim_path,
        )
    }

    pub fn prim_variant_set_declared_in_any_layer(
        &self,
        prim_path: &str,
        variant_set_name: &str,
    ) -> Result<bool, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let vn = CString::new(variant_set_name).map_err(|_| 1)?;
        let rc = unsafe {
            freeusd_stage_prim_variant_set_declared_in_any_layer(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                vn.as_ptr(),
            )
        };
        if rc < 0 {
            Err(rc as i32)
        } else {
            Ok(rc == 1)
        }
    }

    pub fn list_composed_prim_variant_names(
        &self,
        prim_path: &str,
        variant_set_name: &str,
    ) -> Result<Vec<String>, i32> {
        let pp = CString::new(prim_path).map_err(|_| 1)?;
        let vn = CString::new(variant_set_name).map_err(|_| 1)?;
        let mut rows: *mut *mut c_char = ptr::null_mut();
        let mut count: usize = 0;
        let rc = unsafe {
            freeusd_stage_list_composed_prim_variant_names_utf8(
                self.ptr as *const FreeusdStage,
                pp.as_ptr(),
                vn.as_ptr(),
                &mut rows,
                &mut count,
            )
        };
        if rc as i32 == ERR_NOT_FOUND {
            return Err(ERR_NOT_FOUND);
        }
        if rc != 0 {
            return Err(rc as i32);
        }
        if count == 0 || rows.is_null() {
            return Ok(Vec::new());
        }
        let mut v = Vec::with_capacity(count);
        for i in 0..count {
            let p = unsafe { *rows.add(i) };
            if p.is_null() {
                continue;
            }
            let s = unsafe { CStr::from_ptr(p).to_string_lossy().into_owned() };
            v.push(s);
        }
        unsafe { freeusd_path_list_free(rows, count) };
        Ok(v)
    }
}

#[repr(C)]
pub struct FreeusdComposedStage {
    _private: [u8; 0],
}

extern "C" {
    fn freeusd_composed_stage_open_utf8(
        root_path_utf8: *const c_char,
        load_payloads: c_int,
    ) -> *mut FreeusdComposedStage;
    fn freeusd_composed_stage_open_ex_utf8(
        root_path_utf8: *const c_char,
        load_rules_utf8: *const c_char,
        population_mask_utf8: *const c_char,
    ) -> *mut FreeusdComposedStage;
    fn freeusd_composed_stage_prim_load_state(stage: *const FreeusdComposedStage, prim_path_utf8: *const c_char) -> c_int;
    fn freeusd_composed_stage_local_transform(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        time: f64,
        out_matrix: *mut f64,
        out_resets: *mut c_int,
    ) -> c_int;
    fn freeusd_composed_stage_local_to_world(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        time: f64,
        out_matrix: *mut f64,
    ) -> c_int;
    fn freeusd_composed_stage_world_bound(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        time: f64,
        purposes_utf8: *const c_char,
        out_min: *mut f64,
        out_max: *mut f64,
    ) -> c_int;
    fn freeusd_composed_stage_geom_json_utf8(
        stage: *const FreeusdComposedStage,
        time: f64,
        purposes_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_bound_material_utf8(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        purpose_utf8: *const c_char,
        out_material_utf8: *mut *mut c_char,
        out_binding_utf8: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_composed_stage_value_producing_attributes_json_utf8(
        stage: *const FreeusdComposedStage,
        attr_path_utf8: *const c_char,
        shader_outputs_only: c_int,
    ) -> *mut c_char;
    fn freeusd_composed_stage_material_source_utf8(
        stage: *const FreeusdComposedStage,
        material_path_utf8: *const c_char,
        terminal_utf8: *const c_char,
        render_context_utf8: *const c_char,
        out_shader_utf8: *mut *mut c_char,
        out_output_name_utf8: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_composed_stage_coord_sys_bindings_json_utf8(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_shade_network_json_utf8(
        stage: *const FreeusdComposedStage,
        render_contexts_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_light_link_utf8(
        stage: *const FreeusdComposedStage,
        light_path_utf8: *const c_char,
        prim_path_utf8: *const c_char,
        shadow: c_int,
    ) -> c_int;
    fn freeusd_composed_stage_light_list_json_utf8(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        consult_model_hierarchy_cache: c_int,
    ) -> *mut c_char;
    fn freeusd_composed_stage_collision_enabled_utf8(
        stage: *const FreeusdComposedStage,
        group_a_utf8: *const c_char,
        group_b_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_composed_stage_lux_physics_json_utf8(stage: *const FreeusdComposedStage) -> *mut c_char;
    fn freeusd_composed_stage_render_settings_json_utf8(
        stage: *const FreeusdComposedStage,
        namespaces_csv_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_render_settings_path_utf8(stage: *const FreeusdComposedStage) -> *mut c_char;
    fn freeusd_composed_stage_material_bindings_json_utf8(
        stage: *const FreeusdComposedStage,
        purposes_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_skinned_json_utf8(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        time: f64,
    ) -> *mut c_char;
    fn freeusd_composed_stage_skinned_points_json_utf8(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        time: f64,
    ) -> *mut c_char;
    fn freeusd_composed_stage_skel_json_utf8(stage: *const FreeusdComposedStage, times_utf8: *const c_char) -> *mut c_char;
    fn freeusd_composed_stage_free(stage: *mut FreeusdComposedStage);
    fn freeusd_composed_stage_to_json_utf8(stage: *const FreeusdComposedStage) -> *mut c_char;
    fn freeusd_composed_stage_error_count(stage: *const FreeusdComposedStage) -> usize;
    fn freeusd_composed_stage_error_utf8(
        stage: *const FreeusdComposedStage,
        index: usize,
    ) -> *mut c_char;
    fn freeusd_composed_stage_prim_paths_utf8(
        stage: *const FreeusdComposedStage,
        out_paths: *mut *mut *mut c_char,
        out_count: *mut usize,
    ) -> c_int;
    fn freeusd_composed_stage_specifier(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_composed_stage_value_at_time_json_utf8(
        stage: *const FreeusdComposedStage,
        attr_path_utf8: *const c_char,
        time: c_double,
    ) -> *mut c_char;
    fn freeusd_composed_stage_evaluated_value_at_time_json_utf8(
        stage: *const FreeusdComposedStage,
        attr_path_utf8: *const c_char,
        time: c_double,
    ) -> *mut c_char;
    fn freeusd_spline_evaluate_json_utf8(
        type_name_utf8: *const c_char,
        spline_usda_utf8: *const c_char,
        times: *const c_double,
        count: usize,
    ) -> *mut c_char;
    fn freeusd_evaluate_variable_expression_json_utf8(
        expression_utf8: *const c_char,
        variables_usda_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_layer_convert_file_with_crate_version_utf8(
        in_path_utf8: *const c_char,
        out_path_utf8: *const c_char,
        crate_version_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_usdc_file_version_utf8(path_utf8: *const c_char) -> *mut c_char;
    fn freeusd_layer_convert_file_utf8(
        in_path_utf8: *const c_char,
        out_path_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_layer_load_file_utf8(layer: *mut FreeusdLayer, path_utf8: *const c_char) -> c_int;
    fn freeusd_layer_save_file_utf8(layer: *const FreeusdLayer, path_utf8: *const c_char) -> c_int;
    fn freeusd_ar_is_package_relative_path_utf8(path_utf8: *const c_char) -> c_int;
    fn freeusd_ar_join_package_relative_path_utf8(
        package_utf8: *const c_char,
        packaged_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_ar_split_package_relative_path_utf8(
        path_utf8: *const c_char,
        innermost: c_int,
        out_package: *mut *mut c_char,
        out_packaged: *mut *mut c_char,
    ) -> c_int;
    fn freeusd_ar_anchor_asset_path_utf8(asset_path_utf8: *const c_char, anchor_utf8: *const c_char) -> *mut c_char;
    fn freeusd_ar_asset_exists_utf8(path_utf8: *const c_char) -> c_int;
    fn freeusd_composed_stage_to_json_ex_utf8(
        stage: *const FreeusdComposedStage,
        flags: std::os::raw::c_uint,
    ) -> *mut c_char;
    fn freeusd_composed_stage_is_a(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        schema_name_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_composed_stage_has_api(
        stage: *const FreeusdComposedStage,
        prim_path_utf8: *const c_char,
        api_name_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_composed_stage_value_or_fallback_json_utf8(
        stage: *const FreeusdComposedStage,
        attr_path_utf8: *const c_char,
        time: c_double,
    ) -> *mut c_char;
    fn freeusd_composed_stage_collection_paths_json_utf8(
        stage: *const FreeusdComposedStage,
        collection_path_utf8: *const c_char,
    ) -> *mut c_char;
    fn freeusd_composed_stage_collection_includes(
        stage: *const FreeusdComposedStage,
        collection_path_utf8: *const c_char,
        path_utf8: *const c_char,
    ) -> c_int;
    fn freeusd_composed_stage_match_path_expression_json_utf8(
        stage: *const FreeusdComposedStage,
        expression_utf8: *const c_char,
        anchor_utf8: *const c_char,
        include_properties: c_int,
    ) -> *mut c_char;
    fn freeusd_schema_registry_version() -> *const c_char;
    fn freeusd_schema_registry_json_utf8() -> *mut c_char;
}

/// `FREEUSD_COMPOSE_JSON_SCHEMA`: add per prim "isA", "propertyNames", "schemaValues".
const COMPOSE_JSON_SCHEMA: std::os::raw::c_uint = 1;

fn tri_state(r: c_int) -> Option<bool> {
    if r < 0 {
        None
    } else {
        Some(r == 1)
    }
}

/// Parse the C ABI's JSON array of path strings (paths never need escapes beyond \" and \\).
fn path_list(p: *mut c_char) -> Result<Vec<String>, String> {
    let text = take_c_string(p).ok_or_else(|| last_error_message().to_string())?;
    let inner = text.trim().trim_start_matches('[').trim_end_matches(']');
    let mut out = Vec::new();
    let mut cur = String::new();
    let mut in_str = false;
    let mut esc = false;
    for ch in inner.chars() {
        if esc {
            cur.push(ch);
            esc = false;
        } else if in_str && ch == '\\' {
            esc = true;
        } else if ch == '"' {
            if in_str {
                out.push(std::mem::take(&mut cur));
            }
            in_str = !in_str;
        } else if in_str {
            cur.push(ch);
        }
    }
    Ok(out)
}

fn take_c_string(p: *mut c_char) -> Option<String> {
    if p.is_null() {
        return None;
    }
    let s = unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned();
    unsafe { freeusd_string_free(p) };
    Some(s)
}

/// A stage composed by the spec-driven composition engine (freeusd::compose).
pub struct ComposedStage {
    ptr: *mut FreeusdComposedStage,
}

impl ComposedStage {
    /// Open a .usda, .usdc or .usdz root layer.
    pub fn open(path: &str, load_payloads: bool) -> Result<Self, String> {
        let c = CString::new(path).map_err(|e| e.to_string())?;
        let ptr = unsafe { freeusd_composed_stage_open_utf8(c.as_ptr(), load_payloads as c_int) };
        if ptr.is_null() {
            return Err(last_error_message().to_string());
        }
        Ok(Self { ptr })
    }

    /// Open with payload load rules ("/A:all,/A/B:none,/C:only") and a population mask
    /// ("/A,/B"); either may be empty.
    pub fn open_with_load_rules(path: &str, load_rules: &str, population_mask: &str) -> Result<Self, String> {
        let c = CString::new(path).map_err(|e| e.to_string())?;
        let r = CString::new(load_rules).map_err(|e| e.to_string())?;
        let m = CString::new(population_mask).map_err(|e| e.to_string())?;
        let ptr = unsafe { freeusd_composed_stage_open_ex_utf8(c.as_ptr(), r.as_ptr(), m.as_ptr()) };
        if ptr.is_null() {
            return Err(last_error_message().to_string());
        }
        Ok(Self { ptr })
    }

    /// (loaded, has_payload) of a prim, or None when it is not on the stage.
    pub fn load_state(&self, prim_path: &str) -> Option<(bool, bool)> {
        let c = CString::new(prim_path).ok()?;
        let r = unsafe { freeusd_composed_stage_prim_load_state(self.ptr, c.as_ptr()) };
        if r < 0 {
            return None;
        }
        Some((r & 1 != 0, r & 2 != 0))
    }

    /// Local transform at `time` (16 numbers, row major) and whether the prim resets the
    /// transform stack; None when the prim is not on the stage.
    pub fn local_transform(&self, prim_path: &str, time: f64) -> Option<([f64; 16], bool)> {
        let c = CString::new(prim_path).ok()?;
        let mut m = [0.0f64; 16];
        let mut r: c_int = 0;
        let rc = unsafe { freeusd_composed_stage_local_transform(self.ptr, c.as_ptr(), time, m.as_mut_ptr(), &mut r) };
        if rc != 0 {
            return None;
        }
        Some((m, r != 0))
    }

    /// Local-to-world transform at `time`; None when the prim is not on the stage.
    pub fn local_to_world(&self, prim_path: &str, time: f64) -> Option<[f64; 16]> {
        let c = CString::new(prim_path).ok()?;
        let mut m = [0.0f64; 16];
        if unsafe { freeusd_composed_stage_local_to_world(self.ptr, c.as_ptr(), time, m.as_mut_ptr()) } != 0 {
            return None;
        }
        Some(m)
    }

    /// World-aligned bound for `purposes` ("default,render"; empty means "default"):
    /// Ok(None) when empty, Err when the prim is not on the stage.
    pub fn world_bound(&self, prim_path: &str, time: f64, purposes: &str) -> Result<Option<([f64; 3], [f64; 3])>, String> {
        let c = CString::new(prim_path).map_err(|e| e.to_string())?;
        let p = CString::new(purposes).map_err(|e| e.to_string())?;
        let (mut lo, mut hi) = ([0.0f64; 3], [0.0f64; 3]);
        match unsafe { freeusd_composed_stage_world_bound(self.ptr, c.as_ptr(), time, p.as_ptr(), lo.as_mut_ptr(), hi.as_mut_ptr()) } {
            1 => Ok(Some((lo, hi))),
            0 => Ok(None),
            _ => Err(format!("prim {prim_path} is not on the stage")),
        }
    }

    /// Material bound to a prim for a purpose ("" or "allPurpose", "full", "preview"):
    /// Ok(Some((material, binding))) with material None when the winning binding targets no
    /// Material, Ok(None) when no binding applies, Err when the prim is not on the stage.
    pub fn bound_material(&self, prim_path: &str, purpose: &str) -> Result<Option<(Option<String>, String)>, String> {
        let p = CString::new(prim_path).map_err(|e| e.to_string())?;
        let u = CString::new(purpose).map_err(|e| e.to_string())?;
        let mut m: *mut c_char = std::ptr::null_mut();
        let mut b: *mut c_char = std::ptr::null_mut();
        let r = unsafe { freeusd_composed_stage_bound_material_utf8(self.ptr, p.as_ptr(), u.as_ptr(), &mut m, &mut b) };
        if r < 0 {
            return Err(format!("prim {} is not on the stage", prim_path));
        }
        let material = take_c_string(m);
        let binding = take_c_string(b);
        Ok(if r == 1 { Some((material, binding.unwrap_or_default())) } else { None })
    }

    /// Attributes producing a shading input's or output's value, as a JSON array of paths.
    pub fn value_producing_attributes_json(&self, attr_path: &str, shader_outputs_only: bool) -> Option<String> {
        let p = CString::new(attr_path).ok()?;
        take_c_string(unsafe {
            freeusd_composed_stage_value_producing_attributes_json_utf8(self.ptr, p.as_ptr(), shader_outputs_only as c_int)
        })
    }

    /// (shader path, output name) driving a Material terminal for a render context ("" = universal).
    pub fn material_source(&self, material_path: &str, terminal: &str, render_context: &str) -> Option<(String, String)> {
        let m = CString::new(material_path).ok()?;
        let t = CString::new(terminal).ok()?;
        let c = CString::new(render_context).ok()?;
        let mut s: *mut c_char = std::ptr::null_mut();
        let mut o: *mut c_char = std::ptr::null_mut();
        let r = unsafe { freeusd_composed_stage_material_source_utf8(self.ptr, m.as_ptr(), t.as_ptr(), c.as_ptr(), &mut s, &mut o) };
        if r != 1 {
            return None;
        }
        Some((take_c_string(s)?, take_c_string(o)?))
    }

    /// Coordinate system bindings that apply to a prim, as JSON [[name, binding, target], ...].
    pub fn coord_sys_bindings_json(&self, prim_path: &str) -> Option<String> {
        let p = CString::new(prim_path).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_coord_sys_bindings_json_utf8(self.ptr, p.as_ptr()) })
    }

    /// Shading networks of the whole stage for comma-separated render contexts (",ri,mtlx"), as JSON.
    pub fn shade_network_json(&self, render_contexts: &str) -> Option<String> {
        let p = CString::new(render_contexts).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_shade_network_json_utf8(self.ptr, p.as_ptr()) })
    }

    /// Whether the light reaches the prim (lightLink), or with `shadow`, casts shadows on it
    /// (shadowLink). None on error.
    pub fn light_link(&self, light_path: &str, prim_path: &str, shadow: bool) -> Option<bool> {
        let l = CString::new(light_path).ok()?;
        let p = CString::new(prim_path).ok()?;
        match unsafe { freeusd_composed_stage_light_link_utf8(self.ptr, l.as_ptr(), p.as_ptr(), shadow as c_int) } {
            r if r < 0 => None,
            r => Some(r == 1),
        }
    }

    /// Sorted lights and light filters found from a prim, as a JSON array.
    pub fn light_list_json(&self, prim_path: &str, consult_cache: bool) -> Option<String> {
        let p = CString::new(prim_path).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_light_list_json_utf8(self.ptr, p.as_ptr(), consult_cache as c_int) })
    }

    /// Whether two PhysicsCollisionGroup prims may collide. None on error.
    pub fn is_collision_enabled(&self, group_a: &str, group_b: &str) -> Option<bool> {
        let a = CString::new(group_a).ok()?;
        let b = CString::new(group_b).ok()?;
        match unsafe { freeusd_composed_stage_collision_enabled_utf8(self.ptr, a.as_ptr(), b.as_ptr()) } {
            r if r < 0 => None,
            r => Some(r == 1),
        }
    }

    /// Light links, light lists and the collision group table as JSON.
    pub fn lux_physics_json(&self) -> Option<String> {
        take_c_string(unsafe { freeusd_composed_stage_lux_physics_json_utf8(self.ptr) })
    }

    /// Render spec of every RenderSettings prim as JSON; `namespaces` like "ri,arnold" picks the
    /// extra settings ("" for every namespaced attribute the schema does not define).
    pub fn render_settings_json(&self, namespaces: &str) -> Option<String> {
        let n = CString::new(namespaces).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_render_settings_json_utf8(self.ptr, n.as_ptr()) })
    }

    /// The root layer's renderSettingsPrimPath metadata ("" when unset).
    pub fn render_settings_path(&self) -> Option<String> {
        take_c_string(unsafe { freeusd_composed_stage_render_settings_path_utf8(self.ptr) })
    }

    /// Bound material and binding of every prim for each comma-separated purpose, as JSON.
    pub fn material_bindings_json(&self, purposes: &str) -> Option<String> {
        let p = CString::new(purposes).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_material_bindings_json_utf8(self.ptr, p.as_ptr()) })
    }

    /// Skinned points of a prim at a time (blend shapes, then skinning, in the prim's space) as
    /// JSON "[[x,y,z],...]"; None when the prim is not skinned.
    /// Points, normals, extent and (rigid skinning) transform of a skinned prim as JSON.
    pub fn skinned_json(&self, prim_path: &str, time: f64) -> Option<String> {
        let p = CString::new(prim_path).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_skinned_json_utf8(self.ptr, p.as_ptr(), time) })
    }

    pub fn skinned_points_json(&self, prim_path: &str, time: f64) -> Option<String> {
        let p = CString::new(prim_path).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_skinned_points_json_utf8(self.ptr, p.as_ptr(), time) })
    }

    /// Skeleton poses and skinned points at comma-separated times ("0,1,2"), as JSON.
    pub fn skel_json(&self, times: &str) -> Option<String> {
        let t = CString::new(times).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_skel_json_utf8(self.ptr, t.as_ptr()) })
    }

    /// Transforms, bounds, purpose and visibility of every prim as JSON.
    pub fn geom_json(&self, time: f64, purposes: &str) -> Option<String> {
        let p = CString::new(purposes).ok()?;
        take_c_string(unsafe { freeusd_composed_stage_geom_json_utf8(self.ptr, time, p.as_ptr()) })
    }

    /// Stage snapshot as JSON: the cross-language contract text.
    pub fn to_json(&self) -> Option<String> {
        take_c_string(unsafe { freeusd_composed_stage_to_json_utf8(self.ptr) })
    }

    /// Composition errors that did not stop composition.
    pub fn errors(&self) -> Vec<String> {
        let n = unsafe { freeusd_composed_stage_error_count(self.ptr) };
        (0..n)
            .filter_map(|i| {
                take_c_string(unsafe { freeusd_composed_stage_error_utf8(self.ptr, i) })
            })
            .collect()
    }

    /// Populated prim paths in depth-first order.
    pub fn prim_paths(&self) -> Vec<String> {
        let mut raw: *mut *mut c_char = ptr::null_mut();
        let mut n: usize = 0;
        if unsafe { freeusd_composed_stage_prim_paths_utf8(self.ptr, &mut raw, &mut n) } != 0
            || raw.is_null()
        {
            return Vec::new();
        }
        let out = (0..n)
            .map(|i| {
                unsafe { CStr::from_ptr(*raw.add(i)) }
                    .to_string_lossy()
                    .into_owned()
            })
            .collect();
        unsafe { freeusd_path_list_free(raw, n) };
        out
    }

    /// 0 def, 1 over, 2 class, -1 when the prim is not on the stage.
    pub fn specifier(&self, prim_path: &str) -> i32 {
        let Ok(c) = CString::new(prim_path) else {
            return -1;
        };
        unsafe { freeusd_composed_stage_specifier(self.ptr, c.as_ptr()) }
    }

    /// Attribute value at a stage time as JSON, or None when it has no value then.
    pub fn value_at_time_json(&self, attr_path: &str, time: f64) -> Option<String> {
        let c = CString::new(attr_path).ok()?;
        take_c_string(unsafe {
            freeusd_composed_stage_value_at_time_json_utf8(self.ptr, c.as_ptr(), time)
        })
    }

    /// Like `value_at_time_json`, with variable expressions in asset values evaluated.
    pub fn evaluated_value_at_time_json(&self, attr_path: &str, time: f64) -> Option<String> {
        let c = CString::new(attr_path).ok()?;
        take_c_string(unsafe {
            freeusd_composed_stage_evaluated_value_at_time_json_utf8(self.ptr, c.as_ptr(), time)
        })
    }
}

impl ComposedStage {
    /// Snapshot with the schema fields per prim (same text as every other binding).
    pub fn to_schema_json(&self) -> Option<String> {
        take_c_string(unsafe {
            freeusd_composed_stage_to_json_ex_utf8(self.ptr, COMPOSE_JSON_SCHEMA)
        })
    }

    /// Whether the prim's type is `schema` or derives from it; None when the prim is missing.
    pub fn is_a(&self, prim_path: &str, schema: &str) -> Option<bool> {
        let p = CString::new(prim_path).ok()?;
        let s = CString::new(schema).ok()?;
        tri_state(unsafe { freeusd_composed_stage_is_a(self.ptr, p.as_ptr(), s.as_ptr()) })
    }

    /// Whether an API schema ("CollectionAPI" or "CollectionAPI:name") is applied; None when
    /// the prim is missing.
    pub fn has_api(&self, prim_path: &str, api: &str) -> Option<bool> {
        let p = CString::new(prim_path).ok()?;
        let a = CString::new(api).ok()?;
        tri_state(unsafe { freeusd_composed_stage_has_api(self.ptr, p.as_ptr(), a.as_ptr()) })
    }

    /// Paths a collection ("/Prim.collection:name") includes, sorted; Err with the message
    /// when it cannot be read.
    pub fn collection_paths(&self, collection_path: &str) -> Result<Vec<String>, String> {
        let c = CString::new(collection_path).map_err(|e| e.to_string())?;
        path_list(unsafe { freeusd_composed_stage_collection_paths_json_utf8(self.ptr, c.as_ptr()) })
    }

    /// Whether `path` is in the collection; None on error.
    pub fn collection_includes(&self, collection_path: &str, path: &str) -> Option<bool> {
        let c = CString::new(collection_path).ok()?;
        let p = CString::new(path).ok()?;
        tri_state(unsafe { freeusd_composed_stage_collection_includes(self.ptr, c.as_ptr(), p.as_ptr()) })
    }

    /// Stage prims (and properties, with `include_properties`) a path expression matches,
    /// sorted; Err with the message on a syntax error.
    pub fn match_path_expression(
        &self,
        expression: &str,
        anchor: &str,
        include_properties: bool,
    ) -> Result<Vec<String>, String> {
        let e = CString::new(expression).map_err(|e| e.to_string())?;
        let a = CString::new(anchor).map_err(|e| e.to_string())?;
        path_list(unsafe {
            freeusd_composed_stage_match_path_expression_json_utf8(
                self.ptr,
                e.as_ptr(),
                a.as_ptr(),
                include_properties as c_int,
            )
        })
    }

    /// Like `value_at_time_json`, falling back to the schema's fallback value.
    pub fn value_or_fallback_json(&self, attr_path: &str, time: f64) -> Option<String> {
        let c = CString::new(attr_path).ok()?;
        take_c_string(unsafe {
            freeusd_composed_stage_value_or_fallback_json_utf8(self.ptr, c.as_ptr(), time)
        })
    }
}

impl Drop for ComposedStage {
    fn drop(&mut self) {
        unsafe { freeusd_composed_stage_free(self.ptr) };
    }
}

#[repr(C)]
pub struct FreeusdStageEditor {
    _private: [u8; 0],
}

extern "C" {
    fn freeusd_stage_editor_open_utf8(root_path_utf8: *const c_char) -> *mut FreeusdStageEditor;
    fn freeusd_stage_editor_create_new_utf8(root_path_utf8: *const c_char) -> *mut FreeusdStageEditor;
    fn freeusd_stage_editor_apply_utf8(editor: *mut FreeusdStageEditor, words: *const *const c_char, count: usize) -> c_int;
    fn freeusd_stage_editor_export_usda_utf8(editor: *mut FreeusdStageEditor, layer_identifier_utf8: *const c_char) -> *mut c_char;
    fn freeusd_stage_editor_to_json_utf8(editor: *mut FreeusdStageEditor) -> *mut c_char;
    fn freeusd_stage_editor_save(editor: *mut FreeusdStageEditor) -> c_int;
    fn freeusd_stage_editor_free(editor: *mut FreeusdStageEditor);
}

/// Writes opinions into a stage's layers with OpenUSD's authoring rules (docs/authoring.md).
pub struct StageEditor {
    ptr: *mut FreeusdStageEditor,
}

impl StageEditor {
    /// Open a root layer for editing.
    pub fn open(path: &str) -> Result<Self, String> {
        let c = CString::new(path).map_err(|e| e.to_string())?;
        let ptr = unsafe { freeusd_stage_editor_open_utf8(c.as_ptr()) };
        if ptr.is_null() {
            return Err(last_error_message().to_string());
        }
        Ok(Self { ptr })
    }

    /// Start a new, empty root layer that `save` writes to `path`.
    pub fn create_new(path: &str) -> Result<Self, String> {
        let c = CString::new(path).map_err(|e| e.to_string())?;
        let ptr = unsafe { freeusd_stage_editor_create_new_utf8(c.as_ptr()) };
        if ptr.is_null() {
            return Err(last_error_message().to_string());
        }
        Ok(Self { ptr })
    }

    /// Run one edit command, e.g. `apply(&["define", "/World", "Xform"])`.
    pub fn apply(&mut self, words: &[&str]) -> Result<(), String> {
        let owned: Vec<CString> = words
            .iter()
            .map(|w| CString::new(*w))
            .collect::<Result<_, _>>()
            .map_err(|e| e.to_string())?;
        let ptrs: Vec<*const c_char> = owned.iter().map(|c| c.as_ptr()).collect();
        if unsafe { freeusd_stage_editor_apply_utf8(self.ptr, ptrs.as_ptr(), ptrs.len()) } != 0 {
            return Err(last_error_message().to_string());
        }
        Ok(())
    }

    /// A layer of the root layer stack as USDA text ("" for the root layer).
    pub fn export_usda(&mut self, layer: &str) -> Option<String> {
        let c = CString::new(layer).ok()?;
        take_c_string(unsafe { freeusd_stage_editor_export_usda_utf8(self.ptr, c.as_ptr()) })
    }

    /// Snapshot of the edited stage (same format as `ComposedStage::to_json`).
    pub fn to_json(&mut self) -> Option<String> {
        take_c_string(unsafe { freeusd_stage_editor_to_json_utf8(self.ptr) })
    }

    /// Write every edited layer to its file.
    pub fn save(&mut self) -> Result<(), String> {
        if unsafe { freeusd_stage_editor_save(self.ptr) } != 0 {
            return Err(last_error_message().to_string());
        }
        Ok(())
    }
}

impl Drop for StageEditor {
    fn drop(&mut self) {
        unsafe { freeusd_stage_editor_free(self.ptr) };
    }
}

/// OpenUSD version the embedded schema data comes from (e.g. "26.11").
pub fn schema_registry_version() -> String {
    unsafe { CStr::from_ptr(freeusd_schema_registry_version()) }
        .to_string_lossy()
        .into_owned()
}

/// The whole schema registry as JSON.
pub fn schema_registry_json() -> Option<String> {
    take_c_string(unsafe { freeusd_schema_registry_json_utf8() })
}

/// Convert .usda/.usdc/.usdz input to .usda or .usdc output (chosen by extension).
pub fn convert_layer_file(in_path: &str, out_path: &str) -> Result<(), String> {
    let i = CString::new(in_path).map_err(|e| e.to_string())?;
    let o = CString::new(out_path).map_err(|e| e.to_string())?;
    if unsafe { freeusd_layer_convert_file_utf8(i.as_ptr(), o.as_ptr()) } != 0 {
        return Err(last_error_message().to_string());
    }
    Ok(())
}

/// `convert_layer_file` writing .usdc output at `crate_version` ("0.4.0" to "0.15.0"; "" for
/// the default), raised when the content needs a newer version.
pub fn convert_layer_file_at_crate_version(in_path: &str, out_path: &str, crate_version: &str) -> Result<(), String> {
    let i = CString::new(in_path).map_err(|e| e.to_string())?;
    let o = CString::new(out_path).map_err(|e| e.to_string())?;
    let v = CString::new(crate_version).map_err(|e| e.to_string())?;
    if unsafe { freeusd_layer_convert_file_with_crate_version_utf8(i.as_ptr(), o.as_ptr(), v.as_ptr()) } != 0 {
        return Err(last_error_message().to_string());
    }
    Ok(())
}

/// Crate version of a .usdc file ("0.8.0"); None when it is not one.
pub fn usdc_file_version(path: &str) -> Option<String> {
    let p = CString::new(path).ok()?;
    take_c_string(unsafe { freeusd_usdc_file_version_utf8(p.as_ptr()) })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;

    fn fixture_path(name: &str) -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join("../../../tests/fixtures")
            .join(name)
    }

    // Same snapshots as C c_compose_contract, Python and Go (byte for byte).
    #[test]
    fn composed_stage_contract() {
        for name in ["arcs", "relocate", "specifier", "order"] {
            let root = fixture_path(&format!("compose/{name}_root.usda"));
            let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
            let want = std::fs::read_to_string(fixture_path(&format!(
                "compose/{name}_root.expected.json"
            )))
            .unwrap();
            assert_eq!(stage.to_json().as_deref(), Some(want.as_str()), "{name}");
            assert!(stage.errors().is_empty(), "{name}");
        }
    }

    #[test]
    fn composed_stage_schema() {
        let root = fixture_path("compose/schema_root.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        let want =
            std::fs::read_to_string(fixture_path("compose/schema_root.expected.json")).unwrap();
        assert_eq!(stage.to_schema_json().as_deref(), Some(want.as_str()));
        assert_eq!(stage.is_a("/World/Ground", "Gprim"), Some(true));
        assert_eq!(stage.is_a("/World/Group", "Xformable"), Some(false));
        assert_eq!(stage.is_a("/Nope", "Typed"), None);
        assert_eq!(
            stage.has_api("/World/Ground", "CollectionAPI:lights"),
            Some(true)
        );
        assert_eq!(
            stage
                .value_or_fallback_json("/World/Ground.orientation", 0.0)
                .as_deref(),
            Some("\"rightHanded\"")
        );
        assert_eq!(schema_registry_version(), "26.11");
        let coll = ComposedStage::open(
            fixture_path("compose/collection_root.usda").to_str().unwrap(),
            true,
        )
        .expect("open");
        assert_eq!(
            coll.collection_paths("/World.collection:lights").unwrap(),
            vec!["/World/Lights".to_string(), "/World/Lights/Key".to_string()]
        );
        assert_eq!(
            coll.collection_includes("/World.collection:lights", "/World/Lights/Off"),
            Some(false)
        );
        assert_eq!(
            coll.match_path_expression("//{isa:Gprim}", "/", false).unwrap(),
            vec!["/World/Set/Floor".to_string()]
        );
        assert!(coll.match_path_expression("/A &", "/", false).is_err());
        assert!(schema_registry_json()
            .unwrap()
            .contains("\"name\":\"Mesh\""));
    }

    #[test]
    fn composed_stage_queries_and_convert() {
        let root = fixture_path("compose/arcs_root.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(
            stage.prim_paths().first().map(String::as_str),
            Some("/World")
        );
        assert_eq!(stage.specifier("/Base"), 2);
        assert_eq!(stage.specifier("/Nope"), -1);
        assert_eq!(
            stage.value_at_time_json("/World.fromSub", 20.0).as_deref(),
            Some("5")
        );
        let dir = std::env::temp_dir();
        let usdc = dir.join(format!("freeusd_rust_compose_{}.usdc", std::process::id()));
        let usda = dir.join(format!("freeusd_rust_compose_{}.usda", std::process::id()));
        convert_layer_file(root.to_str().unwrap(), usdc.to_str().unwrap()).expect("to usdc");
        convert_layer_file(usdc.to_str().unwrap(), usda.to_str().unwrap()).expect("to usda");
        assert!(std::fs::read_to_string(&usda)
            .unwrap()
            .starts_with("#usda 1.0"));
        assert!(convert_layer_file(root.to_str().unwrap(), "x.txt").is_err());
        let old = usdc.with_extension("old.usdc");
        convert_layer_file_at_crate_version(root.to_str().unwrap(), old.to_str().unwrap(), "0.4.0").expect("0.4.0");
        assert_eq!(usdc_file_version(old.to_str().unwrap()).as_deref(), Some("0.4.0"));
        assert_eq!(usdc_file_version(usdc.to_str().unwrap()).as_deref(), Some("0.8.0"));
        assert!(convert_layer_file_at_crate_version(root.to_str().unwrap(), old.to_str().unwrap(), "0.3.0").is_err());
        let _ = std::fs::remove_file(old);
        let _ = std::fs::remove_file(usdc);
        let _ = std::fs::remove_file(usda);
    }

    #[test]
    fn variable_expressions() {
        assert_eq!(
            evaluate_variable_expression_json("`\"${A}/f\"`", "{ string A = \"x\" }").as_deref(),
            Some(r#"{"value":"x/f","errors":[]}"#)
        );
        let root = fixture_path("compose/expr_root.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(
            stage.evaluated_value_at_time_json("/P.model", 0.0).as_deref(),
            Some("\"chair_high.usdc\"")
        );
        assert_eq!(stage.value_at_time_json("/P.c", 0.0).as_deref(), Some("1"));
    }

    #[test]
    fn stage_editor() {
        let dir = std::env::temp_dir().join(format!("freeusd_rust_edit_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let root = dir.join("root.usda");
        let mut ed = StageEditor::create_new(root.to_str().unwrap()).expect("new");
        ed.apply(&["define", "/World/Box", "Cube"]).unwrap();
        ed.apply(&["set", "/World/Box.size", "2"]).unwrap();
        assert!(ed.apply(&["arc", "/World", "references", "</A>", "9"]).is_err());
        let text = ed.export_usda("").unwrap();
        assert!(text.contains("def Cube \"Box\"") && text.contains("double size = 2"), "{}", text);
        assert!(ed.to_json().unwrap().contains("\"/World/Box\""));
        ed.save().unwrap();
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert!(stage.to_json().unwrap().contains("\"/World/Box\""));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn skel() {
        let root = fixture_path("compose/skel.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert!(stage.skinned_points_json("/R/D", 2.0).unwrap().starts_with("[[0,0,1],[0.91421356"));
        assert!(stage.skinned_points_json("/R/Skel", 0.0).is_none());
        assert!(stage.skinned_json("/R/G/C", 2.0).unwrap().contains("\"transform\":["));
        assert!(stage.skinned_json("/R/Skel", 0.0).is_none());
        assert!(stage.skel_json("0,2").unwrap().contains("\"/R/Skel\""));
    }

    #[test]
    fn shade_network() {
        let root = fixture_path("compose/shade_network.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(
            stage.value_producing_attributes_json("/Looks/Mat/NG/Surf.inputs:roughness", false).unwrap(),
            "[\"/Looks/Mat.inputs:rough\"]"
        );
        assert_eq!(
            stage.material_source("/Looks/Mat", "surface", "ri"),
            Some(("/Looks/Mat/Ri".to_string(), "out".to_string()))
        );
        assert!(stage.material_source("/Looks/Mat", "volume", "").is_none());
        assert!(stage.coord_sys_bindings_json("/World/Child").unwrap().starts_with("[[\"uv:binding\""));
        assert!(stage.shade_network_json(",ri").unwrap().contains("\"materials\""));
    }

    #[test]
    fn render_settings() {
        let root = fixture_path("compose/render.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(stage.render_settings_path().as_deref(), Some("/Render/Settings"));
        assert!(stage.render_settings_json("ri").unwrap().contains("\"ri:foo\":\"bar\""));
    }

    #[test]
    fn lux_physics() {
        let root = fixture_path("compose/lux.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(stage.light_link("/World/Key", "/World/Set/Cup", false), Some(false));
        assert_eq!(stage.light_link("/World/Key", "/World/Set/Table", true), Some(true));
        assert_eq!(stage.light_list_json("/World", true).as_deref(), Some("[\"/World/Set/Key\"]"));
        assert_eq!(stage.is_collision_enabled("/Physics/Debris", "/Physics/Dust"), Some(false));
        assert!(stage.lux_physics_json().unwrap().contains("\"collision\""));
    }

    #[test]
    fn material_binding() {
        let root = fixture_path("compose/material_binding.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(
            stage.bound_material("/Root/A", "full").unwrap(),
            Some((Some("/Looks/M4".to_string()), "/Root.material:binding:collection:full:qq".to_string()))
        );
        assert_eq!(stage.bound_material("/Looks", "").unwrap(), None);
        assert!(stage.bound_material("/Nope", "").is_err());
        assert!(stage.material_bindings_json("allPurpose").unwrap().contains("/Root/E/F"));
    }

    #[test]
    fn geom() {
        let root = fixture_path("compose/geom.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(stage.world_bound("/W/C", 0.0, "").unwrap(), Some(([-1.0, 0.0, 1.0], [3.0, 4.0, 5.0])));
        assert_eq!(stage.world_bound("/W/G", 0.0, "default").unwrap(), None);
        assert!(stage.world_bound("/Nope", 0.0, "").is_err());
        let (m, resets) = stage.local_transform("/W/R", 0.0).unwrap();
        assert!(resets && m[14] == -10.0);
        assert_eq!(&stage.local_to_world("/W/C", 0.0).unwrap()[12..15], &[1.0, 2.0, 3.0]);
        assert!(stage.geom_json(0.0, "").unwrap().contains("\"/W/C\""));
    }

    #[test]
    fn load_rules() {
        let root = fixture_path("compose/payload_root.usda");
        let stage = ComposedStage::open_with_load_rules(root.to_str().unwrap(), "/:none,/C/D:all", "/A,/C").expect("open");
        assert_eq!(stage.load_state("/A"), Some((false, true)));
        assert_eq!(stage.load_state("/C/D/Kid"), Some((true, false)));
        assert_eq!(stage.load_state("/B"), None);
        assert!(ComposedStage::open_with_load_rules(root.to_str().unwrap(), "/A:sometimes", "").is_err());
    }

    #[test]
    fn splines() {
        assert_eq!(
            evaluate_spline_json("double", "{ 0: 0; post linear, 10: 10 }", &[5.0, -1.0]).as_deref(),
            Some(r#"{"curveType":"bezier","preExtrapolation":"held","preSlope":0,"postExtrapolation":"held","postSlope":0,"innerLoop":null,"knots":[{"time":0,"value":0,"preValue":null,"interpolation":"linear","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"},{"time":10,"value":10,"preValue":null,"interpolation":"held","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"}],"values":[5,0]}"#)
        );
        let root = fixture_path("compose/splines.usda");
        let stage = ComposedStage::open(root.to_str().unwrap(), true).expect("open");
        assert_eq!(stage.value_at_time_json("/P.a", 1.0).as_deref(), Some("0.5"));
        assert_eq!(stage.value_at_time_json("/P.r", -1.0).as_deref(), Some("2"));
    }

    #[test]
    fn package_paths_and_usdc_save() {
        assert_eq!(
            join_package_relative_path("a.usdz[b.usdz]", "c.usda").as_deref(),
            Some("a.usdz[b.usdz[c.usda]]")
        );
        assert_eq!(
            split_package_relative_path("a.usdz[b.usdz[c.usda]]", true),
            Some(("a.usdz[b.usdz]".to_string(), "c.usda".to_string()))
        );
        assert_eq!(
            anchor_asset_path("../t.png", "/x/a.usdz[b.usdz[sub/c.usda]]").as_deref(),
            Some("/x/a.usdz[b.usdz[t.png]]")
        );
        assert!(is_package_relative_path("a.usdz[b]") && !is_package_relative_path("a[b]c"));
        let pkg = fixture_path("parity_package.usdz");
        let pkg = pkg.to_str().unwrap();
        assert!(asset_exists(&format!("{pkg}[textures/albedo.png]")));
        assert!(!asset_exists(&format!("{pkg}[nope.png]")));
        let mut layer = Layer::new_anonymous(Some("pkg")).expect("layer");
        layer.load_file(&format!("{pkg}[root.usda]")).expect("load");
        let out = std::env::temp_dir().join(format!("freeusd_rust_saved_{}.usdc", std::process::id()));
        layer.save_file(out.to_str().unwrap()).expect("save");
        let stage = ComposedStage::open(out.to_str().unwrap(), true).expect("open saved");
        assert_eq!(stage.value_at_time_json("/Asset.size", 0.0).as_deref(), Some("2"));
        let _ = std::fs::remove_file(out);
        assert!(layer.save_file("x.usdz").is_err());
    }

    #[test]
    fn version_non_empty() {
        assert!(!version_string().is_empty());
    }

    #[test]
    fn usdc_crate_id_is_pxr_magic() {
        assert_eq!(usdc_crate_identifier(), "PXR-USDC");
    }

    #[test]
    fn read_usdc_bootstrap_roundtrip() {
        let dir = std::env::temp_dir();
        let p = dir.join(format!("freeusd_rust_boot_{}.usdc", std::process::id()));
        let mut buf = vec![0u8; 128];
        buf[0..8].copy_from_slice(usdc_crate_identifier().as_bytes());
        buf[8] = 0;
        buf[9] = 8;
        buf[10] = 0;
        buf[16..24].copy_from_slice(&88i64.to_le_bytes());
        std::fs::write(&p, &buf).expect("write bootstrap");
        let b = read_usdc_bootstrap_from_path(&p.to_string_lossy()).expect("read bootstrap");
        let _ = std::fs::remove_file(&p);
        assert_eq!(b.file_version_major, 0);
        assert_eq!(b.file_version_minor, 8);
        assert_eq!(b.file_version_patch, 0);
        assert_eq!(b.toc_byte_offset, 88);
    }

    #[test]
    fn read_usdc_toc_roundtrip() {
        let dir = std::env::temp_dir();
        let p = dir.join(format!("freeusd_rust_toc_{}.usdc", std::process::id()));
        let mut buf = vec![0u8; 160];
        buf[0..8].copy_from_slice(usdc_crate_identifier().as_bytes());
        buf[8] = 0;
        buf[9] = 8;
        buf[10] = 0;
        buf[16..24].copy_from_slice(&88i64.to_le_bytes());
        buf[88..96].copy_from_slice(&2u64.to_le_bytes());
        buf[96..103].copy_from_slice(b"TOKENS\x00");
        buf[128..134].copy_from_slice(b"PATHS\x00");
        buf[128 + 16..128 + 24].copy_from_slice(&120i64.to_le_bytes());
        buf[128 + 24..128 + 32].copy_from_slice(&40i64.to_le_bytes());
        std::fs::write(&p, &buf).expect("write toc");
        let (n, secs) = read_usdc_toc_from_path(&p.to_string_lossy(), 16).expect("read toc");
        let _ = std::fs::remove_file(&p);
        assert_eq!(n, 2);
        assert_eq!(secs.len(), 2);
        assert_eq!(secs[0].name, "TOKENS");
        assert_eq!(secs[1].name, "PATHS");
        assert_eq!(secs[1].start_byte_offset, 120);
        assert_eq!(secs[1].size_bytes, 40);
    }

    #[test]
    fn read_usdc_section_bytes_roundtrip() {
        let dir = std::env::temp_dir();
        let p = dir.join(format!("freeusd_rust_section_{}.usdc", std::process::id()));
        let mut buf = vec![0u8; 160];
        buf[0..8].copy_from_slice(usdc_crate_identifier().as_bytes());
        buf[8] = 0;
        buf[9] = 8;
        buf[10] = 0;
        buf[16..24].copy_from_slice(&88i64.to_le_bytes());
        buf[88..96].copy_from_slice(&1u64.to_le_bytes());
        buf[96..103].copy_from_slice(b"TOKENS\x00");
        buf[112..120].copy_from_slice(&128i64.to_le_bytes());
        buf[120..128].copy_from_slice(&5i64.to_le_bytes());
        buf[128..133].copy_from_slice(b"alpha");
        std::fs::write(&p, &buf).expect("write section");
        let payload = read_usdc_section_bytes_from_path(&p.to_string_lossy(), "TOKENS", 64)
            .expect("read section");
        assert_eq!(payload, b"alpha");
        assert!(read_usdc_section_bytes_from_path(&p.to_string_lossy(), "MISSING", 64).is_err());
        let _ = std::fs::remove_file(&p);
    }

    #[test]
    fn read_structured_usdc_tables_from_fixture() {
        let p = fixture_path("parity_tables.usdc");
        let tokens =
            read_usdc_token_table_from_path(&p.to_string_lossy(), 8, 1024).expect("token table");
        assert_eq!(tokens, vec!["render".to_string(), "invisible".to_string()]);
        let strings =
            read_usdc_string_table_from_path(&p.to_string_lossy(), 8, 1024).expect("string table");
        assert_eq!(strings, vec!["hello".to_string(), "world".to_string()]);
        let paths =
            read_usdc_path_table_from_path(&p.to_string_lossy(), 8, 1024).expect("path table");
        assert_eq!(paths, vec!["/World".to_string(), "/World/Cube".to_string()]);
        let fields =
            read_usdc_fields_table_from_path(&p.to_string_lossy(), 8, 1024).expect("fields table");
        assert_eq!(
            fields,
            vec![
                UsdcFieldEntry {
                    token_index: 0,
                    value_type_token_index: 1,
                },
                UsdcFieldEntry {
                    token_index: 1,
                    value_type_token_index: 0,
                },
            ]
        );
        let specs =
            read_usdc_specs_table_from_path(&p.to_string_lossy(), 8, 1024).expect("specs table");
        assert_eq!(
            specs,
            vec![
                UsdcSpecEntry {
                    path_index: 0,
                    field_set_index: 0,
                    spec_type: 1,
                },
                UsdcSpecEntry {
                    path_index: 1,
                    field_set_index: 1,
                    spec_type: 2,
                },
            ]
        );
        let fieldsets = read_usdc_fieldsets_table_from_path(&p.to_string_lossy(), 8, 8, 1024)
            .expect("fieldsets table");
        assert_eq!(
            fieldsets,
            vec![
                UsdcFieldSet {
                    field_indices: vec![0, 1],
                },
                UsdcFieldSet {
                    field_indices: vec![1],
                },
            ]
        );

        let typed = read_usdc_typed_values_table_from_path(&p.to_string_lossy(), 19, 1024)
            .expect("typed values");
        assert_eq!(typed.len(), 19);
        assert_eq!(typed[0].kind, 1);
        assert_eq!(typed[0].int32_value, 42);
        assert_eq!(typed[1].kind, 2);
        assert!((typed[1].float_value - 1.5f32).abs() < 1e-5);
        assert_eq!(typed[2].kind, 3);
        assert_eq!(typed[2].token_index, 0);
        assert_eq!(typed[3].kind, 4);
        assert!(typed[3].bool_value);
        assert_eq!(typed[14].kind, 15);
        assert!((typed[14].vec4f_value[0] - 1.0f32).abs() < 1e-5);
        assert!((typed[14].vec4f_value[3] - 4.0f32).abs() < 1e-5);
        assert_eq!(typed[15].kind, 16);
        assert!((typed[15].vec2d_value[0] - 0.5f64).abs() < 1e-12);
        assert!((typed[15].vec2d_value[1] - 1.75f64).abs() < 1e-12);
        assert_eq!(typed[16].kind, 17);
        assert!((typed[16].quatf_value[0] - 1.0f32).abs() < 1e-5);
        assert!((typed[16].quatf_value[3] - 0.125f32).abs() < 1e-5);
        assert_eq!(typed[17].kind, 18);
        assert!((typed[17].quatd_value[0] - 1.0f64).abs() < 1e-12);
        assert!((typed[17].quatd_value[3] - 0.125f64).abs() < 1e-12);
        assert_eq!(typed[18].kind, 19);
        assert_eq!(typed[18].token_index_array, vec![0, 1]);

        let values =
            read_usdc_values_table_from_path(&p.to_string_lossy(), 19, 1024).expect("values table");
        assert_eq!(values.len(), 19);
        assert_eq!(values[0].bytes.len(), 4);
    }

    #[test]
    fn detect_usd_file_kind_fixture_and_crate_prefix() {
        let fixture = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join("../../../tests/fixtures/stage_open_root.usda");
        let p = fixture.to_string_lossy();
        let (k, d) = detect_usd_file_kind_from_path(&p).expect("fixture usda");
        assert_eq!(k, UsdFileKind::UsdaAscii);
        assert!(d.is_none());

        let dir = std::env::temp_dir();
        let tmp = dir.join(format!("freeusd_rust_kind_{}.bin", std::process::id()));
        let mut payload = usdc_crate_identifier().as_bytes().to_vec();
        payload.push(0);
        std::fs::write(&tmp, &payload).expect("write temp crate prefix");
        let (k2, d2) = detect_usd_file_kind_from_path(&tmp.to_string_lossy()).expect("crate sniff");
        let _ = std::fs::remove_file(&tmp);
        assert_eq!(k2, UsdFileKind::UsdcCrate);
        assert!(d2.is_none());
    }

    #[test]
    fn open_from_root_fixture_stacks_sublayers() {
        let root = PathBuf::from(env!("CARGO_MANIFEST_DIR"))
            .join("../../../tests/fixtures/stage_open_root.usda");
        let root = root.to_string_lossy();
        let st_none = Stage::open_from_root_file(&root, root_sublayers::NONE).expect("stage none");
        assert!(
            !st_none
                .prim_path_in_use("/FromSub")
                .expect("prim_path_in_use"),
            "sub prim should be absent when sublayers disabled"
        );
        drop(st_none);

        let st = Stage::open_from_root_file(&root, root_sublayers::DEPTH_FIRST).expect("stage df");
        assert!(
            st.prim_path_in_use("/FromSub").expect("prim_path_in_use"),
            "sub prim should exist when depth-first sublayers load"
        );
    }

    #[test]
    fn read_double_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        double x = 3.0
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_smoke")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        let v = stage
            .read_field_double("/W/C", "x", 1.0)
            .expect(last_error_message());
        assert!((v - 3.0).abs() < 1e-9);
    }

    #[test]
    fn cross_language_field_read_contract() {
        let fixture = fixture_path("usd_cross_language.usda");
        let usda = std::fs::read_to_string(&fixture).expect("read fixture");
        let mut layer = Layer::new_anonymous(Some("rust_cross_lang")).expect("layer");
        assert_eq!(layer.load_usda(&usda), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");

        assert!(stage.prim_path_in_use("/Scene/Child").expect("child valid"));
        assert!(!stage
            .prim_path_in_use("/Scene/Missing")
            .expect("missing invalid"));

        assert!(
            (stage
                .read_field_double("/Scene/Child", "mass", 1.0)
                .expect("mass")
                - 2.5)
                .abs()
                < 1e-9
        );
        assert!(
            (stage
                .read_field_double("/Scene/Child", "mass", 2.0)
                .expect("mass samples")
                - 4.0)
                .abs()
                < 1e-9
        );
        assert!(
            (stage
                .read_field_float("/Scene/Child", "density", 1.0)
                .expect("density")
                - 1.25)
                .abs()
                < 1e-5
        );
        assert!(
            (stage
                .read_field_float("/Scene/Child", "mass", 1.0)
                .expect("mass float")
                - 2.5)
                .abs()
                < 1e-5
        );
        assert!(stage
            .read_field_bool("/Scene/Child", "enabled", 1.0)
            .expect("enabled"));
        assert_eq!(
            stage
                .read_field_int64("/Scene/Child", "count", 1.0)
                .expect("count"),
            -7
        );
        assert_eq!(
            stage
                .read_field_int64("/Scene/Child", "mass", 1.0)
                .expect("mass int"),
            2
        );
        assert_eq!(
            stage
                .read_field_string("/Scene/Child", "label", 1.0)
                .expect("label"),
            "hello"
        );
        assert_eq!(
            stage
                .read_field_string("/Scene/Child", "kind", 1.0)
                .expect("kind string"),
            "component"
        );

        let (x, y, z) = stage
            .read_field_vec3d("/Scene/Child", "extent", 1.0)
            .expect("extent");
        assert!((x - 1.0).abs() < 1e-9 && (y - 2.0).abs() < 1e-9 && (z - 3.0).abs() < 1e-9);

        let (x, y, z) = stage
            .read_field_vec3f("/Scene/Child", "displayColor", 1.0)
            .expect("displayColor");
        assert!((x - 0.25).abs() < 1e-5 && (y - 0.5).abs() < 1e-5 && (z - 0.75).abs() < 1e-5);

        let (x, y, z) = stage
            .read_field_vec3f("/Scene/Child", "extent", 1.0)
            .expect("extent vec3f");
        assert!((x - 1.0).abs() < 1e-5 && (y - 2.0).abs() < 1e-5 && (z - 3.0).abs() < 1e-5);

        let m = stage
            .read_field_matrix4d("/Scene/Child", "xf", 1.0)
            .expect("xf");
        assert_eq!(m[0], 1.0);
        assert_eq!(m[5], 1.0);
        assert_eq!(m[10], 1.0);
        assert_eq!(m[15], 1.0);

        let (r, i, j, k) = stage
            .read_field_quatd("/Scene/Child", "qd", 1.0)
            .expect("qd");
        assert!((r - 1.0).abs() < 1e-9 && i.abs() < 1e-9 && j.abs() < 1e-9 && k.abs() < 1e-9);

        let (r, i, j, k) = stage
            .read_field_quatf("/Scene/Child", "qf", 1.0)
            .expect("qf");
        assert!(
            (r - 0.70710677).abs() < 1e-5
                && i.abs() < 1e-5
                && j.abs() < 1e-5
                && (k - 0.70710677).abs() < 1e-5
        );

        let (r, i, j, k) = stage
            .read_field_quatf("/Scene/Child", "qd", 1.0)
            .expect("qd narrowed");
        assert!((r - 1.0).abs() < 1e-5 && i.abs() < 1e-5 && j.abs() < 1e-5 && k.abs() < 1e-5);

        assert_eq!(
            stage
                .read_field_token("/Scene/Child", "kind", 1.0)
                .expect("kind token"),
            "component"
        );
        assert_eq!(
            stage
                .read_field_token_array("/Scene/Child", "tags", 1.0)
                .expect("tags"),
            vec!["a".to_string(), "b".to_string()]
        );

        assert!(stage
            .read_field_double("/Scene/Child", "missingAttr", 1.0)
            .is_err());
        assert!(stage
            .read_field_double("/Scene/Missing", "mass", 1.0)
            .is_err());
        assert!(stage.read_field_quatd("/Scene/Child", "qf", 1.0).is_err());
        assert!(stage
            .read_field_token("/Scene/Child", "label", 1.0)
            .is_err());
        assert!(stage
            .read_field_token_array("/Scene/Child", "kind", 1.0)
            .is_err());

        assert_eq!(
            stage
                .list_field_sample_times("/Scene/Child", "mass")
                .expect("mass times"),
            vec![2.0]
        );
        assert!(stage
            .has_field_opinion("/Scene/Child", "mass")
            .expect("mass opinion"));
        assert!(!stage
            .has_field_opinion("/Scene/Child", "missingAttr")
            .expect("missing opinion"));
        assert_eq!(
            stage
                .composed_prim_custom_data_int64("/Scene/Child", "tag")
                .expect("tag customData"),
            99
        );
        assert!(stage
            .prim_custom_data_key_in_any_layer("/Scene/Child", "tag")
            .expect("tag in layer"));
        assert_eq!(
            stage
                .list_composed_prim_custom_data_keys("/Scene/Child")
                .expect("customData keys"),
            vec!["tag".to_string()]
        );
        assert!(stage
            .has_prim_inherits("/Scene/ArcHost")
            .expect("ArcHost inherits"));
        assert_eq!(
            stage
                .list_prim_inherits("/Scene/ArcHost")
                .expect("inherit list"),
            vec!["/Scene/Child".to_string()]
        );
        assert!(!stage
            .has_prim_inherits("/Scene/Child")
            .expect("Child no inherits"));
    }

    #[test]
    fn read_field_missing_attribute_returns_err() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        double x = 1.0
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_miss")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage.read_field_double("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_float("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_vec3d("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_vec3f("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_quatd("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_quatf("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_int64("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_string("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_bool("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_matrix4d("/W/C", "no_such", 1.0).is_err());
        assert!(stage.read_field_token("/W/C", "no_such", 1.0).is_err());
        assert!(stage
            .read_field_token_array("/W/C", "no_such", 1.0)
            .is_err());
    }

    #[test]
    fn read_bool_int64_string_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        bool flag = true
        int n = 42
        string label = "hi"
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_bis")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage
            .read_field_bool("/W/C", "flag", 1.0)
            .expect(last_error_message()));
        assert_eq!(
            stage
                .read_field_int64("/W/C", "n", 1.0)
                .expect(last_error_message()),
            42
        );
        assert_eq!(
            stage
                .read_field_string("/W/C", "label", 1.0)
                .expect(last_error_message()),
            "hi"
        );
    }

    #[test]
    fn read_float_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        float r = 2.5
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_float")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        let f = stage
            .read_field_float("/W/C", "r", 1.0)
            .expect(last_error_message());
        assert!((f - 2.5f32).abs() < 1e-5);
    }

    #[test]
    fn read_vec3d_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        double3 extent = (1.5, 2.5, 3.5)
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_vec3d")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        let (x, y, z) = stage
            .read_field_vec3d("/W/C", "extent", 1.0)
            .expect(last_error_message());
        assert!((x - 1.5).abs() < 1e-9);
        assert!((y - 2.5).abs() < 1e-9);
        assert!((z - 3.5).abs() < 1e-9);
    }

    #[test]
    fn read_vec3f_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "C"
    {
        normal3f n = (0.25, 0.5, 0.75)
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_vec3f")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        let (x, y, z) = stage
            .read_field_vec3f("/W/C", "n", 1.0)
            .expect(last_error_message());
        assert!((x - 0.25f32).abs() < 1e-5);
        assert!((y - 0.5f32).abs() < 1e-5);
        assert!((z - 0.75f32).abs() < 1e-5);
    }

    #[test]
    fn read_matrix4d_quat_token_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "W"
{
    def "P"
    {
        matrix4d m = ((1,0,0,0), (0,1,0,0), (0,0,1,0), (0,0,0,1))
        quatd qd = (1, 0, 0, 0)
        quatf qf = (0.70710677, 0, 0, 0.70710677)
        token kind = component
        token[] tags = [@a@, @b@]
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_gfreads")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        let m = stage
            .read_field_matrix4d("/W/P", "m", 1.0)
            .expect(last_error_message());
        for i in 0..16 {
            let want = if i == 0 || i == 5 || i == 10 || i == 15 {
                1.0
            } else {
                0.0
            };
            assert!((m[i] - want).abs() < 1e-9, "m[{i}]={}", m[i]);
        }
        let (qr, qi, qj, qk) = stage
            .read_field_quatd("/W/P", "qd", 1.0)
            .expect(last_error_message());
        assert!((qr - 1.0).abs() < 1e-9 && qi.abs() < 1e-9 && qj.abs() < 1e-9 && qk.abs() < 1e-9);
        let (fr, fi, fj, fk) = stage
            .read_field_quatf("/W/P", "qf", 1.0)
            .expect(last_error_message());
        assert!((fr - 0.70710677f32).abs() < 1e-5);
        assert!(fi.abs() < 1e-5 && fj.abs() < 1e-5);
        assert!((fk - 0.70710677f32).abs() < 1e-5);
        let tok = stage
            .read_field_token("/W/P", "kind", 1.0)
            .expect(last_error_message());
        assert_eq!(tok, "component");
        let tags = stage
            .read_field_token_array("/W/P", "tags", 1.0)
            .expect(last_error_message());
        assert_eq!(tags, vec!["a".to_string(), "b".to_string()]);
    }

    #[test]
    fn composed_relocates() {
        const USDA: &str = r#"#usda 1.0
(
    relocates = {
        </Src>: </Dst>,
    }
)
def Xform "Src"
(
)
{
}
def Xform "Dst"
(
)
{
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_reloc")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage.relocate_source_in_any_layer("/Src").unwrap());
        assert_eq!(
            stage.composed_relocate_target("/Src").unwrap(),
            Some("/Dst".to_string())
        );
        let pairs = stage.list_composed_relocate_pairs().unwrap();
        assert_eq!(pairs, vec![("/Src".to_string(), "/Dst".to_string())]);
        assert!(!stage.relocate_source_in_any_layer("/Nope").unwrap());
    }

    #[test]
    fn composed_prefix_substitutions() {
        const USDA: &str = r#"#usda 1.0
(
    prefixSubstitutions = {
        "/Models": "/ModelsV2",
    }
)
def Xform "Root"
(
)
{
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_psub")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage
            .prefix_substitution_key_in_any_layer("/Models")
            .unwrap());
        assert_eq!(
            stage.composed_prefix_substitution("/Models").unwrap(),
            Some("/ModelsV2".to_string())
        );
        let pairs = stage.list_composed_prefix_substitution_pairs().unwrap();
        assert_eq!(
            pairs,
            vec![("/Models".to_string(), "/ModelsV2".to_string())]
        );
        assert!(!stage.prefix_substitution_key_in_any_layer("/Nope").unwrap());
        assert_eq!(stage.composed_prefix_substitution("/Nope").unwrap(), None);
    }

    #[test]
    fn composed_custom_layer_data() {
        const USDA: &str = r#"#usda 1.0
(
    customLayerData = {
        string layerTag = "hello",
        string layerBuild = "2025",
    }
)
def "R"
(
)
{
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_cld")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage
            .custom_layer_data_key_in_any_layer("layerTag")
            .unwrap());
        assert_eq!(
            stage.composed_custom_layer_data("layerTag").unwrap(),
            Some("hello".to_string())
        );
        let keys = stage.list_composed_custom_layer_data_keys().unwrap();
        assert_eq!(keys, vec!["layerBuild".to_string(), "layerTag".to_string()]);
        assert!(!stage.custom_layer_data_key_in_any_layer("nope").unwrap());
        assert_eq!(stage.composed_custom_layer_data("nope").unwrap(), None);
    }

    #[test]
    fn composed_prim_variant() {
        const USDA: &str = r#"#usda 1.0
(
)
def Xform "Root"
(
    variantSelection = {
        string modelVariant = "HiPoly",
    }
    variantSets = {
        modelVariant = {
            "HiPoly" = {},
            LoPoly = {},
        }
    }
)
{
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_var")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert!(stage
            .prim_variant_selection_set_in_any_layer("/Root", "modelVariant")
            .unwrap());
        assert_eq!(
            stage
                .composed_prim_variant_selection("/Root", "modelVariant")
                .unwrap(),
            Some("HiPoly".to_string())
        );
        assert_eq!(
            stage
                .list_composed_prim_variant_selection_sets("/Root")
                .unwrap(),
            vec!["modelVariant".to_string()]
        );
        assert!(stage
            .prim_variant_set_declared_in_any_layer("/Root", "modelVariant")
            .unwrap());
        assert_eq!(
            stage.list_composed_prim_variant_set_names("/Root").unwrap(),
            vec!["modelVariant".to_string()]
        );
        assert_eq!(
            stage
                .list_composed_prim_variant_names("/Root", "modelVariant")
                .unwrap(),
            vec!["HiPoly".to_string(), "LoPoly".to_string()]
        );
        assert_eq!(
            stage
                .composed_prim_variant_selection("/Root", "missing")
                .unwrap(),
            None
        );
        assert_eq!(
            stage.list_composed_prim_variant_names("/Root", "missing"),
            Err(ERR_NOT_FOUND)
        );
    }

    #[test]
    fn resolve_prim_specifier_kind_smoke() {
        const USDA: &str = r#"#usda 1.0
(
)
class Xform "P"
(
)
{
}
over Xform "O"
(
)
{
}
def Xform "Q"
(
)
{
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_spec")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert_eq!(
            stage.resolve_prim_specifier_kind("/P").unwrap(),
            PrimSpecifierKind::Class
        );
        assert_eq!(
            stage.resolve_prim_specifier_kind("/O").unwrap(),
            PrimSpecifierKind::Over
        );
        assert_eq!(
            stage.resolve_prim_specifier_kind("/Q").unwrap(),
            PrimSpecifierKind::Default
        );
        assert!(stage.resolve_prim_specifier_kind("not_a_path").is_err());
    }

    #[test]
    fn composed_prim_kind_active_from_arcs() {
        let path = fixture_path("parity_kind_active_refs.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open kind/active fixture");
        assert!(stage.resolve_has_prim_kind("/World/RefHost").unwrap());
        assert_eq!(
            stage.resolve_prim_kind("/World/RefHost").unwrap(),
            Some("component".to_string())
        );
        assert!(stage
            .resolve_has_prim_active_opinion("/World/RefHost")
            .unwrap());
        assert!(!stage.resolve_prim_active("/World/RefHost").unwrap());
        assert_eq!(
            stage.resolve_prim_kind("/World/PayloadHost").unwrap(),
            Some("group".to_string())
        );
        assert!(stage.resolve_prim_active("/World/InheritHost").unwrap());
        assert!(!stage
            .resolve_has_prim_active_opinion("/World/InheritHost")
            .unwrap());
    }

    #[test]
    fn layer_hints_smoke() {
        const USDA: &str = r#"#usda 1.0
(
    startTimeCode = 0
    endTimeCode = 100
    timeCodesPerSecond = 30
    framesPerSecond = 30
    framePrecision = 2
    metersPerUnit = 0.01
    upAxis = "Z"
    primOrder = [</Root/A>, </Root>]
)
def Xform "Root"
{
    def "A"
    {
    }
}
"#;
        let mut layer = Layer::new_anonymous(Some("rust_hints")).expect("layer");
        assert_eq!(layer.load_usda(USDA), 0, "{}", last_error_message());
        let stage = Stage::attach_root_layer(&layer).expect("stage");
        assert_eq!(stage.start_time_code().unwrap(), Some(0.0));
        assert_eq!(stage.end_time_code().unwrap(), Some(100.0));
        assert_eq!(stage.time_codes_per_second().unwrap(), Some(30.0));
        assert_eq!(stage.frames_per_second().unwrap(), Some(30.0));
        assert_eq!(stage.frame_precision().unwrap(), Some(2));
        assert_eq!(stage.meters_per_unit().unwrap(), Some(0.01));
        assert_eq!(stage.up_axis().unwrap(), Some("Z".to_string()));
        assert_eq!(
            stage.prim_order_paths().unwrap(),
            vec!["/Root/A".to_string(), "/Root".to_string()]
        );
    }

    #[test]
    fn usd_geom_engine_subset_parity_imageable() {
        let path = fixture_path("parity_imageable.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), 2).expect("open parity_imageable");
        let l2w = stage
            .compute_local_to_world_transform_matrix4d("/World/Cube", 1.0)
            .expect("l2w");
        assert!((l2w[12] - 1.0).abs() < 1e-9);
        assert!((l2w[13] - 2.0).abs() < 1e-9);
        assert!((l2w[14] - 3.0).abs() < 1e-9);
        assert!((l2w[15] - 1.0).abs() < 1e-9);

        assert!(!stage
            .compute_imageable_visibility("/World/Cube", 1.0)
            .expect("visibility"));
        assert_eq!(
            stage
                .compute_imageable_purpose("/World/Cube", 1.0)
                .expect("purpose"),
            "render"
        );

        let (min_x, min_y, min_z, max_x, max_y, max_z) = stage
            .compute_boundable_world_bounds("/World/Cube", 1.0)
            .expect("world bounds");
        assert!(
            (min_x - 0.0).abs() < 1e-9 && (min_y - 1.0).abs() < 1e-9 && (min_z - 2.0).abs() < 1e-9
        );
        assert!(
            (max_x - 2.0).abs() < 1e-9 && (max_y - 3.0).abs() < 1e-9 && (max_z - 4.0).abs() < 1e-9
        );

        // Xform prims without local bounds aggregate descendant world bounds.
        let (w_min_x, w_min_y, w_min_z, w_max_x, w_max_y, w_max_z) = stage
            .compute_boundable_world_bounds("/World", 1.0)
            .expect("aggregated world bounds");
        assert!(
            (w_min_x - 0.0).abs() < 1e-9
                && (w_min_y - 1.0).abs() < 1e-9
                && (w_min_z - 2.0).abs() < 1e-9
        );
        assert!(
            (w_max_x - 2.0).abs() < 1e-9
                && (w_max_y - 3.0).abs() < 1e-9
                && (w_max_z - 4.0).abs() < 1e-9
        );
    }

    #[test]
    fn usdutils_spatial_grounding_context_binding() {
        let path = fixture_path("parity_spatial_grounding.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), 2).expect("open spatial fixture");
        let records = stage
            .build_spatial_grounding_context(1.0)
            .expect("spatial context");
        assert_eq!(records.len(), 5);

        let cup = records
            .iter()
            .find(|r| r.path == "/World/Kitchen/CupBlue")
            .expect("cup record");
        assert_eq!(cup.name, "CupBlue");
        assert_eq!(cup.parent_path, "/World/Kitchen");
        assert_eq!(cup.sibling_names.len(), 2);
        assert!(cup.sibling_names.contains(&"PlateGreen".to_string()));
        assert!(cup.sibling_names.contains(&"Stove".to_string()));
        assert_eq!(cup.semantic_label_sets.len(), 2);
        assert_eq!(cup.semantic_label_sets[0].name, "engine");
        assert_eq!(
            cup.semantic_label_sets[0].labels,
            vec!["pickup".to_string(), "container".to_string()]
        );
        assert_eq!(cup.semantic_label_sets[1].name, "somaHome");
        assert_eq!(
            cup.semantic_label_sets[1].labels,
            vec!["Crockery".to_string(), "DesignedContainer".to_string()]
        );
        assert_eq!(cup.world_position, [6.0, 2.0, 3.0]);
        assert!(cup.has_world_bound);
        assert_eq!(cup.world_bound_dimensions, [0.5, 1.5, 0.25]);
        assert!((cup.mass_kg.expect("mass") - 0.35).abs() < 1e-6);

        let kitchen = records
            .iter()
            .find(|r| r.path == "/World/Kitchen")
            .expect("kitchen record");
        assert_eq!(kitchen.parent_path, "/World");
        assert!(kitchen.sibling_names.is_empty());
        assert!(kitchen.semantic_label_sets.is_empty());
        assert_eq!(kitchen.world_position, [10.0, 0.0, 0.0]);
        // Xform prims without local bounds aggregate descendant world bounds.
        assert!(kitchen.has_world_bound);
        assert_eq!(kitchen.world_bound_dimensions, [9.25, 4.25, 7.5]);
        assert_eq!(kitchen.mass_kg, None);
    }

    #[test]
    fn usd_semantics_labels_binding() {
        let path = fixture_path("parity_semantics_labels.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), 2).expect("open semantics fixture");
        let sets = stage
            .list_semantic_label_sets("/World/Kitchen/CupBlue")
            .expect("label sets");
        assert_eq!(sets, vec!["engine".to_string(), "somaHome".to_string()]);
        assert_eq!(
            stage
                .read_semantic_labels("/World/Kitchen/CupBlue", "somaHome")
                .expect("cup labels"),
            vec!["Crockery".to_string(), "DesignedContainer".to_string()]
        );
        assert_eq!(
            stage
                .read_semantic_labels("/World/Kitchen/Stove", "somaHome")
                .expect("stove labels"),
            vec!["Appliance".to_string()]
        );
        assert!(stage
            .read_semantic_labels("/World/Kitchen/CupBlue", "missing")
            .expect("missing labels")
            .is_empty());
        let report = stage
            .assess_engine_runtime_support()
            .expect("runtime report");
        assert_eq!(report.uses_semantic_labels, 1);
        assert_eq!(report.recommended_mode, 1);
    }

    #[test]
    fn usd_shade_preview_surface_bindings() {
        let preview = fixture_path("parity_shade_preview.usda");
        let stage =
            Stage::open_from_root_file(&preview.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open preview fixture");
        let shader_path = stage
            .read_material_surface_shader_path("/World/Looks/Material")
            .expect("surface shader");
        assert_eq!(shader_path, "/World/Looks/Material/PreviewSurface");
        let rgb = stage
            .read_preview_surface_diffuse_color(&shader_path, 1.0)
            .expect("diffuse color");
        assert!((rgb[0] - 0.8).abs() < 1e-5);
        assert!((rgb[1] - 0.2).abs() < 1e-5);
        assert!((rgb[2] - 0.1).abs() < 1e-5);
        assert!(
            (stage
                .read_preview_surface_metallic(&shader_path, 1.0)
                .unwrap()
                - 0.5)
                .abs()
                < 1e-5
        );
        assert!(
            (stage
                .read_preview_surface_roughness(&shader_path, 1.0)
                .unwrap()
                - 0.3)
                .abs()
                < 1e-5
        );
        assert!(
            (stage
                .read_preview_surface_opacity(&shader_path, 1.0)
                .unwrap()
                - 1.0)
                .abs()
                < 1e-5
        );

        let textured = fixture_path("parity_shade_texture.usda");
        let texture_stage =
            Stage::open_from_root_file(&textured.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open texture fixture");
        let shader_path = texture_stage
            .read_material_surface_shader_path("/World/Looks/Material")
            .expect("texture surface shader");
        assert_eq!(
            texture_stage
                .read_preview_surface_diffuse_texture_asset_path(&shader_path, 1.0)
                .expect("diffuse texture"),
            "textures/albedo.png"
        );

        let pbr = fixture_path("parity_shade_pbr_textures.usda");
        let pbr_stage =
            Stage::open_from_root_file(&pbr.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open pbr fixture");
        let pbr_shader = "/World/Looks/Material/PreviewSurface";
        let emissive = pbr_stage
            .read_preview_surface_emissive_color(pbr_shader, 1.0)
            .expect("emissive color");
        assert!((emissive[0] - 0.1).abs() < 1e-5);
        assert_eq!(
            pbr_stage
                .read_preview_surface_normal_texture_asset_path(pbr_shader, 1.0)
                .expect("normal texture"),
            "textures/normal.png"
        );
        assert_eq!(
            pbr_stage
                .read_preview_surface_occlusion_texture_asset_path(pbr_shader, 1.0)
                .expect("occlusion texture"),
            "textures/ao.png"
        );
        assert_eq!(
            pbr_stage
                .read_preview_surface_metallic_texture_asset_path(pbr_shader, 1.0)
                .expect("metallic texture"),
            "textures/metallic.png"
        );
        assert_eq!(
            pbr_stage
                .read_preview_surface_roughness_texture_asset_path(pbr_shader, 1.0)
                .expect("roughness texture"),
            "textures/roughness.png"
        );
    }

    #[test]
    fn usd_lux_distant_light_binding() {
        let path = fixture_path("parity_lux_distant.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open lux fixture");
        let sample = stage
            .read_lux_distant_light_sample("/World/Sun", 1.0)
            .expect("distant light sample");
        assert!((sample.intensity - 1200.0).abs() < 1e-5);
        assert!((sample.color[0] - 1.0).abs() < 1e-5);
        assert!((sample.color[1] - 0.95).abs() < 1e-5);
        assert!((sample.color[2] - 0.8).abs() < 1e-5);
        assert!((sample.angle - 0.53).abs() < 1e-5);
    }

    #[test]
    fn usd_lux_additional_light_bindings() {
        let path = fixture_path("parity_lux_sphere.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open sphere fixture");
        let sphere = stage
            .read_lux_sphere_light_sample("/World/Bulb", 1.0)
            .expect("sphere sample");
        assert!((sphere.intensity - 500.0).abs() < 1e-5);
        assert!((sphere.color[1] - 0.9).abs() < 1e-5);
        assert!((sphere.radius - 0.25).abs() < 1e-5);

        let path = fixture_path("parity_lux_rect.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open rect fixture");
        let rect = stage
            .read_lux_rect_light_sample("/World/Panel", 1.0)
            .expect("rect sample");
        assert!((rect.intensity - 1200.0).abs() < 1e-5);
        assert!((rect.color[0] - 0.95).abs() < 1e-5);
        assert!((rect.width - 2.0).abs() < 1e-5);
        assert!((rect.height - 1.0).abs() < 1e-5);

        let path = fixture_path("parity_lux_disk.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open disk fixture");
        let disk = stage
            .read_lux_disk_light_sample("/World/Softbox", 1.0)
            .expect("disk sample");
        assert!((disk.intensity - 800.0).abs() < 1e-5);
        assert!((disk.radius - 0.75).abs() < 1e-5);

        let path = fixture_path("parity_lux_cylinder.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open cylinder fixture");
        let cylinder = stage
            .read_lux_cylinder_light_sample("/World/Tube", 1.0)
            .expect("cylinder sample");
        assert!((cylinder.length - 2.5).abs() < 1e-5);
        assert!((cylinder.radius - 0.05).abs() < 1e-5);

        let path = fixture_path("parity_lux_dome.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open dome fixture");
        let dome = stage
            .read_lux_dome_light_sample("/World/Sky", 1.0)
            .expect("dome sample");
        assert!((dome.intensity - 1.0).abs() < 1e-5);
        assert_eq!(dome.texture_file_asset_path, "textures/sky.hdr");
        assert_eq!(dome.texture_format, "latlong");
    }

    #[test]
    fn usd_vol_openvdb_asset_binding() {
        let path = fixture_path("parity_vol_openvdb.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open vol fixture");
        let info = stage
            .read_openvdb_asset_info("/World/Smoke", 1.0)
            .expect("OpenVDBAsset info");
        assert_eq!(info.file_path, "volumes/smoke.vdb");
        assert_eq!(info.field_name, "density");
    }

    #[test]
    fn usd_physics_scene_binding() {
        let path = fixture_path("parity_physics_scene.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open physics fixture");
        let sample = stage
            .read_physics_scene_sample("/World/Physics", 1.0)
            .expect("PhysicsScene sample");
        assert!((sample.gravity_direction[0] - 0.0).abs() < 1e-5);
        assert!((sample.gravity_direction[1] - 0.0).abs() < 1e-5);
        assert!((sample.gravity_direction[2] + 1.0).abs() < 1e-5);
        assert!((sample.gravity_magnitude - 981.0).abs() < 1e-5);
    }

    #[test]
    fn usd_physics_rigid_body_binding() {
        let path = fixture_path("parity_physics_rigid_body.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open rigid-body fixture");
        let sample = stage
            .read_physics_rigid_body_sample("/World/Body", 1.0)
            .expect("RigidBodyAPI sample");
        assert!((sample.mass - 2.5).abs() < 1e-5);
        assert!(!sample.has_kinematic_enabled);
        assert!(!sample.kinematic_enabled);

        let kin_path = fixture_path("parity_physics_rigid_body_kinematic.usda");
        let kin_stage =
            Stage::open_from_root_file(&kin_path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open kinematic rigid-body fixture");
        let sample = kin_stage
            .read_physics_rigid_body_sample("/World/Body", 1.0)
            .expect("kinematic RigidBodyAPI sample");
        assert!((sample.mass - 1.0).abs() < 1e-5);
        assert!(sample.has_kinematic_enabled);
        assert!(sample.kinematic_enabled);
    }

    #[test]
    fn usd_physics_collision_binding() {
        for fixture in [
            "parity_physics_collision.usda",
            "parity_physics_collision_inherit.usda",
        ] {
            let path = fixture_path(fixture);
            let stage =
                Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                    .expect("open collision fixture");
            let sample = stage
                .read_physics_collision_sample("/World/Collider", 1.0)
                .expect("CollisionAPI sample");
            assert!(!sample.collision_enabled);
        }
    }

    #[test]
    fn usd_physics_mass_binding() {
        let path = fixture_path("parity_physics_mass.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open mass fixture");
        let sample = stage
            .read_physics_mass_sample("/World/Prop", 1.0)
            .expect("PhysicsMassAPI sample");
        assert!((sample.density - 2.0).abs() < 1e-5);
        assert!((sample.center_of_mass[0] - 0.0).abs() < 1e-5);
        assert!((sample.center_of_mass[1] - 0.5).abs() < 1e-5);
        assert!((sample.center_of_mass[2] - 0.0).abs() < 1e-5);
    }

    #[test]
    fn usd_physics_fixed_joint_binding() {
        let path = fixture_path("parity_physics_fixed_joint.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), root_sublayers::DEPTH_FIRST)
                .expect("open fixed-joint fixture");
        let sample = stage
            .read_physics_fixed_joint_sample("/World/Anchor", 1.0)
            .expect("PhysicsFixedJoint sample");
        assert_eq!(sample.body0_path, "/World/BodyA");
        assert_eq!(sample.body1_path, "/World/BodyB");
        assert!(sample.joint_enabled);
    }

    #[test]
    fn skel_cross_language_contract() {
        let path = fixture_path("parity_skel_skinning.usda");
        let stage =
            Stage::open_from_root_file(&path.to_string_lossy(), 2).expect("open skel fixture");
        let names = stage
            .read_skel_joint_names("/World/SkelCharacter/Skeleton")
            .expect("joint names");
        assert_eq!(names, vec!["Root".to_string(), "Root/Hip".to_string()]);

        let report = stage
            .assess_engine_runtime_support()
            .expect("runtime report");
        assert_eq!(report.uses_skel_bound_meshes, 1);
        assert_eq!(report.uses_skel_animation, 1);

        let deformed = stage
            .deform_points_with_skeleton(
                "/World/SkelCharacter/Skeleton",
                "/World/SkelCharacter/Anim",
                1.0,
                &[[0.0, 1.0, 0.0]],
                &[1],
                &[1.0],
                1,
            )
            .expect("deform");
        assert_eq!(deformed.len(), 1);
        assert!(deformed[0][1] > 1.0);

        let mut world = [[0.0f64; 16]; 2];
        let mut bind = [[0.0f64; 16]; 2];
        for m in &mut world {
            m[0] = 1.0;
            m[5] = 1.0;
            m[10] = 1.0;
            m[15] = 1.0;
        }
        for m in &mut bind {
            m[0] = 1.0;
            m[5] = 1.0;
            m[10] = 1.0;
            m[15] = 1.0;
        }
        world[1][13] = 2.0;
        bind[1][13] = 1.0;
        let palette = compute_skinning_matrices(&world, &bind).expect("palette");
        assert!((palette[1][13] - 3.0).abs() < 1e-9);
    }
}

/// Build joint skinning palette: `palette[i] = joint_world[i] * inverse_bind[i]` (row-major).
pub fn compute_skinning_matrices(
    joint_world: &[[f64; 16]],
    inverse_bind: &[[f64; 16]],
) -> Result<Vec<[f64; 16]>, i32> {
    if joint_world.is_empty() || joint_world.len() != inverse_bind.len() {
        return Err(1);
    }
    let n = joint_world.len();
    let mut world_flat = vec![0.0f64; n * 16];
    let mut bind_flat = vec![0.0f64; n * 16];
    let mut out_flat = vec![0.0f64; n * 16];
    for (i, m) in joint_world.iter().enumerate() {
        world_flat[i * 16..(i + 1) * 16].copy_from_slice(m);
    }
    for (i, m) in inverse_bind.iter().enumerate() {
        bind_flat[i * 16..(i + 1) * 16].copy_from_slice(m);
    }
    let rc = unsafe {
        freeusd_usdskel_compute_skinning_matrices(
            n,
            world_flat.as_ptr(),
            bind_flat.as_ptr(),
            out_flat.as_mut_ptr(),
        )
    };
    if rc != 0 {
        return Err(rc as i32);
    }
    let mut palette = Vec::with_capacity(n);
    for i in 0..n {
        let mut m = [0.0f64; 16];
        m.copy_from_slice(&out_flat[i * 16..(i + 1) * 16]);
        palette.push(m);
    }
    Ok(palette)
}

/* SPDX-License-Identifier: MIT */
/* Cross-language contract for the composition engine, C side: the JSON snapshot of each
 * fixture matches tests/fixtures/compose/<name>.expected.json byte for byte, also after a
 * USDA -> USDC -> USDA round trip of the root layer. Python, Go and Rust check the same files. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freeusd/c/freeusd.h"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

static int g_fail = 0;

static char* read_file(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char* s = (char*)malloc((size_t)n + 1);
  if (s && fread(s, 1, (size_t)n, f) != (size_t)n) {
    free(s);
    s = NULL;
  }
  if (s) s[n] = 0;
  fclose(f);
  return s;
}

static void check_json(const char* name, unsigned flags) {
  char root[1024], expected_path[1024];
  snprintf(root, sizeof root, "%s/compose/%s_root.usda", FREEUSD_TEST_FIXTURES_DIR, name);
  snprintf(expected_path, sizeof expected_path, "%s/compose/%s_root.expected.json", FREEUSD_TEST_FIXTURES_DIR, name);
  char* expected = read_file(expected_path);
  FreeusdComposedStage* stage = freeusd_composed_stage_open_utf8(root, 1);
  if (!expected || !stage) {
    fprintf(stderr, "FAIL %s: open (%s)\n", name, freeusd_last_error_message());
    g_fail = 1;
  } else {
    char* json = flags ? freeusd_composed_stage_to_json_ex_utf8(stage, flags) : freeusd_composed_stage_to_json_utf8(stage);
    if (!json || strcmp(json, expected) != 0) {
      fprintf(stderr, "FAIL %s: snapshot differs from expected\n", name);
      g_fail = 1;
    }
    freeusd_string_free(json);
    if (freeusd_composed_stage_error_count(stage) != 0) {
      fprintf(stderr, "FAIL %s: unexpected composition errors\n", name);
      g_fail = 1;
    }
  }
  freeusd_composed_stage_free(stage);
  free(expected);
}

int main(void) {
  check_json("arcs", 0);
  check_json("relocate", 0);
  check_json("specifier", 0);
  check_json("order", 0);
  check_json("schema", FREEUSD_COMPOSE_JSON_SCHEMA);

  char root[1024];
  snprintf(root, sizeof root, "%s/compose/arcs_root.usda", FREEUSD_TEST_FIXTURES_DIR);
  FreeusdComposedStage* stage = freeusd_composed_stage_open_utf8(root, 1);
  if (!stage) return 1;
  if (freeusd_composed_stage_specifier(stage, "/Base") != 2 || freeusd_composed_stage_specifier(stage, "/World") != 0 ||
      freeusd_composed_stage_specifier(stage, "/Nope") != -1) {
    fprintf(stderr, "FAIL specifier\n");
    g_fail = 1;
  }
  char* v = freeusd_composed_stage_value_at_time_json_utf8(stage, "/World.fromSub", 20.0);
  if (!v || strcmp(v, "5") != 0) {
    fprintf(stderr, "FAIL value at time: %s\n", v ? v : "(null)");
    g_fail = 1;
  }
  freeusd_string_free(v);
  char** paths = NULL;
  size_t count = 0;
  if (freeusd_composed_stage_prim_paths_utf8(stage, &paths, &count) != FREEUSD_OK || count < 5 ||
      strcmp(paths[0], "/World") != 0) {
    fprintf(stderr, "FAIL prim paths\n");
    g_fail = 1;
  }
  freeusd_path_list_free(paths, count);
  freeusd_composed_stage_free(stage);

  if (freeusd_layer_convert_file_utf8(root, "c_compose_contract_tmp.txt") != FREEUSD_ERR_INVALID_ARGUMENT) {
    fprintf(stderr, "FAIL convert: bad extension accepted\n");
    g_fail = 1;
  }
  if (freeusd_layer_convert_file_utf8(root, "c_compose_contract_tmp.usdc") != FREEUSD_OK ||
      freeusd_layer_convert_file_utf8("c_compose_contract_tmp.usdc", "c_compose_contract_tmp.usda") != FREEUSD_OK) {
    fprintf(stderr, "FAIL convert: %s\n", freeusd_last_error_message());
    g_fail = 1;
  }
  remove("c_compose_contract_tmp.usdc");
  remove("c_compose_contract_tmp.usda");
  /* Schema registry and schema-aware queries. */
  snprintf(root, sizeof root, "%s/compose/schema_root.usda", FREEUSD_TEST_FIXTURES_DIR);
  stage = freeusd_composed_stage_open_utf8(root, 1);
  if (!stage) return 1;
  if (freeusd_composed_stage_is_a(stage, "/World/Ground", "Gprim") != 1 ||
      freeusd_composed_stage_is_a(stage, "/World/Group", "Xformable") != 0 ||
      freeusd_composed_stage_is_a(stage, "/Nope", "Typed") != -1 ||
      freeusd_composed_stage_has_api(stage, "/World/Ground", "CollectionAPI:lights") != 1 ||
      freeusd_composed_stage_has_api(stage, "/World/Ball", "MaterialBindingAPI") != 0) {
    fprintf(stderr, "FAIL is_a / has_api\n");
    g_fail = 1;
  }
  v = freeusd_composed_stage_value_or_fallback_json_utf8(stage, "/World/Ground.orientation", 0.0);
  if (!v || strcmp(v, "\"rightHanded\"") != 0) {
    fprintf(stderr, "FAIL fallback: %s\n", v ? v : "(null)");
    g_fail = 1;
  }
  freeusd_string_free(v);
  freeusd_composed_stage_free(stage);
  /* Collections and path expressions. */
  snprintf(root, sizeof root, "%s/compose/collection_root.usda", FREEUSD_TEST_FIXTURES_DIR);
  stage = freeusd_composed_stage_open_utf8(root, 1);
  if (!stage) return 1;
  v = freeusd_composed_stage_collection_paths_json_utf8(stage, "/World.collection:lights");
  if (!v || strcmp(v, "[\"/World/Lights\",\"/World/Lights/Key\"]") != 0) {
    fprintf(stderr, "FAIL collection paths: %s\n", v ? v : "(null)");
    g_fail = 1;
  }
  freeusd_string_free(v);
  if (freeusd_composed_stage_collection_includes(stage, "/World.collection:lights", "/World/Lights/Key") != 1 ||
      freeusd_composed_stage_collection_includes(stage, "/World.collection:lights", "/World/Lights/Off") != 0) {
    fprintf(stderr, "FAIL collection includes\n");
    g_fail = 1;
  }
  v = freeusd_composed_stage_match_path_expression_json_utf8(stage, "//{isa:Gprim}", NULL, 0);
  if (!v || strcmp(v, "[\"/World/Set/Floor\"]") != 0) {
    fprintf(stderr, "FAIL match: %s\n", v ? v : "(null)");
    g_fail = 1;
  }
  freeusd_string_free(v);
  if (freeusd_composed_stage_match_path_expression_json_utf8(stage, "/A &", NULL, 0) != NULL) {
    fprintf(stderr, "FAIL match syntax error\n");
    g_fail = 1;
  }
  freeusd_composed_stage_free(stage);
  char* reg = freeusd_schema_registry_json_utf8();
  if (!reg || strcmp(freeusd_schema_registry_version(), "26.11") != 0 || !strstr(reg, "\"name\":\"Mesh\"")) {
    fprintf(stderr, "FAIL registry json\n");
    g_fail = 1;
  }
  freeusd_string_free(reg);

  /* Package-relative paths and saving layers as .usdc. */
  {
    char* j = freeusd_ar_join_package_relative_path_utf8("a.usdz[b.usdz]", "c.usda");
    char *pkg = NULL, *inner = NULL;
    char* anchored = freeusd_ar_anchor_asset_path_utf8("../t.png", "/x/a.usdz[b.usdz[sub/c.usda]]");
    if (!j || strcmp(j, "a.usdz[b.usdz[c.usda]]") != 0 ||
        freeusd_ar_split_package_relative_path_utf8("a.usdz[b.usdz[c.usda]]", 1, &pkg, &inner) != FREEUSD_OK ||
        strcmp(pkg, "a.usdz[b.usdz]") != 0 || strcmp(inner, "c.usda") != 0 || !anchored ||
        strcmp(anchored, "/x/a.usdz[b.usdz[t.png]]") != 0 || !freeusd_ar_is_package_relative_path_utf8(j) ||
        !freeusd_ar_asset_exists_utf8(FREEUSD_TEST_FIXTURES_DIR "/parity_package.usdz[textures/albedo.png]") ||
        freeusd_ar_asset_exists_utf8(FREEUSD_TEST_FIXTURES_DIR "/parity_package.usdz[nope.png]")) {
      fprintf(stderr, "FAIL package-relative paths\n");
      g_fail = 1;
    }
    freeusd_string_free(j);
    freeusd_string_free(pkg);
    freeusd_string_free(inner);
    freeusd_string_free(anchored);
    FreeusdLayer* layer = freeusd_layer_new_anonymous("pkg");
    if (freeusd_layer_load_file_utf8(layer, FREEUSD_TEST_FIXTURES_DIR "/parity_package.usdz[root.usda]") != FREEUSD_OK ||
        freeusd_layer_save_file_utf8(layer, "c_compose_contract_saved.usdc") != FREEUSD_OK) {
      fprintf(stderr, "FAIL layer load/save: %s\n", freeusd_last_error_message());
      g_fail = 1;
    } else {
      FreeusdComposedStage* saved = freeusd_composed_stage_open_utf8("c_compose_contract_saved.usdc", 1);
      char* size = saved ? freeusd_composed_stage_value_at_time_json_utf8(saved, "/Asset.size", 0.0) : NULL;
      if (!size || strcmp(size, "2") != 0) {
        fprintf(stderr, "FAIL saved usdc value: %s\n", size ? size : "(null)");
        g_fail = 1;
      }
      freeusd_string_free(size);
      if (saved) freeusd_composed_stage_free(saved);
    }
    if (freeusd_layer_save_file_utf8(layer, "c_compose_contract_saved.usdz") == FREEUSD_OK) {
      fprintf(stderr, "FAIL usdz save should be refused\n");
      g_fail = 1;
    }
    remove("c_compose_contract_saved.usdc");
    freeusd_layer_free(layer);
  }

  /* Splines (values checked against OpenUSD). */
  {
    const double times[] = {5, -1};
    char* r = freeusd_spline_evaluate_json_utf8("double", "{ 0: 0; post linear, 10: 10 }", times, 2);
    if (!r || strcmp(r, "{\"curveType\":\"bezier\",\"preExtrapolation\":\"held\",\"preSlope\":0,\"postExtrapolation\":\"held\",\"postSlope\":0,\"innerLoop\":null,\"knots\":[{\"time\":0,\"value\":0,\"preValue\":null,\"interpolation\":\"linear\",\"preWidth\":0,\"preSlope\":0,\"postWidth\":0,\"postSlope\":0,\"preAlgorithm\":\"none\",\"postAlgorithm\":\"none\"},{\"time\":10,\"value\":10,\"preValue\":null,\"interpolation\":\"held\",\"preWidth\":0,\"preSlope\":0,\"postWidth\":0,\"postSlope\":0,\"preAlgorithm\":\"none\",\"postAlgorithm\":\"none\"}],\"values\":[5,0]}") != 0) {
      fprintf(stderr, "FAIL spline json: %s\n", r ? r : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(r);
    FreeusdComposedStage* ss = freeusd_composed_stage_open_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/splines.usda", 1);
    char* a = ss ? freeusd_composed_stage_value_at_time_json_utf8(ss, "/P.a", 1.0) : NULL;
    char* o = ss ? freeusd_composed_stage_value_at_time_json_utf8(ss, "/P.r", -1.0) : NULL;
    if (!a || strcmp(a, "0.5") != 0 || !o || strcmp(o, "2") != 0) {
      fprintf(stderr, "FAIL spline stage: %s %s\n", a ? a : "(null)", o ? o : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(a);
    freeusd_string_free(o);
    if (ss) freeusd_composed_stage_free(ss);
  }

  /* Payload load rules and population masks (checked against OpenUSD). */
  {
    FreeusdComposedStage* ls = freeusd_composed_stage_open_ex_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/payload_root.usda",
                                                                  "/:none,/C/D:all", "/A,/C");
    int a = ls ? freeusd_composed_stage_prim_load_state(ls, "/A") : -9;
    int d = ls ? freeusd_composed_stage_prim_load_state(ls, "/C/D") : -9;
    int k = ls ? freeusd_composed_stage_prim_load_state(ls, "/C/D/Kid") : -9;
    int b = ls ? freeusd_composed_stage_prim_load_state(ls, "/B") : -9;
    if (a != 2 || d != 3 || k != 1 || b != -1) {
      fprintf(stderr, "FAIL load rules: %d %d %d %d\n", a, d, k, b);
      g_fail = 1;
    }
    if (ls) freeusd_composed_stage_free(ls);
    if (freeusd_composed_stage_open_ex_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/payload_root.usda", "/A:sometimes", "")) {
      fprintf(stderr, "FAIL bad load rule accepted\n");
      g_fail = 1;
    }
  }

  /* UsdGeom transforms and bounds (checked against OpenUSD). */
  {
    FreeusdComposedStage* gs = freeusd_composed_stage_open_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/geom.usda", 1);
    double mn[3] = {0}, mx[3] = {0}, m[16] = {0};
    int resets = 0;
    int b = gs ? freeusd_composed_stage_world_bound(gs, "/W/C", 0.0, NULL, mn, mx) : -9;
    int g = gs ? freeusd_composed_stage_world_bound(gs, "/W/G", 0.0, "default,render", mn + 0, mx + 0) : -9;
    int w = gs ? freeusd_composed_stage_local_to_world(gs, "/W/R/K", 0.0, m) : -9;
    int l = gs ? freeusd_composed_stage_local_transform(gs, "/W/R", 0.0, m + 0, &resets) : -9;
    char* js = gs ? freeusd_composed_stage_geom_json_utf8(gs, 0.0, "default") : NULL;
    if (b != 1 || g != 0 || w != 0 || l != 0 || resets != 1 || m[14] != -10.0 || !js || !strstr(js, "\"path\":\"/W/C\"") ||
        (gs && freeusd_composed_stage_world_bound(gs, "/Nope", 0.0, NULL, mn, mx) != -1)) {
      fprintf(stderr, "FAIL geom: %d %d %d %d %d %g\n", b, g, w, l, resets, m[14]);
      g_fail = 1;
    }
    freeusd_string_free(js);
    if (gs) freeusd_composed_stage_free(gs);
  }

  /* Variable expressions. */
  {
    char* r = freeusd_evaluate_variable_expression_json_utf8("`\"${A}/f\"`", "{ string A = \"x\" }");
    if (!r || strcmp(r, "{\"value\":\"x/f\",\"errors\":[]}") != 0) {
      fprintf(stderr, "FAIL expression: %s\n", r ? r : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(r);
    FreeusdComposedStage* es = freeusd_composed_stage_open_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/expr_root.usda", 1);
    char* m = es ? freeusd_composed_stage_evaluated_value_at_time_json_utf8(es, "/P.model", 0.0) : NULL;
    char* c = es ? freeusd_composed_stage_value_at_time_json_utf8(es, "/P.c", 0.0) : NULL;
    if (!m || strcmp(m, "\"chair_high.usdc\"") != 0 || !c || strcmp(c, "1") != 0) {
      fprintf(stderr, "FAIL expr stage: %s %s\n", m ? m : "(null)", c ? c : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(m);
    freeusd_string_free(c);
    if (es) freeusd_composed_stage_free(es);
  }

  {
    /* Stage authoring: nothing is saved, the edited layer is only exported. */
    FreeusdStageEditor* ed = freeusd_stage_editor_create_new_utf8("contract_edit.usda");
    const char* define[] = {"define", "/World/Box", "Cube"};
    const char* set[] = {"set", "/World/Box.size", "2"};
    const char* rel[] = {"addtarget", "/World.r", "/World/Box", "1"};
    const char* bad[] = {"arc", "/World", "references", "@a.usda@", "9"};
    int ok = ed && freeusd_stage_editor_apply_utf8(ed, define, 3) == FREEUSD_OK &&
             freeusd_stage_editor_apply_utf8(ed, set, 3) == FREEUSD_OK &&
             freeusd_stage_editor_apply_utf8(ed, rel, 4) == FREEUSD_OK &&
             freeusd_stage_editor_apply_utf8(ed, bad, 5) == FREEUSD_ERR_INVALID_ARGUMENT;
    char* text = ed ? freeusd_stage_editor_export_usda_utf8(ed, NULL) : NULL;
    char* json = ed ? freeusd_stage_editor_to_json_utf8(ed) : NULL;
    if (!ok || !text || !strstr(text, "def Cube \"Box\"") || !strstr(text, "double size = 2") ||
        !strstr(text, "prepend rel r = </World/Box>") || !json || !strstr(json, "\"/World/Box\"")) {
      fprintf(stderr, "FAIL editor: %s\n", text ? text : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(text);
    freeusd_string_free(json);
    freeusd_stage_editor_free(ed);
  }

  {
    FreeusdComposedStage* ms = freeusd_composed_stage_open_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/material_binding.usda", 1);
    char *mat = NULL, *rel = NULL;
    int r = ms ? freeusd_composed_stage_bound_material_utf8(ms, "/Root/A", "full", &mat, &rel) : -9;
    if (r != 1 || !mat || strcmp(mat, "/Looks/M4") != 0 || !rel ||
        strcmp(rel, "/Root.material:binding:collection:full:qq") != 0 ||
        freeusd_composed_stage_bound_material_utf8(ms, "/Looks", NULL, NULL, NULL) != 0 ||
        freeusd_composed_stage_bound_material_utf8(ms, "/Nope", NULL, NULL, NULL) != -1) {
      fprintf(stderr, "FAIL material binding: %d %s %s\n", r, mat ? mat : "(null)", rel ? rel : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(mat);
    freeusd_string_free(rel);
    char* js = ms ? freeusd_composed_stage_material_bindings_json_utf8(ms, "allPurpose,full") : NULL;
    if (!js || !strstr(js, "\"/Root/E/F\",\"bindings\":{\"allPurpose\":{\"material\":\"/Looks/M2\"")) {
      fprintf(stderr, "FAIL material bindings json: %s\n", js ? js : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(js);
    if (ms) freeusd_composed_stage_free(ms);
  }

  {
    FreeusdComposedStage* ks = freeusd_composed_stage_open_utf8(FREEUSD_TEST_FIXTURES_DIR "/compose/skel.usda", 1);
    char* p = ks ? freeusd_composed_stage_skinned_points_json_utf8(ks, "/R/D", 2.0) : NULL;
    char* none = ks ? freeusd_composed_stage_skinned_points_json_utf8(ks, "/R/Skel", 0.0) : NULL;
    char* all = ks ? freeusd_composed_stage_skel_json_utf8(ks, "0,2") : NULL;
    if (!p || strncmp(p, "[[0,0,1],[0.91421356", 20) != 0 || none || !all || !strstr(all, "\"/R/Skel\"")) {
      fprintf(stderr, "FAIL skel: %s\n", p ? p : "(null)");
      g_fail = 1;
    }
    freeusd_string_free(p);
    freeusd_string_free(all);
    if (ks) freeusd_composed_stage_free(ks);
  }

  if (!g_fail) printf("c compose contract ok\n");
  return g_fail;
}

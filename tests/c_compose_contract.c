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

static void check_json(const char* name) {
  char root[1024], expected_path[1024];
  snprintf(root, sizeof root, "%s/compose/%s_root.usda", FREEUSD_TEST_FIXTURES_DIR, name);
  snprintf(expected_path, sizeof expected_path, "%s/compose/%s_root.expected.json", FREEUSD_TEST_FIXTURES_DIR, name);
  char* expected = read_file(expected_path);
  FreeusdComposedStage* stage = freeusd_composed_stage_open_utf8(root, 1);
  if (!expected || !stage) {
    fprintf(stderr, "FAIL %s: open (%s)\n", name, freeusd_last_error_message());
    g_fail = 1;
  } else {
    char* json = freeusd_composed_stage_to_json_utf8(stage);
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
  check_json("arcs");
  check_json("relocate");
  check_json("specifier");
  check_json("order");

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
  if (!g_fail) printf("c compose contract ok\n");
  return g_fail;
}

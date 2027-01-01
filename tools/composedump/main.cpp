/* SPDX-License-Identifier: MIT */
// composedump: print a composed stage (freeusd::compose) as JSON for differential tests.
//
//   freeusd_composedump [--no-payloads] [--load-rules r] [--mask m] [--load-state] [--times t1,t2,...] root.usda
//   freeusd_composedump --collection /Prim.collection:name root.usda   (included paths)
//   freeusd_composedump --match "<expression>" [--anchor /Prim] [--props] root.usda
//
// Output: {"errors": [...], "prims": [{"path", "specifier", "typeName", "active", "kind",
// "children", "properties", "variants", "attrs": {name: {"default", "samples", "at": [...]}},
// "rels": {name: [targets]}, "customData"}]}

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "freeusd/compose/collection.hpp"
#include "freeusd/compose/geom.hpp"
#include "freeusd/compose/lux.hpp"
#include "freeusd/compose/render.hpp"
#include "freeusd/compose/shade.hpp"
#include "freeusd/compose/skel.hpp"
#include "freeusd/compose/json.hpp"
#include "freeusd/compose/stage.hpp"

using namespace freeusd::compose;
using freeusd::usdc::ValueType;

int main(int argc, char** argv) {
  StageOptions opt;
  std::vector<double> times = {-5, 0, 0.5, 1, 2.5, 7, 10, 13, 24, 100};
  const char* root = nullptr;
  bool with_schema = false;
  bool assets = false;  // --assets: evaluate variable expressions in asset values
  std::string show;  // --opinions <path>: print the prim index and opinions instead
  std::string collection, match, anchor = "/";
  bool props = false;
  std::string load_rules, mask;  // --load-rules "/A:all,/B:none", --mask "/A,/B"
  bool load_state = false;
  std::string geom_time;                    // --geom <time>: transforms and bounds JSON
  std::string purposes = "default";         // --purposes default,render
  std::string skel_times;                   // --skel 0,1,2: skeleton poses and skinned points JSON
  std::string shade;                        // --shade allPurpose,full,preview: material bindings JSON
  std::string shadenet;                     // --shadenet ,ri,mtlx: shading networks JSON (render contexts)
  bool want_shadenet = false;
  bool want_lux = false;
  bool want_render = false;                 // --render ns1,ns2: render settings specs JSON ("-" for none)
  std::string render_namespaces;                    // --lux: light links, light lists, collision groups JSON
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--no-payloads") opt.load_payloads = false;
    else if (a == "--load-rules" && i + 1 < argc) load_rules = argv[++i];
    else if (a == "--mask" && i + 1 < argc) mask = argv[++i];
    else if (a == "--load-state") load_state = true;
    else if (a == "--geom" && i + 1 < argc) geom_time = argv[++i];
    else if (a == "--purposes" && i + 1 < argc) purposes = argv[++i];
    else if (a == "--shade" && i + 1 < argc) shade = argv[++i];
    else if (a == "--lux") want_lux = true;
    else if (a == "--render" && i + 1 < argc) render_namespaces = argv[++i], want_render = true;
    else if (a == "--shadenet" && i + 1 < argc) shadenet = argv[++i], want_shadenet = true;
    else if (a == "--skel" && i + 1 < argc) skel_times = argv[++i];
    else if (a == "--schema") with_schema = true;
    else if (a == "--opinions" && i + 1 < argc) show = argv[++i];
    else if (a == "--collection" && i + 1 < argc) collection = argv[++i];
    else if (a == "--match" && i + 1 < argc) match = argv[++i];
    else if (a == "--anchor" && i + 1 < argc) anchor = argv[++i];
    else if (a == "--props") props = true;
    else if (a == "--assets") assets = true;
    else if (a == "--times" && i + 1 < argc) {
      times.clear();
      std::stringstream ss(argv[++i]);
      std::string t;
      while (std::getline(ss, t, ',')) times.push_back(std::stod(t));
    } else root = argv[i];
  }
  if (!root) {
    std::fprintf(stderr, "usage: %s [--no-payloads] [--load-rules r] [--mask m] [--load-state] [--times a,b] root.usda\n", argv[0]);
    return 2;
  }
  std::string err;
  if (!ParseLoadRulesAndMask(load_rules, mask, &opt, &err)) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 2;
  }
  auto stage = ComposedStage::Open(root, opt, &err);
  if (!stage) {
    std::fprintf(stderr, "%s\n", err.c_str());
    return 1;
  }
  if (!collection.empty() || !match.empty()) {
    std::string cerr;
    const auto paths = collection.empty() ? MatchPathExpression(*stage, match, anchor, props, &cerr)
                                          : ComputeCollectionIncludedPaths(*stage, collection, &cerr);
    if (!cerr.empty()) {
      std::fprintf(stderr, "%s\n", cerr.c_str());
      return 1;
    }
    for (const auto& p : paths) std::printf("%s\n", p.c_str());
    return 0;
  }
  if (!geom_time.empty()) {
    std::vector<std::string> ps;
    std::stringstream ss(purposes);
    std::string t;
    while (std::getline(ss, t, ',')) ps.push_back(t);
    std::fputs(GeomToJson(*stage, std::stod(geom_time), ps).c_str(), stdout);
    return 0;
  }
  if (!skel_times.empty()) {
    std::vector<double> ts;
    std::stringstream ss(skel_times);
    std::string t;
    while (std::getline(ss, t, ',')) ts.push_back(std::stod(t));
    std::fputs(SkelToJson(*stage, ts).c_str(), stdout);
    return 0;
  }
  if (want_render) {
    std::vector<std::string> ns;
    std::stringstream ss(render_namespaces);
    std::string t;
    while (std::getline(ss, t, ',')) {
      if (!t.empty() && t != "-") ns.push_back(t);
    }
    std::fputs(RenderSettingsToJson(*stage, ns).c_str(), stdout);
    std::fputs("\n", stdout);
    return 0;
  }
  if (want_lux) {
    std::fputs(LuxPhysicsToJson(*stage).c_str(), stdout);
    std::fputs("\n", stdout);
    return 0;
  }
  if (want_shadenet) {
    std::vector<std::string> ctxs;
    std::string cur;
    for (char c : shadenet + ",") {
      if (c == ',') {
        ctxs.push_back(cur);
        cur.clear();
      } else {
        cur += c;
      }
    }
    std::fputs(ShadeNetworkToJson(*stage, ctxs).c_str(), stdout);
    std::fputs("\n", stdout);
    return 0;
  }
  if (!shade.empty()) {
    std::vector<std::string> ps;
    std::stringstream ss(shade);
    std::string t;
    while (std::getline(ss, t, ',')) ps.push_back(t);
    std::fputs(MaterialBindingsToJson(*stage, ps).c_str(), stdout);
    return 0;
  }
  if (!show.empty()) {
    std::string prim = show.substr(0, show.find('.', show.rfind('/')));
    const PrimIndex& idx = stage->IndexFor(prim);
    for (int ni : idx.strength_order) {
      const auto& n = idx.nodes[static_cast<std::size_t>(ni)];
      int depth = 0;
      for (int k = n.parent; k >= 0; k = idx.nodes[static_cast<std::size_t>(k)].parent) ++depth;
      std::printf("%*snode %d %s %s @%s@ off=(%g,%g) depth=%d order=%d%s%s\n", depth * 2, "", ni, ArcTypeName(n.arc),
                  n.path.c_str(), n.stack->root_identifier.c_str(), n.offset.offset, n.offset.scale, n.namespace_depth,
                  n.sibling_order, n.implied ? " implied" : "", n.inert ? " inert" : "");
    }
    for (const auto& op : stage->OpinionsFor(show)) {
      std::printf("opinion %s <%s> node %d off=(%g,%g)\n", op.layer->Identifier().c_str(), op.path.c_str(), op.node,
                  op.offset.offset, op.offset.scale);
    }
    return 0;
  }
  JsonOptions jo{times, with_schema};
  jo.evaluate_assets = assets;
  jo.load_state = load_state;
  std::fputs(ToJson(*stage, jo).c_str(), stdout);
  return 0;
}

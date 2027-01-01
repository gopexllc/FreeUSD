/* SPDX-License-Identifier: MIT */
// Composition engine: arcs and their strength order, layer offsets, value resolution,
// relationship target mapping, relocation, specifier rules, child ordering and cycles.
//
// The scenes in tests/fixtures/compose were written for this project. Every expectation here
// was also checked against a local OpenUSD build used as a black box (see
// scripts/compose_openusd_conformance.py --fixtures); no OpenUSD output is stored.

#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "freeusd/usdc/spline.hpp"
#include "freeusd/usdc/usdaImport.hpp"
#include "freeusd/compose/collection.hpp"
#include "freeusd/compose/edit.hpp"
#include "freeusd/compose/geom.hpp"
#include "freeusd/compose/lux.hpp"
#include "freeusd/compose/render.hpp"
#include "freeusd/compose/shade.hpp"
#include "freeusd/compose/skel.hpp"
#include "freeusd/compose/stage.hpp"
#include "freeusd/compose/variableExpression.hpp"

#ifndef FREEUSD_TEST_FIXTURES_DIR
#error "FREEUSD_TEST_FIXTURES_DIR must be set by CMake"
#endif

using freeusd::compose::ComposedStage;
using freeusd::usdc::Value;
using freeusd::compose::EffectiveLoadRule;
using freeusd::compose::LoadRule;
using freeusd::compose::ParseLoadRulesAndMask;
using freeusd::compose::StageOptions;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    ++g_failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

std::string Fixture(const char* name) { return std::string(FREEUSD_TEST_FIXTURES_DIR) + "/compose/" + name; }

std::unique_ptr<ComposedStage> Open(const char* name) {
  std::string err;
  auto stage = ComposedStage::Open(Fixture(name), {}, &err);
  Check(stage != nullptr, std::string("open ") + name + ": " + err);
  return stage;
}

double Real(const ComposedStage& s, const std::string& attr) {
  Value v;
  if (!s.ResolveDefault(attr, &v) || v.reals.empty()) return std::nan("");
  return v.reals[0];
}

double At(const ComposedStage& s, const std::string& attr, double t) {
  Value v;
  if (!s.ResolveAtTime(attr, t, &v)) return std::nan("");
  if (!v.reals.empty()) return v.reals[0];
  if (!v.ints.empty()) return static_cast<double>(v.ints[0]);
  return std::nan("");
}

bool Near(double a, double b) { return std::fabs(a - b) < 1e-6; }

template <typename T>
std::string Join(const std::vector<T>& v) {
  std::string out;
  for (const auto& s : v) out += (out.empty() ? "" : ",") + s;
  return out;
}

void TestArcs() {
  auto s = Open("arcs_root.usda");
  if (!s) return;
  Check(s->Errors().empty(), "arcs: no composition errors");

  // Local beats inherit, variant, reference, payload and specialize (LIVRPS).
  Check(Near(Real(*s, "/World.strength"), 1), "arcs: local opinion is strongest");
  Check(Near(Real(*s, "/World.inheritOnly"), 7), "arcs: inherited value");
  Check(Near(Real(*s, "/World.refOnly"), 9), "arcs: referenced value");
  Check(Near(Real(*s, "/World.payloadOnly"), 2), "arcs: payload value");
  Check(Near(Real(*s, "/World.specOnly"), 1), "arcs: specialized value");
  Value tint;
  Check(s->ResolveDefault("/World.tint", &tint) && tint.reals.size() == 3 && Near(tint.reals[0], 1),
        "arcs: selected variant (red) contributes");
  Check(s->ResolveVariantSelections("/World")["look"] == "red", "arcs: variant selection");

  // A stronger default beats weaker time samples.
  Check(Near(At(*s, "/World.defaultWins", 0), 3), "arcs: stronger default beats weaker samples");

  // Sublayer offset 10, scale 2: layer times 0 and 10 land at 10 and 30.
  const auto t = s->ResolveTimeSamples("/World.fromSub");
  Check(t.size() == 2 && Near(t[0], 10) && Near(t[1], 30), "arcs: sublayer offset maps sample times");
  Check(Near(At(*s, "/World.fromSub", 20), 5), "arcs: value at stage time through the offset");

  // Reference offset 5 applies on top of the referencing layer's own (identity) offset.
  const auto r = s->ResolveTimeSamples("/World.offsetProbe");
  Check(r.size() == 2 && Near(r[0], 5) && Near(r[1], 6), "arcs: reference offset");

  // Interpolation: floats lerp, ints hold, quaternions slerp.
  Check(Near(At(*s, "/World.blend", 2.5), 2.5), "arcs: float samples interpolate linearly");
  Check(Near(At(*s, "/World.steps", 7), 1), "arcs: int samples are held");
  Value q;
  Check(s->ResolveAtTime("/World.spin", 5, &q) && q.reals.size() == 4, "arcs: quaternion sample");
  if (q.reals.size() == 4) {
    int half = 0;
    for (double c : q.reals) half += Near(std::fabs(c), std::sqrt(0.5)) ? 1 : 0;
    Check(half == 2, "arcs: quaternion halfway is a slerp");
  }

  // Targets inside the referenced prim are mapped; targets outside its scope are dropped.
  const auto inside = s->ResolveTargets("/World.inside", "targetPaths");
  Check(Join(inside) == "/World/Child", "arcs: local targets win over referenced ones");
  Check(Join(s->ResolveTargets("/World.target", "targetPaths")) == "/World/Child",
        "arcs: inherited relationship target maps into the inheriting prim");

  // reorder nameChildren places the named children where the first of them stood.
  const auto* world = s->GetPrim("/World");
  Check(world && Join(world->children) == "Part,Child,Zed,Hidden", "arcs: child order");
  const auto* hidden = s->GetPrim("/World/Hidden");
  Check(hidden && !hidden->active && hidden->children.empty(), "arcs: inactive prim has no children");
  Check(s->GetPrim("/World/Hidden/Gone") == nullptr, "arcs: descendants of inactive prims are not populated");

  // An internal reference sees the referenced prim fully composed, without the sublayer offset
  // applied twice.
  const auto it = s->ResolveTimeSamples("/Internal.fromSub");
  Check(it.size() == 2 && Near(it[0], 10) && Near(it[1], 30), "arcs: internal reference keeps offsets once");
  const auto so = s->ResolveTimeSamples("/SubOnly.t");
  Check(so.size() == 2 && Near(so[0], 11) && Near(so[1], 19),
        "arcs: internal reference in a sublayer uses only its own offset");

  Check(s->ResolveSpecifier("/Base") == 2 && s->ResolveSpecifier("/World") == 0, "arcs: specifiers");
}

void TestRelocate() {
  auto s = Open("relocate_root.usda");
  if (!s) return;
  const auto* c = s->GetPrim("/Char");
  Check(c && Join(c->children) == "Rig,Arm", "relocate: relocated prim moves to its new parent");
  const auto* rig = s->GetPrim("/Char/Rig");
  Check(rig && Join(rig->children) == "Leg", "relocate: source no longer under its old parent");
  Check(Near(Real(*s, "/Char/Arm.length"), 3), "relocate: opinions at the new path are strongest");
  Check(Near(Real(*s, "/Char/Arm.width"), 2), "relocate: opinions from the old path come along");
  Check(Join(s->ResolveTargets("/Char/Arm.parent", "targetPaths")) == "/Char/Rig",
        "relocate: targets outside the moved subtree keep their paths");
  Check(Join(s->ResolveTargets("/Char/Rig/Leg.arm", "targetPaths")) == "/Char/Arm,/Char/Arm.length",
        "relocate: targets into the moved subtree follow it");
}

void TestSpecifier() {
  auto s = Open("specifier_root.usda");
  if (!s) return;
  Check(s->ResolveSpecifier("/OnlyClass") == 2, "specifier: class");
  Check(s->ResolveSpecifier("/FromClass") == 0, "specifier: def is not overridden by an inherited class");
  Check(s->ResolveSpecifier("/OverOnly") == 1, "specifier: only overs");
  Check(s->ResolveSpecifier("/OverOnRef") == 0, "specifier: over on a referenced def is def");
  Check(s->ResolveSpecifier("/ClassOnRef") == 2, "specifier: local class beats referenced def");
  Check(s->ResolveSpecifier("/OverOnRef/Inner") == 2, "specifier: class from the referenced asset");
}

void TestOrder() {
  auto s = Open("order_root.usda");
  if (!s) return;
  const auto* x = s->GetPrim("/X");
  Check(x && Join(x->children) == "A,D,B,C", "order: reorder keeps unnamed children in place");
}

void TestCycles() {
  auto s = Open("cycle_root.usda");
  if (!s) return;
  Check(!s->Errors().empty(), "cycles: reported as errors");
  Check(s->GetPrim("/A/B") != nullptr && s->GetPrim("/Loop1") != nullptr, "cycles: composition still completes");
  const auto* l1 = s->GetPrim("/Loop1");
  Check(l1 && l1->children.empty(), "cycles: no namespace is invented");
}

void TestInstancing() {
  auto s = Open("instance_root.usda");
  if (!s) return;
  const auto* a = s->GetPrim("/Room/ChairA");
  const auto* b = s->GetPrim("/Room/ChairB");
  const auto* blue = s->GetPrim("/Room/ChairBlue");
  Check(a && a->instance && b && b->instance && blue && blue->instance, "instancing: instanceable prims with arcs are instances");
  Check(a && b && a->prototype == b->prototype, "instancing: same arcs share a prototype");
  Check(a && blue && a->prototype != blue->prototype, "instancing: a different variant selection needs its own prototype");
  Check(a && a->children.empty(), "instancing: instances have no children of their own");
  Check(s->Prototypes().size() == 2, "instancing: two prototypes");
  const auto* ni = s->GetPrim("/Room/NotInstanced");
  Check(ni && !ni->instance && Join(ni->children) == "Seat", "instancing: not instanceable, not an instance");
  const auto* na = s->GetPrim("/Room/NoArcs");
  Check(na && !na->instance && Join(na->children) == "Kid", "instancing: instanceable without arcs is not an instance");
  Check(Near(Real(*s, "/Room/ChairA.height"), 5), "instancing: the instance prim keeps its local opinions");
  Check(Near(Real(*s, "/Room/ChairA/Seat.width"), 2), "instancing: local opinions below an instance are ignored");
  Check(s->ProxyToPrototype("/Room/ChairA/Seat") == a->prototype + "/Seat", "instancing: instance proxy maps into the prototype");
  if (a) {
    const auto* proto = s->GetPrim(a->prototype);
    Check(proto && Join(proto->children) == "Seat" && proto->properties.empty(), "instancing: prototype root has namespace only");
    Check(s->ResolveSpecifier(a->prototype) == 0, "instancing: prototype root is a def");
  }
}

void TestCollections() {
  using freeusd::compose::CollectionIncludesPath;
  using freeusd::compose::ComputeCollectionIncludedPaths;
  using freeusd::compose::MatchPathExpression;
  using freeusd::compose::PathExpression;
  auto s = Open("collection_root.usda");
  if (!s) return;
  auto in = [&](const char* name) { return Join(ComputeCollectionIncludedPaths(*s, std::string("/World.collection:") + name)); };
  Check(in("lights") == "/World/Lights,/World/Lights/Key", "collections: includes expand, excludes prune");
  Check(in("props") == "/World/Set/Chair,/World/Set/Chair.size", "collections: explicitOnly lists exactly");
  Check(in("models") == "/World/Set/Chair", "collections: membership expression with a predicate");
  Check(in("both") == "/World/Lights/Key,/World/Lights/Off,/World/Set/Chair",
        "collections: expression reference and a relative pattern");
  Check(CollectionIncludesPath(*s, "/World.collection:lights", "/World/Lights/Key"), "collections: member query");
  Check(!CollectionIncludesPath(*s, "/World.collection:lights", "/World/Lights/Off/Bulb"), "collections: excluded subtree");

  auto m = [&](const char* e) { return Join(MatchPathExpression(*s, e, "/", false)); };
  Check(m("/World/Set/* - /World/Set/T*") == "/World/Set/Chair,/World/Set/Floor", "expressions: glob and difference");
  Check(m("//{isa:Gprim}") == "/World/Set/Floor", "expressions: isa predicate");
  Check(m("//{model}") == "/World,/World/Set,/World/Set/Chair,/World/Set/Table", "expressions: model predicate");
  Check(m("/World/Set/Chair /World/Lights//Bulb & //{not model}") == "/World/Lights/Off/Bulb",
        "expressions: implied union binds tighter than &");
  Check(m("~//Lights//") == "/World,/World/Set,/World/Set/Chair,/World/Set/Floor,/World/Set/Table", "expressions: complement");
  Check(Join(MatchPathExpression(*s, "/World/Set/Chair.s*", "/", true)) == "/World/Set/Chair.size", "expressions: properties");
  PathExpression bad;
  std::string err;
  Check(!PathExpression::Parse("/A & ", &bad, &err) && !err.empty(), "expressions: syntax errors are reported");
  Check(!PathExpression::Parse("//{nosuch}", &bad, &err), "expressions: unknown predicates are errors");
}

void TestValueClips() {
  auto s = Open("clips_root.usda");
  if (!s) return;
  Check(Near(At(*s, "/W.a", -5), 10) && Near(At(*s, "/W.a", 2.5), 12.5) && Near(At(*s, "/W.a", 9.9), 19.9),
        "clips: first clip through the times mapping");
  Check(Near(At(*s, "/W.a", 10), 100) && Near(At(*s, "/W.a", 15), 150) && Near(At(*s, "/W.a", 30), 200),
        "clips: jump to the second clip, held after the last time");
  Check(std::isnan(At(*s, "/W.b", 2.5)) && Near(At(*s, "/W.b", 15), 7),
        "clips: a clip without samples blocks weaker opinions");
  Check(Near(At(*s, "/W.s", 3), 50), "clips: stronger layers win over clips");
  Check(Near(At(*s, "/W.w", 3), 9), "clips: attributes no clip has fall through");
  Check(Near(At(*s, "/W/Kid.k", 2.5), 3.5) && std::isnan(At(*s, "/W/Kid.k", 12)), "clips: descendants of the clip prim");
  const auto ts = s->ResolveTimeSamples("/W.a");
  Check(ts.size() == 4 && Near(ts[0], 0) && ts[1] < 10 && Near(ts[1], 10) && Near(ts[2], 10) && Near(ts[3], 20),
        "clips: time samples include the left side of a jump");
}

}  // namespace

void TestVariableExpressions() {
  using freeusd::compose::EvaluateVariableExpression;
  using freeusd::compose::ExprValue;
  freeusd::compose::ExprVariables vars;
  freeusd::compose::VariablesFromUsda("{ string A = \"x\"\n int64 N = 2\n string[] L = [\"a\", \"b\"] }", &vars);
  auto ok = [&](const char* e, const ExprValue& want) {
    const auto r = EvaluateVariableExpression(e, vars);
    Check(r.errors.empty() && r.value == want, std::string("expression ") + e + " -> " + r.value.ToJson());
  };
  auto bad = [&](const char* e) {
    Check(!EvaluateVariableExpression(e, vars).errors.empty(), std::string("expression should fail: ") + e);
  };
  ok("`\"${A}/f\"`", ExprValue::String("x/f"));
  ok("`${N}`", ExprValue::Int(2));
  ok("`${Z:7}`", ExprValue::Int(7));
  ok("`\"${Z}\"`", ExprValue::String("${Z}"));  // undefined in a string: left as written
  ok("`if(eq(${A}, \"x\"), \"yes\", \"no\")`", ExprValue::String("yes"));
  ok("`and(false, ${Q})`", ExprValue::Bool(false));
  ok("`at(${L}, -1)`", ExprValue::String("b"));
  ok("`len(${L})`", ExprValue::Int(2));
  ok("`matches_regex(\"shot_1.usd\", \"shot_[0-9]\")`", ExprValue::Bool(true));
  ok("`defined(\"A\", \"Z\")`", ExprValue::Bool(false));
  bad("`${Z}`");
  bad("`\"${N}\"`");
  bad("`foo(1)`");
  bad("`[true, 1]`");
  bad("`  ${A}`");

  auto stage = Open("expr_root.usda");
  if (!stage) return;
  Check(stage->Errors().empty(), "expr: no errors");
  Value v;
  Check(stage->ResolveDefault("/P.c", &v) && v.ints == std::vector<std::int64_t>{1}, "expr: variant selection");
  Check(stage->ResolveDefault("/P.fromSub", &v), "expr: sublayer path");
  Check(stage->ResolveDefault("/P.leaf", &v), "expr: referenced stack sees overridden variable");
  Check(stage->ResolveDefault("/P.model", &v), "expr: model value");
  stage->EvaluateAssetPaths("/P.model", &v);
  Check(!v.strings.empty() && v.strings[0] == "chair_high.usdc", "expr: asset value in referenced stack");
  Check(stage->ResolveDefault("/P.tex", &v), "expr: tex value");
  stage->EvaluateAssetPaths("/P.tex", &v);
  Check(!v.strings.empty() && v.strings[0] == "textures/chair.png", "expr: asset value in root stack");
}

// Load state as "path(U)(P)" items: (U) not loaded, (P) has a payload.
std::string LoadState(const std::string& rules, const std::string& mask) {
  StageOptions opt;
  std::string err;
  if (!ParseLoadRulesAndMask(rules, mask, &opt, &err)) return "parse error: " + err;
  auto stage = ComposedStage::Open(Fixture("payload_root.usda"), opt, &err);
  if (!stage) return "open error: " + err;
  std::string out;
  for (const auto& p : stage->Prims()) {
    if (p.path == "/") continue;
    out += (out.empty() ? "" : " ") + p.path + (p.loaded ? "" : "(U)") + (p.has_payload ? "(P)" : "");
  }
  return out;
}

void TestLoadRules() {
  // Expected results checked against OpenUSD v26.11 (scripts/load_openusd_conformance.py).
  const char* cases[][3] = {
      {"", "", "/A(P) /A/Kid /B(P) /B/Kid /C /C/D(P) /C/D/Kid /C/E"},
      {"/:none", "", "/A(U)(P) /B(U)(P) /C /C/D(U)(P) /C/E"},
      {"/:none,/C/D:all", "", "/A(U)(P) /B(U)(P) /C /C/D(P) /C/D/Kid /C/E"},
      {"/A:none", "/A,/C/E", "/A(U)(P) /C /C/E"},
  };
  for (const auto& c : cases) {
    const std::string got = LoadState(c[0], c[1]);
    Check(got == c[2], std::string("load rules '") + c[0] + "' mask '" + c[1] + "': " + got);
  }
  StageOptions o;
  Check(!ParseLoadRulesAndMask("/A:maybe", "", &o), "bad load rule rejected");
  ParseLoadRulesAndMask("/:none,/C/K0:none,/C/K0/K1:only", "", &o);
  Check(EffectiveLoadRule(o, "/C") == LoadRule::None, "rule under a None rule does not load the ancestor");
  Check(EffectiveLoadRule(o, "/C/K0") == LoadRule::Only, "None prim with a loading rule below is Only");
  Check(EffectiveLoadRule(o, "/C/K0/K1/X") == LoadRule::None, "below an Only rule is None");
}

bool Near3(const std::array<double, 3>& a, double x, double y, double z) {
  return std::fabs(a[0] - x) < 1e-6 && std::fabs(a[1] - y) < 1e-6 && std::fabs(a[2] - z) < 1e-6;
}

void TestGeom() {
  namespace fc = freeusd::compose;
  // Expected values checked against OpenUSD v26.11 (scripts/geom_openusd_conformance.py).
  auto stage = Open("geom.usda");
  if (!stage) return;
  auto bound = [&](const char* path, double t) { return fc::ComputeWorldBound(*stage, path, t).Aligned(); };
  auto b = bound("/W/C", 0);
  Check(Near3(b.min, -1, 0, 1) && Near3(b.max, 3, 4, 5), "geom: cube bound");
  b = bound("/W/P", 0);
  Check(Near3(b.min, 0.75, 1.75, 2.75) && Near3(b.max, 3, 4, 5), "geom: points widths");
  Check(bound("/W/G", 0).IsEmpty(), "geom: guide purpose not counted");
  b = bound("/W", 0);
  Check(Near3(b.min, -2.168111677074493, -1, -11.00021360022947) && Near3(b.max, 4.168111677074493, 7, 6.346065214951231),
        "geom: union skips invisible, resets the stack");
  b = bound("/W/X", 5);
  Check(Near3(b.min, -1.4748737341529161, -0.47487373415291656, 2.5) && Near3(b.max, 3.4748737341529163, 4.474873734152917, 3.5),
        "geom: animated rotate, inverted scaleX");
  const auto w = fc::ComputeLocalToWorldTransform(*stage, "/W/R/K", 0);
  Check(std::fabs(w.m[12]) < 1e-9 && std::fabs(w.m[14] + 10) < 1e-9, "geom: resetXformStack");
  bool resets = false;
  auto ops = fc::OrderedXformOps(*stage, "/W/X", &resets);
  Check(ops.size() == 2 && ops[0].type == "rotateZ" && ops[1].invert && !resets, "geom: ordered ops");
  fc::OrderedXformOps(*stage, "/W/R", &resets);
  Check(resets, "geom: resets flag");
  Check(fc::ComputePurpose(*stage, "/W/G") == "guide" && fc::ComputeVisibility(*stage, "/W/I", 0) == "invisible",
        "geom: purpose and visibility");
}

void TestSplines() {
  namespace u = freeusd::usdc;
  // Values checked against OpenUSD v26.11 (scripts/spline_openusd_conformance.py).
  auto stage = Open("splines.usda");
  if (!stage) return;
  const double times[] = {-1, 0, 1, 2, 3, 4, 5, 6, 7};
  const std::pair<const char*, std::vector<double>> want[] = {
      {"/P.a", {-6, 1, 0.5, 3, 14, 25, 36, 47, 58}},   // bezier, linear extrapolation
      {"/P.h", {-6, 1, 1, 3, 14, 25, 36, 47, 58}},     // hermite
      {"/P.d2", {0, 1, 2, 4, 4, 4, 4, 4, 4}},          // dual-valued knots
      {"/P.one2", {-2, 1, 4, 7, 10, 13, 16, 19, 22}},  // sloped extrapolation
      {"/P.r", {2, 0, 2, 3, 0, 2, 3, 0, 2}},           // loop reset / oscillate
  };
  for (const auto& [path, values] : want) {
    for (std::size_t i = 0; i < values.size(); ++i) {
      Value v;
      const bool has = stage->ResolveAtTime(path, times[i], &v);
      Check(has && !v.reals.empty() && std::fabs(v.reals[0] - values[i]) < 1e-9,
            std::string("spline ") + path + " at " + std::to_string(times[i]));
    }
  }
  Check(stage->ResolveTimeSamples("/P.a").empty(), "spline: no time samples");
  Value dflt;
  Check(!stage->ResolveDefault("/P.a", &dflt), "spline: no default value");

  // Crate blob round trip and USDA text.
  u::CrateDocument doc;
  Check(u::ImportUsda("#usda 1.0\ndef \"P\" {\n    float s.spline = {\n        hermite,\n        pre: sloped(0.5),\n"
                      "        post: loop repeat,\n        0: 1; post curve (2),\n        4: 2 & 5; { int n = 1 },\n"
                      "    }\n}\n",
                      &doc),
        "spline: import");
  const u::Spec* spec = doc.FindSpec("/P.s");
  const Value* blob = spec ? spec->FindField("spline") : nullptr;
  u::Spline s;
  Check(blob && u::DecodeSpline(*blob, &s), "spline: decode");
  Check(s.hermite && s.value_type == u::SplineValueType::Float && s.knots.size() == 2 && s.knots[1].dual_valued &&
            s.knots[1].custom_data && s.post_extrap == u::SplineExtrap::LoopRepeat,
        "spline: decoded fields");
  const Value again = u::EncodeSpline(s);
  Check(blob && again.bytes == blob->bytes, "spline: encode is stable");
  const std::string text = u::FormatSplineText(s, 1);
  Check(text.find("0: 1; pre (0); post curve (2),") != std::string::npos &&
            text.find("4: 2 & 5; pre (0); post held; { int n = 1 },") != std::string::npos,
        "spline: text " + text);
  double out = 0;
  Check(u::EvaluateSpline(s, 8, &out) && std::fabs(out - 9) < 1e-6, "spline: repeat loop");
  Check(u::EvaluateSplineJson("double", "{ 0: 0; post linear, 10: 10 }", {5, -1}).find("\"values\":[5,0]") !=
            std::string::npos,
        "spline: json");
}

void TestAuthoring() {
  namespace fc = freeusd::compose;
  // Rules checked against OpenUSD v26.11 (scripts/edit_openusd_conformance.py).
  auto ed = fc::StageEditor::CreateNew("authoring_test.usda");
  auto run = [&](std::vector<std::string> words) {
    std::string err;
    const bool ok = ed->Apply(words, &err);
    if (!ok) std::fprintf(stderr, "  %s: %s\n", words[0].c_str(), err.c_str());
    return ok;
  };
  auto has = [&](const std::string& s) { return ed->ExportUsda().find(s) != std::string::npos; };
  Check(run({"define", "/W/Box", "Cube"}), "edit: define");
  Check(has("def \"W\"") && has("def Cube \"Box\""), "edit: ancestors become typeless defs");
  Check(run({"set", "/W/Box.size", "2"}) && has("double size = 2") && !has("custom double size"),
        "edit: schema attribute takes its type from the registry, not custom");
  Check(run({"define", "/W/Box", ""}) && has("def Cube \"Box\""), "edit: define of a defined prim is a no-op");
  Check(run({"attr", "/W.t", "token", "1", "1"}) && run({"setat", "/W.t", "1", "\"a\""}) &&
            has("uniform token t.timeSamples"),
        "edit: uniform kept on timeSamples lines");
  Check(run({"clear", "/W.none"}), "edit: clearing an unauthored attribute is fine");
  Check(run({"arc", "/W", "references", "</A>", "1"}) && run({"arc", "/W", "references", "</B>", "1"}) &&
            run({"arc", "/W", "references", "</A>", "3"}) && has("prepend references = [\n        </A>,\n        </B>\n    ]") &&
            has("append references = </A>"),
        "edit: adding to the append list leaves the prepend list alone");
  Check(run({"addvariant", "/W", "look", "red"}) && run({"addvariant", "/W", "lod", "hi"}) &&
            run({"addvariant", "/W", "look", "blue"}) && has("prepend variantSets = [\"lod\", \"look\"]"),
        "edit: adding to a variant set moves its name to the back");
  Check(!run({"arc", "/W", "references", "</A>", "7"}), "edit: bad list position is an error");
}

void TestMaterialBinding() {
  namespace fc = freeusd::compose;
  // Expected values checked against OpenUSD v26.11 (scripts/shade_openusd_conformance.py).
  auto stage = Open("material_binding.usda");
  if (!stage) return;
  auto bound = [&](const char* path, const char* purpose) {
    fc::BoundMaterial b;
    return fc::ComputeBoundMaterial(*stage, path, purpose, &b) ? b.material + " " + b.binding : std::string("none");
  };
  Check(bound("/Root", "") == "/Looks/M1 /Root.material:binding", "shade: direct binding");
  Check(bound("/Root/A", "") == "/Looks/M3 /Root.material:binding:collection:aa",
        "shade: collection bindings in name order, before the direct binding");
  Check(bound("/Root/A", "full") == "/Looks/M4 /Root.material:binding:collection:full:qq", "shade: purpose first");
  Check(bound("/Root/B/C", "") == "/Looks/M4 /Root.material:binding:collection:mm", "shade: stronger ancestor collection");
  Check(bound("/Root/B/D", "") == "/Looks/M2 /Root/B.material:binding", "shade: closest binding");
  Check(bound("/Root/E/F", "") == "/Looks/M2 /Root/E.material:binding", "shade: outermost stronger binding");
  Check(bound("/Looks", "") == "none", "shade: no binding");
}

void TestShadeNetwork() {
  namespace fc = freeusd::compose;
  // Expected values checked against OpenUSD v26.11 (scripts/shadenet_openusd_conformance.py).
  auto stage = Open("shade_network.usda");
  if (!stage) return;
  using V = std::vector<std::string>;
  Check(fc::ComputeValueProducingAttributes(*stage, "/Looks/Mat/NG/Surf.inputs:roughness") == V{"/Looks/Mat.inputs:rough"},
        "shadenet: an input reads the material's interface input through the node graph");
  Check(fc::ComputeValueProducingAttributes(*stage, "/Looks/Mat/NG/Surf.inputs:roughness", true).empty(),
        "shadenet: an interface value is not a shader output");
  Check(fc::ComputeValueProducingAttributes(*stage, "/Looks/Mat/NG/Surf.inputs:diffuseColor") == V{"/Looks/Mat/NG/Tex.outputs:rgb"},
        "shadenet: a connection wins over the input's own value");
  Check(fc::ComputeValueProducingAttributes(*stage, "/Looks/Mat/NG/Surf.inputs:metallic") == V{"/Looks/Mat/NG/Surf.inputs:metallic"},
        "shadenet: an input whose upstream gives nothing keeps its own value");
  fc::MaterialSource src;
  Check(fc::ComputeMaterialSource(*stage, "/Looks/Mat", "surface", "", &src) && src.shader == "/Looks/Mat/NG/Surf" &&
            src.output_name == "surface",
        "shadenet: universal surface through a node graph output");
  Check(fc::ComputeMaterialSource(*stage, "/Looks/Mat", "surface", "ri", &src) && src.shader == "/Looks/Mat/Ri",
        "shadenet: render context output wins");
  Check(fc::ComputeMaterialSource(*stage, "/Looks/Mat", "surface", "mtlx", &src) && src.shader == "/Looks/Mat/NG/Surf",
        "shadenet: a context output that leads nowhere falls back to the universal one");
  Check(!fc::ComputeMaterialSource(*stage, "/Looks/Mat", "volume", "", &src), "shadenet: no volume");
  const auto cs = fc::ComputeCoordSysBindings(*stage, "/World/Child");
  Check(cs.size() == 2 && cs[0].name == "uv:binding" && cs[0].target == "/Frames/Proj" &&
            cs[1].binding == "/World.coordSys:proj:binding",
        "shadenet: own coordinate system bindings first, then inherited; unapplied ones ignored");
}

void TestSkel() {
  namespace fc = freeusd::compose;
  // Expected values checked against OpenUSD v26.11 (scripts/skel_openusd_conformance.py).
  auto stage = Open("skel.usda");
  if (!stage) return;
  std::vector<std::array<double, 3>> p;
  auto near = [](const std::array<double, 3>& a, double x, double y, double z) {
    return std::fabs(a[0] - x) < 1e-5 && std::fabs(a[1] - y) < 1e-5 && std::fabs(a[2] - z) < 1e-5;
  };
  Check(fc::ComputeSkinnedPoints(*stage, "/R/M", 1, &p) && p.size() == 3 && near(p[1], 0.8535533547, 1.6035534143, -6),
        "skel: linear blend skinning, rotation interpolated, in the mesh's space");
  Check(fc::ComputeSkinnedPoints(*stage, "/R/D", 2, &p) && near(p[0], 0, 0, 1) && near(p[1], 0.9142135624, 2.2071067812, 0),
        "skel: dual quaternion skinning after a sparse blend shape");
  fc::SkeletonPose pose;
  Check(fc::ComputeSkeletonPose(*stage, "/R/Skel", 2, &pose) && pose.skel.size() == 2 && std::fabs(pose.skel[1].m[13] - 2) < 1e-9,
        "skel: joint transforms in skeleton space");
  Check(!fc::ComputeSkinnedPoints(*stage, "/R/Skel", 0, &p), "skel: a skeleton is not skinned");
  Check(fc::ComputeSkinnedNormals(*stage, "/R/G/N", 2, &p) && p.size() == 3 && near(p[0], 0, 0, 1) &&
            near(p[2], -0.7071067812, 0.7071067812, 0),
        "skel: faceVarying normals use their face vertex's influences");
  std::array<double, 3> lo, hi;
  Check(fc::ComputeSkinnedExtent(*stage, "/R/G/N", 2, &lo, &hi) && near(lo, -1, 0, 0) && near(hi, 0.5, 2, 0),
        "skel: extent of the skinned points");
  freeusd::gf::Matrix4d xf;
  Check(fc::ComputeSkinnedTransform(*stage, "/R/G/C", 2, &xf) && std::fabs(xf.m[1] - 1) < 1e-9 && std::fabs(xf.m[12] - 2) < 1e-9 &&
            std::fabs(xf.m[13] - 2) < 1e-9,
        "skel: a cube is skinned rigidly through influences inherited from its parent");
  Check(!fc::IsSkinningTarget(*stage, "/R/G/K/Under") && fc::IsSkinningTarget(*stage, "/R/G/K"),
        "skel: nothing under a skinned prim is skinned on its own");
  Check(fc::SkinnedPrimToJson(*stage, "/R/G/C", 2).find("\"transform\":[") != std::string::npos &&
            fc::SkinnedPrimToJson(*stage, "/R/Skel", 0).empty(),
        "skel: per-prim JSON");
}

void TestLuxPhysics() {
  namespace fc = freeusd::compose;
  // Expected values checked against OpenUSD v26.11 (scripts/lux_openusd_conformance.py).
  auto stage = Open("lux.usda");
  if (!stage) return;
  using V = std::vector<std::string>;
  Check(fc::LightIlluminates(*stage, "/World/Key", "/World/Set/Table"), "lux: include reaches descendants");
  Check(!fc::LightIlluminates(*stage, "/World/Key", "/World/Set/Cup"), "lux: excluded prim");
  Check(fc::LightIlluminates(*stage, "/World/Key", "/Physics"), "lux: includeRoot defaults to true");
  Check(!fc::LightShadows(*stage, "/World/Key", "/World/Set"), "lux: shadowLink includeRoot false");
  Check(fc::LightShadows(*stage, "/World/Key", "/World/Set/Table"), "lux: shadowLink include");
  Check(fc::ComputeLightList(*stage, "/World") == V{"/World/Blocker", "/World/Key", "/World/Set/Lamp", "/World/Set/Sun"},
        "lux: light list ignoring caches");
  Check(fc::ComputeLightList(*stage, "/World", fc::LightListMode::kConsultModelHierarchyCache) == V{"/World/Set/Key"},
        "lux: authored lightList cache is used as is");
  Check(fc::ComputeLightList(*stage, "/World/Set", fc::LightListMode::kConsultModelHierarchyCache).empty(),
        "lux: cache walk only enters models");
  auto t = fc::ComputeCollisionGroupTable(*stage);
  Check(t.groups.size() == 5, "physics: five collision groups");
  Check(!t.IsCollisionEnabled("/Physics/Props", "/Physics/Floor"), "physics: filtered pair");
  Check(!t.IsCollisionEnabled("/Physics/Floor", "/Physics/Props"), "physics: filtering is symmetric");
  Check(!t.IsCollisionEnabled("/Physics/Ghosts", "/Physics/Ghosts"), "physics: inverted empty list filters all");
  Check(!t.IsCollisionEnabled("/Physics/Debris", "/Physics/Dust"), "physics: merged groups share filters");
  Check(t.IsCollisionEnabled("/Physics/Debris", "/Physics/Props"), "physics: unfiltered pair");
  Check(t.IsCollisionEnabled("/Physics/Props", "/World"), "physics: non-group paths collide");
}

void TestRender() {
  namespace fc = freeusd::compose;
  auto stage = Open("render.usda");
  if (!stage) return;
  Check(fc::StageRenderSettingsPath(*stage) == "/Render/Settings", "render: stage settings path");
  Check(fc::ListRenderSettings(*stage) == std::vector<std::string>{"/Render/Settings"}, "render: settings prims");
  const auto spec = fc::ComputeRenderSpec(*stage, "/Render/Settings");
  Check(spec.products.size() == 2, "render: non-product targets are skipped");
  Check(spec.included_purposes == std::vector<std::string>{"default"}, "render: included purposes");
  Check(spec.material_binding_purposes == std::vector<std::string>{"full", ""}, "render: binding purpose fallback");
  Check(spec.namespaced_settings.size() == 1 && spec.namespaced_settings[0].first == "ri:hider:maxsamples",
        "render: custom namespaced settings");
  if (spec.products.size() == 2) {
    const auto& beauty = spec.products[0];
    const auto& depth = spec.products[1];
    Check(beauty.name == "beauty.exr" && beauty.type == "raster" && beauty.camera_path == "/Cam", "render: product basics");
    Check(beauty.resolution[0] == 1920 && beauty.resolution[1] == 1080, "render: resolution from the settings");
    Check(beauty.aspect_ratio_conform_policy == "cropAperture" && beauty.aperture_size[0] == 36.0f &&
              beauty.aperture_size[1] == 20.25f,
          "render: cropAperture");
    Check(depth.resolution[0] == 640 && depth.aperture_size[1] == 27.0f, "render: product override and expandAperture");
    Check(beauty.render_var_indices == std::vector<std::size_t>{0, 1} && depth.render_var_indices == std::vector<std::size_t>{1},
          "render: shared vars are listed once");
    Check(depth.namespaced_settings.size() == 1, "render: product extra settings");
  }
  Check(spec.render_vars.size() == 2 && spec.render_vars[0].source_name == "Ci" && spec.render_vars[0].data_type == "color3f" &&
            spec.render_vars[1].data_type == "float",
        "render: vars with fallbacks");
  Check(fc::ComputeRenderSpec(*stage, "/Render/Settings", {"arnold"}).namespaced_settings.empty(), "render: namespace filter");
}

int main() {
  TestArcs();
  TestRelocate();
  TestSpecifier();
  TestOrder();
  TestCycles();
  TestInstancing();
  TestCollections();
  TestValueClips();
  TestVariableExpressions();
  TestSplines();
  TestLoadRules();
  TestGeom();
  TestAuthoring();
  TestMaterialBinding();
  TestSkel();
  TestShadeNetwork();
  TestLuxPhysics();
  TestRender();
  if (g_failures) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("compose stage tests passed\n");
  return 0;
}

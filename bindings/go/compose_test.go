package freeusd

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// Same snapshots as C c_compose_contract, Python and Rust (byte for byte).
func TestComposedStageContract(t *testing.T) {
	dir := filepath.Join("..", "..", "tests", "fixtures", "compose")
	for _, name := range []string{"arcs", "relocate", "specifier", "order"} {
		s, err := OpenComposedStage(filepath.Join(dir, name+"_root.usda"), true)
		if err != nil {
			t.Fatalf("%s: %v", name, err)
		}
		got, err := s.JSON()
		if err != nil {
			t.Fatalf("%s: %v", name, err)
		}
		want, err := os.ReadFile(filepath.Join(dir, name+"_root.expected.json"))
		if err != nil {
			t.Fatal(err)
		}
		if got != string(want) {
			t.Errorf("%s: snapshot differs from expected", name)
		}
		if len(s.Errors()) != 0 {
			t.Errorf("%s: unexpected errors %v", name, s.Errors())
		}
		s.Close()
	}
}

func TestComposedStageQueriesAndConvert(t *testing.T) {
	root := filepath.Join("..", "..", "tests", "fixtures", "compose", "arcs_root.usda")
	s, err := OpenComposedStage(root, true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if p := s.PrimPaths(); len(p) == 0 || p[0] != "/World" {
		t.Errorf("PrimPaths = %v", p)
	}
	if s.Specifier("/Base") != 2 || s.Specifier("/Nope") != -1 {
		t.Error("Specifier")
	}
	if v, ok := s.ValueAtTimeJSON("/World.fromSub", 20); !ok || v != "5" {
		t.Errorf("ValueAtTimeJSON = %q %v", v, ok)
	}
	tmp := t.TempDir()
	usdc := filepath.Join(tmp, "a.usdc")
	usda := filepath.Join(tmp, "a.usda")
	if err := ConvertLayerFile(root, usdc); err != nil {
		t.Fatal(err)
	}
	if err := ConvertLayerFile(usdc, usda); err != nil {
		t.Fatal(err)
	}
	b, _ := os.ReadFile(usda)
	if !strings.HasPrefix(string(b), "#usda 1.0") {
		t.Error("round trip did not produce USDA")
	}
	if ConvertLayerFile(root, filepath.Join(tmp, "x.txt")) == nil {
		t.Error("bad extension accepted")
	}
	old := filepath.Join(tmp, "old.usdc")
	if err := ConvertLayerFileAtCrateVersion(root, old, "0.4.0"); err != nil {
		t.Fatal(err)
	}
	if v, err := UsdcFileVersion(old); err != nil || v != "0.4.0" {
		t.Errorf("UsdcFileVersion = %q %v", v, err)
	}
	if ConvertLayerFileAtCrateVersion(root, old, "0.3.0") == nil {
		t.Error("crate version 0.3.0 accepted")
	}
}

func TestComposedStageSchema(t *testing.T) {
	dir := filepath.Join("..", "..", "tests", "fixtures", "compose")
	s, err := OpenComposedStage(filepath.Join(dir, "schema_root.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	got, err := s.SchemaJSON()
	if err != nil {
		t.Fatal(err)
	}
	want, err := os.ReadFile(filepath.Join(dir, "schema_root.expected.json"))
	if err != nil {
		t.Fatal(err)
	}
	if got != string(want) {
		t.Error("schema snapshot differs from expected")
	}
	if isA, ok := s.IsA("/World/Ground", "Gprim"); !isA || !ok {
		t.Error("IsA Gprim")
	}
	if _, ok := s.IsA("/Nope", "Typed"); ok {
		t.Error("IsA on missing prim")
	}
	if has, _ := s.HasAPI("/World/Ground", "CollectionAPI:lights"); !has {
		t.Error("HasAPI")
	}
	if v, ok := s.ValueOrFallbackJSON("/World/Ground.orientation", 0); !ok || v != `"rightHanded"` {
		t.Errorf("ValueOrFallbackJSON = %q", v)
	}
	if SchemaRegistryVersion() != "26.11" {
		t.Error("SchemaRegistryVersion")
	}
	if j, err := SchemaRegistryJSON(); err != nil || !strings.Contains(j, `"name":"Mesh"`) {
		t.Error("SchemaRegistryJSON")
	}
}

func TestComposedStageCollections(t *testing.T) {
	dir := filepath.Join("..", "..", "tests", "fixtures", "compose")
	s, err := OpenComposedStage(filepath.Join(dir, "collection_root.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	paths, err := s.CollectionPaths("/World.collection:lights")
	if err != nil || len(paths) != 2 || paths[0] != "/World/Lights" || paths[1] != "/World/Lights/Key" {
		t.Errorf("CollectionPaths = %v, %v", paths, err)
	}
	if in, ok := s.CollectionIncludes("/World.collection:lights", "/World/Lights/Off"); in || !ok {
		t.Error("CollectionIncludes excluded prim")
	}
	m, err := s.MatchPathExpression("//{isa:Gprim}", "/", false)
	if err != nil || len(m) != 1 || m[0] != "/World/Set/Floor" {
		t.Errorf("MatchPathExpression = %v, %v", m, err)
	}
	if _, err := s.MatchPathExpression("/A &", "/", false); err == nil {
		t.Error("expected a syntax error")
	}
}

func TestPackagePathsAndUsdcSave(t *testing.T) {
	if got := JoinPackageRelativePath("a.usdz[b.usdz]", "c.usda"); got != "a.usdz[b.usdz[c.usda]]" {
		t.Fatalf("join: %q", got)
	}
	if p, i := SplitPackageRelativePath("a.usdz[b.usdz[c.usda]]", true); p != "a.usdz[b.usdz]" || i != "c.usda" {
		t.Fatalf("split inner: %q %q", p, i)
	}
	if p, i := SplitPackageRelativePath("a.usdz[b.usdz[c.usda]]", false); p != "a.usdz" || i != "b.usdz[c.usda]" {
		t.Fatalf("split outer: %q %q", p, i)
	}
	if got := AnchorAssetPath("../t.png", "/x/a.usdz[b.usdz[sub/c.usda]]"); got != "/x/a.usdz[b.usdz[t.png]]" {
		t.Fatalf("anchor: %q", got)
	}
	if !IsPackageRelativePath("a.usdz[b]") || IsPackageRelativePath("a[b]c") {
		t.Fatal("is package-relative")
	}
	pkg := filepath.Join("..", "..", "tests", "fixtures", "parity_package.usdz")
	if !AssetExists(pkg+"[textures/albedo.png]") || AssetExists(pkg+"[nope.png]") {
		t.Fatal("asset exists")
	}
	l := NewAnonymousLayer("pkg")
	defer l.Free()
	if err := l.LoadFile(pkg + "[root.usda]"); err != nil {
		t.Fatal(err)
	}
	out := filepath.Join(t.TempDir(), "saved.usdc")
	if err := l.SaveFile(out); err != nil {
		t.Fatal(err)
	}
	s, err := OpenComposedStage(out, true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if v, ok := s.ValueAtTimeJSON("/Asset.size", 0); !ok || v != "2" {
		t.Fatalf("saved value: %q", v)
	}
	if err := l.SaveFile(filepath.Join(t.TempDir(), "x.usdz")); err == nil {
		t.Fatal("usdz save should fail")
	}
}

func TestVariableExpressions(t *testing.T) {
	if got := EvaluateVariableExpressionJSON("`\"${A}/f\"`", "{ string A = \"x\" }"); got != `{"value":"x/f","errors":[]}` {
		t.Fatalf("expression: %s", got)
	}
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "expr_root.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if v, ok := s.EvaluatedValueAtTimeJSON("/P.model", 0); !ok || v != `"chair_high.usdc"` {
		t.Fatalf("model: %q", v)
	}
	if v, ok := s.ValueAtTimeJSON("/P.c", 0); !ok || v != "1" {
		t.Fatalf("variant: %q", v)
	}
}

func TestSplines(t *testing.T) {
	want := `{"curveType":"bezier","preExtrapolation":"held","preSlope":0,"postExtrapolation":"held","postSlope":0,"innerLoop":null,"knots":[{"time":0,"value":0,"preValue":null,"interpolation":"linear","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"},{"time":10,"value":10,"preValue":null,"interpolation":"held","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"}],"values":[5,0]}`
	if got := EvaluateSplineJSON("double", "{ 0: 0; post linear, 10: 10 }", []float64{5, -1}); got != want {
		t.Fatalf("spline json: %s", got)
	}
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "splines.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if v, ok := s.ValueAtTimeJSON("/P.a", 1); !ok || v != "0.5" {
		t.Fatalf("spline a: %q", v)
	}
	if v, ok := s.ValueAtTimeJSON("/P.r", -1); !ok || v != "2" {
		t.Fatalf("spline r: %q", v)
	}
}

func TestLoadRules(t *testing.T) {
	root := filepath.Join("..", "..", "tests", "fixtures", "compose", "payload_root.usda")
	s, err := OpenComposedStageWithLoadRules(root, "/:none,/C/D:all", "/A,/C")
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if l, p, ok := s.LoadState("/A"); !ok || l || !p {
		t.Fatalf("/A: %v %v %v", l, p, ok)
	}
	if l, p, ok := s.LoadState("/C/D/Kid"); !ok || !l || p {
		t.Fatalf("/C/D/Kid: %v %v %v", l, p, ok)
	}
	if _, _, ok := s.LoadState("/B"); ok {
		t.Fatal("/B is masked out")
	}
	if _, err := OpenComposedStageWithLoadRules(root, "/A:sometimes", ""); err == nil {
		t.Fatal("bad rule accepted")
	}
}

func TestGeom(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "geom.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	min, max, ok, err := s.WorldBound("/W/C", 0, "")
	if err != nil || !ok || min != [3]float64{-1, 0, 1} || max != [3]float64{3, 4, 5} {
		t.Fatalf("bound: %v %v %v %v", min, max, ok, err)
	}
	if _, _, ok, _ := s.WorldBound("/W/G", 0, "default"); ok {
		t.Fatal("guide counted")
	}
	m, resets, ok := s.LocalTransform("/W/R", 0)
	if !ok || !resets || m[14] != -10 {
		t.Fatalf("local: %v %v %v", m, resets, ok)
	}
	if w, ok := s.LocalToWorld("/W/C", 0); !ok || w[12] != 1 || w[13] != 2 || w[14] != 3 {
		t.Fatalf("world: %v", w)
	}
	if js, err := s.GeomJSON(0, ""); err != nil || len(js) == 0 {
		t.Fatal(err)
	}
}

func TestStageEditor(t *testing.T) {
	root := filepath.Join(t.TempDir(), "root.usda")
	e, err := NewStageEditor(root)
	if err != nil {
		t.Fatal(err)
	}
	defer e.Close()
	for _, cmd := range [][]string{
		{"define", "/World/Box", "Cube"},
		{"set", "/World/Box.size", "2"},
		{"addtarget", "/World.r", "/World/Box", "1"},
	} {
		if err := e.Apply(cmd...); err != nil {
			t.Fatal(cmd, err)
		}
	}
	if err := e.Apply("arc", "/World", "references", "</A>", "9"); err == nil {
		t.Fatal("bad position accepted")
	}
	text, err := e.ExportUSDA("")
	if err != nil || !strings.Contains(text, "def Cube \"Box\"") || !strings.Contains(text, "double size = 2") {
		t.Fatalf("export: %q %v", text, err)
	}
	if err := e.Save(); err != nil {
		t.Fatal(err)
	}
	s, err := OpenComposedStage(root, true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if js, _ := s.JSON(); !strings.Contains(js, "\"/World/Box\"") {
		t.Fatal("saved stage misses /World/Box")
	}
}

func TestMaterialBinding(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "material_binding.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	m, b, ok, err := s.BoundMaterial("/Root/A", "full")
	if err != nil || !ok || m != "/Looks/M4" || b != "/Root.material:binding:collection:full:qq" {
		t.Fatalf("bound: %q %q %v %v", m, b, ok, err)
	}
	if _, _, ok, err := s.BoundMaterial("/Looks", ""); ok || err != nil {
		t.Fatal("/Looks has no binding")
	}
	if _, _, _, err := s.BoundMaterial("/Nope", ""); err == nil {
		t.Fatal("missing prim accepted")
	}
}

func TestShadeNetwork(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "shade_network.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if j, err := s.ValueProducingAttributesJSON("/Looks/Mat/NG/Surf.inputs:roughness", false); err != nil || j != `["/Looks/Mat.inputs:rough"]` {
		t.Fatalf("value producing: %q %v", j, err)
	}
	if sh, out, ok, err := s.MaterialSource("/Looks/Mat", "surface", "ri"); !ok || err != nil || sh != "/Looks/Mat/Ri" || out != "out" {
		t.Fatalf("material source: %q %q %v %v", sh, out, ok, err)
	}
	if _, _, ok, err := s.MaterialSource("/Looks/Mat", "volume", ""); ok || err != nil {
		t.Fatal("volume has no source")
	}
	if j, err := s.CoordSysBindingsJSON("/World/Child"); err != nil || !strings.HasPrefix(j, `[["uv:binding"`) {
		t.Fatalf("coordsys: %q %v", j, err)
	}
	if j, err := s.ShadeNetworkJSON(",ri"); err != nil || !strings.Contains(j, `"materials"`) {
		t.Fatalf("network: %v", err)
	}
}

func TestRenderSettings(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "render.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if p, err := s.RenderSettingsPath(); err != nil || p != "/Render/Settings" {
		t.Fatalf("settings path: %q %v", p, err)
	}
	if j, err := s.RenderSettingsJSON("ri"); err != nil || !strings.Contains(j, `"ri:foo":"bar"`) {
		t.Fatalf("render json: %q %v", j, err)
	}
}

func TestLuxPhysics(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "lux.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	if ok, err := s.LightLink("/World/Key", "/World/Set/Cup", false); ok || err != nil {
		t.Fatalf("cup is excluded: %v", err)
	}
	if ok, err := s.LightLink("/World/Key", "/World/Set/Table", true); !ok || err != nil {
		t.Fatalf("table casts shadows: %v", err)
	}
	if j, err := s.LightListJSON("/World", true); err != nil || j != `["/World/Set/Key"]` {
		t.Fatalf("light list: %q %v", j, err)
	}
	if ok, err := s.IsCollisionEnabled("/Physics/Props", "/Physics/Floor"); ok || err != nil {
		t.Fatalf("props and floor are filtered: %v", err)
	}
	if j, err := s.LuxPhysicsJSON(); err != nil || !strings.Contains(j, `"collision"`) {
		t.Fatalf("json: %v", err)
	}
}

func TestSkel(t *testing.T) {
	s, err := OpenComposedStage(filepath.Join("..", "..", "tests", "fixtures", "compose", "skel.usda"), true)
	if err != nil {
		t.Fatal(err)
	}
	defer s.Close()
	p, err := s.SkinnedPointsJSON("/R/D", 2)
	if err != nil || !strings.HasPrefix(p, "[[0,0,1],[0.91421356") {
		t.Fatalf("skinned: %q %v", p, err)
	}
	if j, err := s.SkinnedJSON("/R/G/C", 2); err != nil || !strings.Contains(j, `"transform":[`) {
		t.Fatalf("SkinnedJSON: %q %v", j, err)
	}
	if _, err := s.SkinnedJSON("/R/Skel", 0); err == nil {
		t.Fatal("SkinnedJSON: a skeleton is not skinned")
	}
	if _, err := s.SkinnedPointsJSON("/R/Skel", 0); err == nil {
		t.Fatal("skeleton reported as skinned")
	}
	if js, err := s.SkelJSON("0,2"); err != nil || !strings.Contains(js, "\"/R/Skel\"") {
		t.Fatal("skel json")
	}
}

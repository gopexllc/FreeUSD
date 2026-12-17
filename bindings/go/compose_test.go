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

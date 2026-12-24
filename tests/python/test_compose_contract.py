from __future__ import annotations

from pathlib import Path

import pytest

from freeusd.compose import SCHEMA_REGISTRY_VERSION, ComposedStage, convert_layer_file, schema_registry, usdc_file_version

FIXTURES = Path(__file__).resolve().parent.parent / "fixtures" / "compose"


@pytest.mark.parametrize("name", ["arcs", "relocate", "specifier", "order"])
def test_snapshot_matches_cross_language_contract(name: str) -> None:
    """Same snapshot as C `c_compose_contract`, Go and Rust (byte for byte)."""
    stage = ComposedStage.open(str(FIXTURES / f"{name}_root.usda"))
    expected = (FIXTURES / f"{name}_root.expected.json").read_text(encoding="utf-8")
    assert stage.to_json() == expected
    assert stage.errors() == []


def test_queries_and_conversion(tmp_path: Path) -> None:
    root = FIXTURES / "arcs_root.usda"
    stage = ComposedStage.open(str(root))
    assert stage.prim_paths()[0] == "/World"
    assert stage.specifier("/Base") == 2
    assert stage.specifier("/Nope") == -1
    assert stage.value_at_time_json("/World.fromSub", 20.0) == "5"
    assert stage.value_at_time_json("/World.nothing", 0.0) is None

    usdc = tmp_path / "arcs_root.usdc"
    convert_layer_file(str(root), str(usdc))
    back = tmp_path / "arcs_root.usda"
    convert_layer_file(str(usdc), str(back))
    assert back.read_text(encoding="utf-8").startswith("#usda 1.0")
    with pytest.raises(ValueError):
        convert_layer_file(str(root), str(tmp_path / "x.txt"))
    old = tmp_path / "old.usdc"
    convert_layer_file(str(root), str(old), "0.4.0")
    assert usdc_file_version(str(old)) == "0.4.0"
    assert usdc_file_version(str(usdc)) == "0.8.0"
    assert usdc_file_version(str(back)) is None
    with pytest.raises(RuntimeError):
        convert_layer_file(str(root), str(old), "0.3.0")


def test_schema_snapshot_and_queries() -> None:
    stage = ComposedStage.open(str(FIXTURES / "schema_root.usda"))
    expected = (FIXTURES / "schema_root.expected.json").read_text(encoding="utf-8")
    assert stage.to_json(schema=True) == expected
    assert stage.is_a("/World/Ground", "Gprim") is True
    assert stage.is_a("/World/Group", "Xformable") is False
    assert stage.is_a("/Nope", "Typed") is None
    assert stage.has_api("/World/Ground", "CollectionAPI:lights") is True
    assert stage.applied_api_schemas("/World/Ground") == ["CollectionAPI:lights", "MaterialBindingAPI"]
    assert "collection:lights:includes" in stage.property_names("/World/Ground")
    assert stage.value_or_fallback_json("/World/Ground.orientation", 0.0) == '"rightHanded"'
    assert stage.value_or_fallback_json("/World/Untyped.radius", 0.0) is None


def test_schema_registry() -> None:
    assert SCHEMA_REGISTRY_VERSION == "26.11"
    reg = schema_registry()
    by_name = {s["name"]: s for s in reg["schemas"]}
    mesh = by_name["Mesh"]
    assert mesh["base"] == "PointBased" and mesh["kind"] == "concreteTyped"
    scheme = next(p for p in mesh["properties"] if p["name"] == "subdivisionScheme")
    assert scheme["fallback"] == "catmullClark" and scheme["uniform"] is True


def test_collections_and_path_expressions() -> None:
    stage = ComposedStage.open(str(FIXTURES / "collection_root.usda"))
    assert stage.collection_paths("/World.collection:lights") == ["/World/Lights", "/World/Lights/Key"]
    assert stage.collection_includes("/World.collection:lights", "/World/Lights/Off") is False
    assert stage.match_path_expression("//{isa:Gprim}") == ["/World/Set/Floor"]
    assert stage.match_path_expression("Set/Chair.s*", anchor="/World", include_properties=True) == [
        "/World/Set/Chair.size"
    ]
    with pytest.raises(ValueError):
        stage.match_path_expression("/A &")

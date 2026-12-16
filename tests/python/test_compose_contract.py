from __future__ import annotations

from pathlib import Path

import pytest

from freeusd.compose import ComposedStage, convert_layer_file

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

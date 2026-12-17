"""Package-relative asset paths and saving layers as .usdc (same cases as the C contract)."""

from __future__ import annotations

from pathlib import Path

from freeusd import ar, io, sdf
from freeusd.compose import ComposedStage

FIXTURES = Path(__file__).resolve().parent.parent / "fixtures"
PACKAGE = str(FIXTURES / "parity_package.usdz")


def test_path_functions() -> None:
    assert ar.is_package_relative_path("a.usdz[b.usdz[c.usda]]")
    assert not ar.is_package_relative_path("a[b]c")
    assert ar.split_package_relative_path_outer("a.usdz[b.usdz[c.usda]]") == ("a.usdz", "b.usdz[c.usda]")
    assert ar.split_package_relative_path_inner("a.usdz[b.usdz[c.usda]]") == ("a.usdz[b.usdz]", "c.usda")
    assert ar.join_package_relative_path("a.usdz[b.usdz]", "c.usda") == "a.usdz[b.usdz[c.usda]]"
    assert ar.join_package_relative_path("a.usdz", "x[1].usda") == "a.usdz[x\\[1\\].usda]"
    assert ar.anchor_asset_path("../t.png", "/x/a.usdz[b.usdz[sub/c.usda]]") == "/x/a.usdz[b.usdz[t.png]]"


def test_read_packaged_files() -> None:
    assert ar.asset_exists(PACKAGE + "[textures/albedo.png]")
    assert not ar.asset_exists(PACKAGE + "[nope.png]")
    assert ar.read_asset(PACKAGE + "[root.usda]").startswith(b"#usda 1.0")
    assert ar.DefaultResolver(str(FIXTURES)).resolve("parity_package.usdz[root.usda]") == PACKAGE + "[root.usda]"


def test_save_layer_as_usdc(tmp_path: Path) -> None:
    layer = sdf.Layer.new_anonymous("pkg")
    assert io.load_from_file(PACKAGE + "[root.usda]", layer).ok
    out = tmp_path / "saved.usdc"
    assert io.save_to_file(str(out), layer).ok
    assert out.read_bytes()[:8] == b"PXR-USDC"
    assert io.save_to_crate(layer)[:8] == b"PXR-USDC"
    stage = ComposedStage.open(str(out))
    assert stage.value_at_time_json("/Asset.size", 0.0) == "2"
    assert not io.save_to_file(str(tmp_path / "x.usdz"), layer).ok

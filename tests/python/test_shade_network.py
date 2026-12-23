# SPDX-License-Identifier: MIT
"""UsdShade networks on the composed stage (expected values checked against OpenUSD, see docs/shading-networks.md)."""
import json
import os

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "shade_network.usda")


def test_shade_network():
    stage = ComposedStage.open(ROOT)
    assert stage.value_producing_attributes("/Looks/Mat/NG/Surf.inputs:roughness") == ["/Looks/Mat.inputs:rough"]
    assert stage.value_producing_attributes("/Looks/Mat/NG/Surf.inputs:roughness", True) == []
    assert stage.material_source("/Looks/Mat") == ("/Looks/Mat/NG/Surf", "surface")
    assert stage.material_source("/Looks/Mat", "surface", "ri") == ("/Looks/Mat/Ri", "out")
    assert stage.material_source("/Looks/Mat", "volume") is None
    assert stage.coord_sys_bindings("/World/Child") == [
        ("uv:binding", "/World/Child.coordSys:uv:binding", "/Frames/Proj"),
        ("proj:binding", "/World.coordSys:proj:binding", "/Frames/Proj"),
    ]
    data = json.loads(stage.shade_network_json(["", "ri"]))
    assert data["materials"]["/Looks/Mat"]["surface"]["ri"] == ["/Looks/Mat/Ri", "out", "Output"]

# SPDX-License-Identifier: MIT
"""UsdLux light linking and light lists, UsdPhysics collision groups (expected values checked against OpenUSD, see docs/lights-physics.md)."""
import json
import os

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "lux.usda")


def test_lux_physics():
    stage = ComposedStage.open(ROOT)
    assert stage.light_illuminates("/World/Key", "/World/Set/Table")
    assert not stage.light_illuminates("/World/Key", "/World/Set/Cup")
    assert not stage.light_shadows("/World/Key", "/World/Set")
    assert stage.light_shadows("/World/Key", "/World/Set/Table")
    assert stage.light_list("/World") == ["/World/Blocker", "/World/Key", "/World/Set/Lamp", "/World/Set/Sun"]
    assert stage.light_list("/World", True) == ["/World/Set/Key"]
    groups, enabled = stage.collision_group_table()
    assert groups[0] == "/Physics/Props" and len(enabled) == 5
    assert enabled[0] == [True, False, False, True, True]
    assert not stage.is_collision_enabled("/Physics/Debris", "/Physics/Dust")
    data = json.loads(stage.lux_physics_json())
    assert data["links"]["/World/Key"]["shadow"] == ["/World/Set/Table"]

# SPDX-License-Identifier: MIT
"""UsdRender settings specs on a composed stage (see docs/render-settings.md)."""
import json
import os

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "render.usda")


def test_render_settings():
    stage = ComposedStage.open(ROOT)
    assert stage.render_settings_path() == "/Render/Settings"
    data = json.loads(stage.render_settings_json())
    spec = data["specs"]["/Render/Settings"]
    assert [p["path"] for p in spec["products"]] == ["/Render/Beauty", "/Render/Depth"]
    assert spec["products"][0]["apertureSize"] == [36, 20.25]
    assert spec["products"][1]["resolution"] == [640, 480]
    assert [v["path"] for v in spec["renderVars"]] == ["/Render/Vars/Color", "/Render/Vars/Alpha"]
    assert spec["namespacedSettings"] == {"ri:hider:maxsamples": 64}
    assert json.loads(stage.render_settings_json(["arnold"]))["specs"]["/Render/Settings"]["namespacedSettings"] == {}

# SPDX-License-Identifier: MIT
"""Material binding resolution (expected values checked against OpenUSD, see docs/material-binding.md)."""
import json
import os

import pytest

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "material_binding.usda")


def test_bound_material():
    stage = ComposedStage.open(ROOT)
    assert stage.bound_material("/Root") == ("/Looks/M1", "/Root.material:binding")
    assert stage.bound_material("/Root/A") == ("/Looks/M3", "/Root.material:binding:collection:aa")
    assert stage.bound_material("/Root/A", "full") == ("/Looks/M4", "/Root.material:binding:collection:full:qq")
    assert stage.bound_material("/Root/E/F") == ("/Looks/M2", "/Root/E.material:binding")
    assert stage.bound_material("/Looks") is None
    with pytest.raises(KeyError):
        stage.bound_material("/Nope")
    data = json.loads(stage.material_bindings_json(["allPurpose", "preview"]))
    rec = {p["path"]: p["bindings"] for p in data["prims"]}
    assert rec["/Root/B/C"]["preview"]["material"] == "/Looks/M4"

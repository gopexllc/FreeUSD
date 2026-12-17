# SPDX-License-Identifier: MIT
"""UsdGeom transforms and bounds (expected values checked against OpenUSD)."""
import json
import os

import pytest

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "geom.usda")


def close(a, b):
    return all(abs(x - y) < 1e-6 for x, y in zip(a, b))


def test_bounds():
    stage = ComposedStage.open(ROOT)
    lo, hi = stage.world_bound("/W/C")
    assert close(lo, (-1, 0, 1)) and close(hi, (3, 4, 5))
    assert stage.world_bound("/W/G") is None
    assert stage.world_bound("/W/G", purposes=["default", "guide"]) is not None
    lo, hi = stage.world_bound("/W/X", 5)
    assert close(lo, (-1.4748737341529161, -0.47487373415291656, 2.5))
    with pytest.raises(KeyError):
        stage.world_bound("/Nope")


def test_transforms():
    stage = ComposedStage.open(ROOT)
    m, resets = stage.local_transform("/W/R")
    assert resets and m[14] == -10
    assert stage.local_to_world("/W/C")[12:15] == [1, 2, 3]
    data = json.loads(stage.geom_json(0))
    assert [p["path"] for p in data["prims"]][0] == "/W"

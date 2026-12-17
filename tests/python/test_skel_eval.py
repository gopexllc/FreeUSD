# SPDX-License-Identifier: MIT
"""UsdSkel evaluation on the composed stage (expected values checked against OpenUSD, see docs/skel-evaluation.md)."""
import os

from freeusd.compose import ComposedStage

ROOT = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose", "skel.usda")


def close(a, b):
    return all(abs(x - y) < 1e-5 for x, y in zip(a, b))


def test_skinning():
    stage = ComposedStage.open(ROOT)
    pts = stage.skinned_points("/R/M", 1)
    assert close(pts[1], (0.8535533547, 1.6035534143, -6))
    pts = stage.skinned_points("/R/D", 2)
    assert close(pts[0], (0, 0, 1)) and close(pts[1], (0.9142135624, 2.2071067812, 0))
    assert stage.skinned_points("/R/Skel") is None
    pose = stage.skeleton_pose("/R/Skel", 2)
    assert pose["joints"] == ["a", "a/b"] and abs(pose["skel"][1][13] - 2) < 1e-9
    assert '"/R/D"' in stage.skel_json([0, 2])

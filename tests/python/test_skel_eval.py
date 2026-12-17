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
    n = stage.skinned_normals("/R/G/N", 2)
    assert abs(n[2][0] + 0.70710678) < 1e-6 and abs(n[2][1] - 0.70710678) < 1e-6
    lo, hi = stage.skinned_extent("/R/G/N", 2)
    assert abs(lo[0] + 1) < 1e-6 and abs(hi[1] - 2) < 1e-6
    xf = stage.skinned_transform("/R/G/C", 2)
    assert abs(xf[12] - 2) < 1e-9 and abs(xf[13] - 2) < 1e-9
    assert stage.is_skinning_target("/R/G/K") and not stage.is_skinning_target("/R/G/K/Under")
    assert '"transform":[' in stage.skinned_json("/R/G/C", 2)
    assert stage.skinned_json("/R/Skel") is None
    pose = stage.skeleton_pose("/R/Skel", 2)
    assert pose["joints"] == ["a", "a/b"] and abs(pose["skel"][1][13] - 2) < 1e-9
    assert '"/R/D"' in stage.skel_json([0, 2])

# SPDX-License-Identifier: MIT
"""Payload load rules and population masks (expected values checked against OpenUSD)."""
import os

import pytest

from freeusd.compose import ComposedStage

FIXTURES = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose")
ROOT = os.path.join(FIXTURES, "payload_root.usda")


def test_load_rules_and_mask():
    stage = ComposedStage.open_with_load_rules(ROOT, [("/", "none"), ("/C/D", "all")], ["/A", "/C"])
    assert stage.prim_paths() == ["/A", "/C", "/C/D", "/C/D/Kid", "/C/E"]
    assert stage.is_loaded("/A") is False and stage.has_payload("/A") is True
    assert stage.is_loaded("/C/D") is True and stage.has_payload("/C/D") is True
    assert stage.is_loaded("/B") is None


def test_default_loads_everything():
    stage = ComposedStage.open_with_load_rules(ROOT)
    assert "/B/Kid" in stage.prim_paths()
    assert stage.is_loaded("/B") is True


def test_bad_rule():
    with pytest.raises(ValueError):
        ComposedStage.open_with_load_rules(ROOT, [("/A", "sometimes")])

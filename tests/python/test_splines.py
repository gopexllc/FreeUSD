# SPDX-License-Identifier: MIT
"""Animation splines: parsing, evaluation and value resolution (values checked against OpenUSD)."""
import json
import os

from freeusd.compose import ComposedStage, _compose, evaluate_spline

FIXTURES = os.path.join(os.path.dirname(__file__), "..", "fixtures", "compose")

CONTRACT = '{"curveType":"bezier","preExtrapolation":"held","preSlope":0,"postExtrapolation":"held","postSlope":0,"innerLoop":null,"knots":[{"time":0,"value":0,"preValue":null,"interpolation":"linear","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"},{"time":10,"value":10,"preValue":null,"interpolation":"held","preWidth":0,"preSlope":0,"postWidth":0,"postSlope":0,"preAlgorithm":"none","postAlgorithm":"none"}],"values":[5,0]}'


def test_spline_json_contract():
    assert _compose.evaluate_spline_json("double", "{ 0: 0; post linear, 10: 10 }", [5, -1]) == CONTRACT


def test_evaluate_spline():
    r = evaluate_spline("double", "{ bezier, pre: linear, post: linear, 0: 1; pre (1, 5); post curve (1, 7), "
                        "2: 3; pre (1, 11); post curve (1, 13) }", [-1, 0, 1, 2, 3])
    assert r["curveType"] == "bezier"
    assert [k["time"] for k in r["knots"]] == [0, 2]
    assert r["values"] == [-6, 1, 0.5, 3, 14]
    assert evaluate_spline("double", "{ post: none, 0: 1 }", [0, 1])["values"] == [None, None]
    assert "error" in evaluate_spline("double", "{ 0: }", [0])
    # Automatic tangents (USDA 1.1): slope 0 at extremes, blended elsewhere.
    ae = evaluate_spline("double", "{ 0: 0; post curve, 1: 1; pre (1, 0, autoEase); post curve (1, 0, autoEase), 3: 2 }", [])
    assert abs(ae["knots"][1]["postSlope"] - 43 / 54) < 1e-12
    assert ae["knots"][1]["postAlgorithm"] == "autoEase"


def test_composed_spline_values():
    stage = ComposedStage.open(os.path.join(FIXTURES, "splines.usda"))
    want = {"/P.a": [-6, 1, 0.5, 3, 14], "/P.r": [2, 0, 2, 3, 0], "/P.d2": [0, 1, 2, 4, 4]}
    for path, values in want.items():
        got = [json.loads(stage.value_at_time_json(path, t)) for t in [-1, 0, 1, 2, 3]]
        assert got == values, path

"""Variable expressions (same cases as the C contract and the other bindings)."""

from __future__ import annotations

from pathlib import Path

from freeusd.compose import ComposedStage, evaluate_variable_expression

FIXTURES = Path(__file__).resolve().parent.parent / "fixtures" / "compose"


def test_evaluate() -> None:
    v = '{ string A = "x"\n int64 N = 2\n string[] L = ["a", "b"] }'
    assert evaluate_variable_expression('`"${A}/f"`', v) == {"value": "x/f", "errors": []}
    assert evaluate_variable_expression("`${N}`", v)["value"] == 2
    assert evaluate_variable_expression("`at(${L}, -1)`", v)["value"] == "b"
    assert evaluate_variable_expression('`if(eq(${A}, "x"), [1, 2], [3])`', v)["value"] == [1, 2]
    r = evaluate_variable_expression("`${Z}`", v)
    assert r["value"] is None and r["errors"]


def test_stage() -> None:
    stage = ComposedStage.open(str(FIXTURES / "expr_root.usda"))
    assert stage.value_at_time_json("/P.c", 0.0) == "1"
    assert stage.value_at_time_json("/P.leaf", 0.0) == "1"
    assert stage.evaluated_value_at_time_json("/P.model", 0.0) == '"chair_high.usdc"'
    assert stage.evaluated_value_at_time_json("/P.tex", 0.0) == '"textures/chair.png"'

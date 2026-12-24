"""Spec-driven composition engine and layer format conversion."""

from __future__ import annotations

import importlib

_compose = importlib.import_module("freeusd._native").compose

ComposedStage = _compose.ComposedStage
StageEditor = _compose.StageEditor
convert_layer_file = _compose.convert_layer_file
usdc_file_version = _compose.usdc_file_version
SCHEMA_REGISTRY_VERSION: str = _compose.SCHEMA_REGISTRY_VERSION


def evaluate_variable_expression(expression: str, variables_usda: str = "") -> dict:
    """Evaluate a variable expression such as '`"${A}/x.usda"`'.

    ``variables_usda`` is a USDA dictionary, for example '{ string A = "x" int64 N = 2 }'.
    Returns {"value": ..., "errors": [...]}; value is None when there are errors.
    """
    import json

    return json.loads(_compose.evaluate_variable_expression_json(expression, variables_usda))


def evaluate_spline(type_name: str, spline_usda: str, times) -> dict:
    """Parse spline text (the ``{ ... }`` after ``.spline =``) and evaluate it at ``times``.

    ``type_name`` is the attribute type: double, float, half or timecode. Returns the parsed
    spline (curveType, extrapolation, innerLoop, knots) and "values" (None where the spline
    has no value).
    """
    import json

    return json.loads(_compose.evaluate_spline_json(type_name, spline_usda, [float(t) for t in times]))


def schema_registry() -> dict:
    """The OpenUSD v26.11 schema registry (typed and API schemas with their properties)."""
    import json

    return json.loads(_compose.schema_registry_json())

__all__ = [
    "ComposedStage",
    "SCHEMA_REGISTRY_VERSION",
    "StageEditor",
    "convert_layer_file",
    "usdc_file_version",
    "evaluate_spline",
    "evaluate_variable_expression",
    "schema_registry",
]

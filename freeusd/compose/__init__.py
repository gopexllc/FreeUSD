"""Spec-driven composition engine and layer format conversion."""

from __future__ import annotations

import importlib

_compose = importlib.import_module("freeusd._native").compose

ComposedStage = _compose.ComposedStage
convert_layer_file = _compose.convert_layer_file
SCHEMA_REGISTRY_VERSION: str = _compose.SCHEMA_REGISTRY_VERSION


def schema_registry() -> dict:
    """The OpenUSD v26.11 schema registry (typed and API schemas with their properties)."""
    import json

    return json.loads(_compose.schema_registry_json())

__all__ = ["ComposedStage", "SCHEMA_REGISTRY_VERSION", "convert_layer_file", "schema_registry"]

"""Spec-driven composition engine and layer format conversion."""

from __future__ import annotations

import importlib

_compose = importlib.import_module("freeusd._native").compose

ComposedStage = _compose.ComposedStage
convert_layer_file = _compose.convert_layer_file

__all__ = ["ComposedStage", "convert_layer_file"]

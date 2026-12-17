"""Ar-shaped asset resolution."""

from __future__ import annotations

import importlib

_ar = importlib.import_module("freeusd._native").ar

DefaultResolver = _ar.DefaultResolver
ResolvedPath = _ar.ResolvedPath
is_package_relative_path = _ar.is_package_relative_path
join_package_relative_path = _ar.join_package_relative_path
split_package_relative_path_outer = _ar.split_package_relative_path_outer
split_package_relative_path_inner = _ar.split_package_relative_path_inner
anchor_asset_path = _ar.anchor_asset_path
asset_exists = _ar.asset_exists
read_asset = _ar.read_asset

__all__ = [
    "DefaultResolver",
    "ResolvedPath",
    "anchor_asset_path",
    "asset_exists",
    "is_package_relative_path",
    "join_package_relative_path",
    "read_asset",
    "split_package_relative_path_inner",
    "split_package_relative_path_outer",
]

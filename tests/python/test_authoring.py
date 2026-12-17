# SPDX-License-Identifier: MIT
"""Stage authoring with StageEditor (behavior checked against OpenUSD, see docs/authoring.md)."""
import json

import pytest

from freeusd.compose import ComposedStage, StageEditor


def test_author_and_save(tmp_path):
    sub = tmp_path / "sub.usda"
    sub.write_text("#usda 1.0\n")
    root = tmp_path / "root.usda"
    ed = StageEditor.create_new(str(root))
    ed.add_sublayer("./sub.usda")
    ed.define_prim("/World/Box", "Cube")
    ed.set("/World/Box.size", "2")
    ed.set("/World/Box.size", "3", time=10)
    ed.create_attribute("/World.tag", "token", custom=True, uniform=True)
    ed.set("/World.tag", '"x"')
    ed.create_relationship("/World.r")
    ed.add_target("/World.r", "/World/Box")
    ed.apply_api_schema("/World", "GeomModelAPI")
    ed.add_variant("/World", "look", "red")
    ed.set_variant_selection("/World", "look", "red")
    ed.set_edit_variant("/World", "look", "red")
    ed.define_prim("/World/V", "Sphere")
    ed.set_edit_variant()
    ed.set_edit_target(str(sub))
    ed.set_metadata("/World", "kind", '"component"')
    text = ed.export_usda()
    assert 'def Cube "Box"' in text and "custom uniform token tag" in text
    assert "prepend apiSchemas" in text and "prepend rel r = </World/Box>" in text
    assert 'kind = "component"' in ed.export_usda(str(sub))
    snap = json.loads(ed.to_json())
    assert "/World/V" in [p["path"] for p in snap["prims"]]
    ed.save()

    stage = ComposedStage.open(str(root))
    assert stage.value_at_time_json("/World/Box.size", 0) == "3"  # samples win over the default
    assert stage.value_at_time_json("/World/Box.size", 10) == "3"
    assert "/World/V" in stage.prim_paths()


def test_errors(tmp_path):
    root = tmp_path / "root.usda"
    ed = StageEditor.create_new(str(root))
    with pytest.raises(ValueError):
        ed.apply(["nope"])
    with pytest.raises(ValueError):
        ed.set("/Missing.attr", "1")
    with pytest.raises(ValueError):
        ed.add_target("/A.r", "/B", position="middle")
    ed.clear("/Missing.attr")  # nothing authored: like OpenUSD, not an error

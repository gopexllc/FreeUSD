# Stage authoring (edit targets that write)

`freeusd::compose::StageEditor` (`include/freeusd/compose/edit.hpp`) opens a stage, writes
opinions into one layer of its root layer stack (the edit target), recomposes after each edit
and saves the edited layers. The rules for what gets written follow OpenUSD 26.11, checked as a
black box by `scripts/edit_openusd_conformance.py`: random edit scripts are run through both
libraries and the saved layers must be identical. No OpenUSD output or source is stored in
this repository.

## Using it

C++:

```cpp
auto ed = freeusd::compose::StageEditor::Open("shot.usda");
ed->Apply({"target", "anim.usda"});
ed->Apply({"define", "/World/Ball", "Sphere"});
ed->Apply({"setat", "/World/Ball.radius", "10", "2.5"});
ed->Save();
```

Every binding exposes the same commands:

| Language | Open | Run a command | Other |
| --- | --- | --- | --- |
| C | `freeusd_stage_editor_open_utf8`, `freeusd_stage_editor_create_new_utf8` | `freeusd_stage_editor_apply_utf8(ed, words, n)` | `_export_usda_utf8`, `_to_json_utf8`, `_save`, `_free` |
| Python | `StageEditor.open`, `StageEditor.create_new` | `apply([...])` or named methods (`define_prim`, `set`, `add_arc`, ...) | `export_usda`, `to_json`, `save` |
| Go | `OpenStageEditor`, `NewStageEditor` | `Apply(words...)` | `ExportUSDA`, `JSON`, `Save`, `Close` |
| Rust | `StageEditor::open`, `StageEditor::create_new` | `apply(&[...])` | `export_usda`, `to_json`, `save` |
| D | `StageEditor.open`, `StageEditor.createNew` | `apply(words...)` | `exportUsda`, `toJson`, `save` |

The command-line tool `freeusd_edit script.tsv` runs a script with one tab-separated command
per line, plus `open <root>` and `new <root>` to start.

## Commands

| Command | Effect |
| --- | --- |
| `target <layer>` | Edit a layer of the root layer stack (path as written in `subLayers`, or resolved). |
| `variant <prim> <set> <name>` / `novariant` | Edit inside a variant of the target layer, or stop. |
| `define <path> [type]` | Make the prim defined: undefined ancestors become `def` with no type. |
| `over <path>` | Author an `over`, unless the prim is already on the stage. |
| `class <path>` | Author a `class`, unless the prim is already a class. |
| `remove <path>` | Remove the prim spec and everything below it from the target. |
| `attr <path> <type> <custom 0/1> <uniform 0/1>` | Create an attribute spec. |
| `set <path> <value>` / `setat <path> <time> <value>` | Author a default or a time sample (USDA value text). |
| `clear <path>` | Clear the default and time samples in the target. |
| `rel <path> <custom 0/1>` | Create a relationship spec. |
| `targets <path> [target ...]` | Set an explicit target or connection list. |
| `addtarget <path> <target> <pos>` | Add a target at a list position. |
| `meta <path> <field> <value>` | Set prim or property metadata (USDA value text). |
| `arc <prim> <kind> <item> <pos>` | Add `references`, `payload`, `inherits` or `specializes` (USDA item text, such as `@a.usda@</A> (offset = 2)`). |
| `api <prim> <schema>` | Apply an API schema (`Name` or `Name:instance`). |
| `addvariant <prim> <set> <name>` | Add a variant set and a variant. |
| `select <prim> <set> <name>` | Author a variant selection. |
| `sublayer <asset>` | Append a sublayer to the target layer. |
| `save` | Write the edited layers. |

`<pos>` is 0 front of prepend, 1 back of prepend, 2 front of append, 3 back of append.

## Rules that follow OpenUSD

- A property spec made where none exists copies its type, `custom` and variability from the
  composed property; when nothing is authored anywhere, from the prim's schemas (schema
  properties are not custom). A relationship that exists nowhere yet is custom.
- `define` of a prim that is already defined (it and its ancestors) with the same type, or
  with no type asked for, writes nothing.
- Adding a list item edits only the list it goes to: an item already there moves; a copy in
  the other list (prepend or append) stays.
- Adding a variant set always re-adds its name at the back of the prepended `variantSets`.
- Clearing an attribute or removing a prim that has no spec in the target is not an error.
- Edits inside a variant need that variant to be selected on the stage (OpenUSD refuses them
  otherwise; the conformance script selects it first).
- Uniform attributes keep `uniform` on their `.timeSamples`, `.connect` and list-op lines when
  exported to USDA, which OpenUSD needs to read them back.

Saving writes `.usda` as text, `.usdc` as crate and `.usd` in the format it was read in;
`.usdz` packages are read-only.

# Composition engine (`freeusd::compose`)

A prim-index composition engine written from the AOUSD Core Specification 1.0 (chapters on
composition, stage population and value resolution) on top of the spec-driven document model
shared with the USDA, USDC and USDZ code (`freeusd::usdc::CrateDocument`). It is separate from
the legacy `sdf::Layer` / `usd::Stage` model, which will move onto it in a later slice.

## What it does

- Layer stacks: sublayers with offset and scale, cycle and bad-scale errors, relocates.
- Arcs: local, inherits, variants, relocates, references, payloads (optional loading),
  specializes, with the strength order LIVRPS. Internal and external references, default
  prim targets, ancestral arcs, and implied class arcs across layer stacks.
- Cycles: a prim that inherits or references its own ancestor or descendant, reference loops,
  and arcs that come back to a site already on the chain are reported and cut off, never
  expanded.
- Variants: selections from the strongest opinion across the index, then fallbacks.
- Population: child order merged weak to strong with `primOrder` after each merge, root-stack
  relocates moving children, `active = false` stopping population, properties in dictionary
  order with the strongest `propertyOrder`.
- Value resolution: strongest opinion; dictionaries merged key by key; list-op fields composed
  into explicit lists; defaults and time samples with layer offsets; linear interpolation for
  floating types, slerp for quaternions, held values for the rest; value blocks.
- Paths: relationship targets and attribute connections mapped through each arc into stage
  namespace; targets outside an arc's scope are dropped.
- Specifier resolution (def, over, class).

## Tools

- `freeusd_composedump [--no-payloads] [--times a,b] [--opinions path] root.usda` prints the
  composed stage as JSON, or one prim's index and opinions.
- `scripts/compose_openusd_conformance.py` compares `freeusd_composedump` with a local OpenUSD
  used as a black box (never checked in), on random generated scenes (`--seeds N --first K`)
  or on the hand-written fixtures (`--fixtures tests/fixtures/compose`).
- `freeusd_stagediff [-v] FILE...` opens each file with the legacy `usd::Stage` and with the
  engine and reports, per file, prims, specifiers, active state, kind or type name and
  attribute values that differ.

## usd::Stage on the engine

`usd::Stage::OpenFromRootFile` (depth-first sublayers, the default) now keeps the root file's
path and, on first use, opens the same file with the engine. While no layer of the stage has
been edited in memory (`sdf::Layer::Revision()` is unchanged), these reads come from the engine:

- `ResolvePrimSpecifierKind`: fixes `class` leaking through `inherits` / `specializes` (OpenUSD
  reports such prims as `def`).
- `ReadFieldAtEvaluatedTime`: values the legacy `vt::Value` can hold, converted to the shapes the
  legacy USDA parser produces. Attributes with connections still use the legacy path, which
  follows them.

Everything else, stages built in memory, stages that were edited, and files the engine cannot
open (16 legacy fixtures use syntax OpenUSD also rejects, such as unquoted tokens) keep the
legacy behavior. On the 39 legacy parity fixtures the engine opens, `freeusd_stagediff` reports
no differences.

## Behavior that differs from the specification text

Observed OpenUSD behavior was followed where the specification's pseudo code differs:

- Reordering (`reorder nameChildren`, `primOrder`): the named children present are placed, in
  the order's sequence, where the first of them stood; other children keep their places. The
  pseudo code would move them to the front.
- Specifier: a `class` opinion counts only when it does not come through a direct inherit
  (an inherit arc authored on the prim itself, or anything below one); `def` opinions always
  count.
- Path maps: a pair never maps into a region that a deeper pair of the same map targets, which
  keeps every map one-to-one.

## Instancing

Follows OpenUSD's observable behavior (the spec leaves instancing to the runtime):

- A prim is an instance when it is `instanceable` and its prim index has at least one arc
  introduced at the prim itself (not copied from an ancestor) whose subtree brings in specs.
- Instances with the same key share a prototype `/__Prototype_N`. The key is those arcs (type,
  target site, time offset) plus every authored variant selection, even for variant sets the
  prim does not have. Prototype numbering is not part of the contract; OpenUSD's is not stable.
- An instance keeps its own local opinions but has no children. A prototype root is a `def`
  with no properties, metadata or variants; its children come only from the arcs that made it
  an instance.
- Inside a prototype the instance's local opinions, arcs those opinions author on descendants,
  and arcs copied down from the instance's ancestors do not contribute. Nested instances get
  their own prototypes after the stage namespace.
- Paths below an instance (instance proxies) resolve through the prototype:
  `ComposedStage::GetPrim` and value reads fall back to `ProxyToPrototype`.

## Status

- Hand-written fixtures in `tests/fixtures/compose`: 7 of 7 match OpenUSD
  (`tests/compose_stage_test.cpp` checks them without OpenUSD).
- Random generated scenes (sublayers with offsets, every arc type, variants, cycles, nested
  namespaces): 292 of 299 match OpenUSD on seeds 0 to 299 (one more is rejected by OpenUSD).
  The script runs OpenUSD in a child process with a 120 second limit per scene, so a scene that
  never finishes (seed 5269 runs away in both libraries) is skipped instead of stalling the run.
- Specializes are moved to the root of the prim index the way OpenUSD does it: a specialize
  found below the root leaves an inert placeholder and its subtree moves to a copy at the root;
  implied class arcs carry whole class trees (a class arc below an implied class node is implied
  below that node, also when it hangs deeper, for example inside a variant of a class node,
  where it is implied below the matching node of the class node's counterpart); root specializes are ordered by the arc they stand for, implied (stronger
  layer stack) copies first.
- Known gaps behind the remaining 7: implied class arcs that are cycles for a prim but not for
  its namespace children, deeply nested implied arcs, and OpenUSD culling arcs whose whole
  subtree has no specs, which can change what namespace descendants see.
- Instancing (`--instancing` in the conformance script adds `instanceable = true` to random
  prims): 56 of 60 random scenes match OpenUSD on seeds 0 to 59, including prototype sharing,
  nested instances and instance proxies. Two of the four misses are the composition gaps above;
  the other two are instances nested two prototypes deep.
- Collections and path expressions: see [collections.md](collections.md).
- Value clips: see [value-clips.md](value-clips.md).
- Splines: see [splines.md](splines.md).
- Not yet: population masks; routing the rest of
  `usd::Stage` (prim listing, metadata, edits) and the schema helpers through the engine.

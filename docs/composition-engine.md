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

## Status

- Hand-written fixtures in `tests/fixtures/compose`: 5 of 5 match OpenUSD
  (`tests/compose_stage_test.cpp` checks them without OpenUSD).
- Random generated scenes (sublayers with offsets, every arc type, variants, cycles, nested
  namespaces): 191 of 199 match OpenUSD on seeds 0 to 199.
- Known gaps behind the remaining 8: specializes reached through references are not yet moved
  to the root of the index the way OpenUSD orders them, implied class arcs in deeply nested
  graphs, and OpenUSD culling arcs whose whole subtree has no specs, which can change what
  namespace descendants see.
- Not yet: instancing, value clips, splines, population masks, collections, and the switch of
  `usd::Stage` and the schemas onto this engine.

# Value clips

`freeusd::compose` resolves attribute values and time samples through value clips (the `clips`
and `clipSets` prim metadata). Written from the public value clips documentation; where it is
silent, behavior was settled by comparing against OpenUSD 26.11 used only as a local black box
(`scripts/clips_openusd_conformance.py`). No OpenUSD output is stored.

## Behavior

- A clip set on a prim applies to the prim and its descendants: the attribute is looked up in
  each clip layer at `primPath` plus the path below the prim that authored the clips.
- Strength: a clip set is consulted right after the layer that anchors it (the strongest layer
  of the layer stack that authors that set), so stronger layers win and weaker layers lose.
  Several sets on one prim follow `clipSets`; without it, sets are ordered by name. The nearest
  prim's set of a given name wins over an ancestor's.
- Clips give time samples only. When some clip in a set has time samples for an attribute,
  the set owns that attribute: where the active clip has no samples the value is blocked
  (weaker opinions do not show through). Attributes no clip has samples for fall through.
- `active` picks the clip by stage time (before the first entry, the first clip). `times` maps
  stage time to clip time piecewise linearly, held at both ends; two entries at one time make a
  jump, and at the jump time (and before the first time) the later entry applies.
- Time samples: every `times` and `active` time, the left side of each jump (the jump time
  minus 4.44e-9, as OpenUSD reports it), and each clip's own samples mapped back into its active
  interval.
- Values at a time sample come from the active clip at the mapped time (with the clip's own
  interpolation); between samples, values are interpolated linearly in stage time from those
  sample values.
- Template clips (`templateAssetPath` with `#` digits, `templateStartTime`, `templateEndTime`,
  `templateStride`, `templateActiveOffset`) expand into asset paths, `active` and `times`.
  As in OpenUSD, `templateAssetPath` must be a string; an asset-valued one voids the set.
- Layer offsets on the anchoring layer apply to `active` and `times`.

## Status

- 200 of 200 random scenes match OpenUSD (values at 22 stage times and time sample lists for
  five attributes, with stronger and weaker sublayers, layer offsets, 1 to 3 clips per set, up
  to 2 sets, `clipSets` ordering, jumps and template clips).
- Not covered yet: clip manifests (`manifestAssetPath`), `interpolateMissingClipValues`, clip
  sets reached through references or payloads (implemented the same way as local ones, but
  not checked against OpenUSD), and clips on the `usd::Stage` legacy path for edited layers.

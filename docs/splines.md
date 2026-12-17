# Animation Splines

FreeUSD reads, writes and evaluates animation splines: attribute values authored as cubic
curves of time (`double x.spline = { ... }` in USDA, a spline blob in USDC). The data model,
text syntax, crate encoding and evaluation follow the AOUSD Core Specification sections
7.4.2.4, 12.5.3, 16.2.13 and 16.3.10.33. Where the specification leaves details open, behavior
follows OpenUSD v26.11, observed only as a black box by
[`scripts/spline_openusd_conformance.py`](../scripts/spline_openusd_conformance.py).

## Where it lives

| Piece | Code |
| --- | --- |
| Data model (`Spline`, `SplineKnot`), crate blob decode and encode, evaluation, automatic tangents | `include/freeusd/usdc/spline.hpp`, `src/usdc/spline.cpp` |
| USDA parsing (`.spline = { ... }`) | `src/usdc/usdaImport.cpp` |
| USDA writing | `src/usdc/usdaExport.cpp` (`FormatSplineText`) |
| Value resolution on a composed stage | `src/compose/stage.cpp` (`ResolveAtTime`) |
| C ABI | `freeusd_spline_evaluate_json_utf8`; composed values through `freeusd_composed_stage_value_at_time_json_utf8` |
| Bindings | Python `freeusd.compose.evaluate_spline`, Go `EvaluateSplineJSON`, Rust `evaluate_spline_json`, D `evaluateSplineJson` |

## Value resolution

- In each layer, time samples win over a spline, and a spline wins over a default. A spline in a
  stronger layer hides weaker defaults and time samples.
- Splines give no value at the default time (`Get()` without a time) and no time samples.
- Layer offsets map the evaluation time; for `timecode` splines they also map the values.
- Value types: `double`, `float`, `half` and `timecode`. Float and half splines evaluate in
  double precision and round the result.

## Evaluation rules

- Segments: `held` keeps the knot value, `linear` interpolates to the next knot (its pre-value
  when the next knot is dual-valued), `curve` is a cubic Bezier (tangent widths and slopes) or
  Hermite (slopes only; widths are a third of the segment), `none` has no value. A knot that
  starts a `none` segment has no value at its own time either.
- Regressive Bezier segments (tangents long enough for time to run backwards) are evaluated
  with both tangent widths shrunk by the same factor until the segment is a function of time.
  OpenUSD stops just short of the limit; FreeUSD uses the exact limit scaled by `1 - 1e-5`,
  which agrees with OpenUSD to about 1e-4 relative on such segments and exactly elsewhere.
- At or after the last knot, and before the first knot, the extrapolation decides: `none`,
  `held`, `linear` (the slope of the edge segment; zero for held segments and dual-valued edge
  knots), `sloped(s)`, and the looping modes over the whole knot range. `loop repeat` offsets
  each copy by the last value minus the first value after the knots, and by the difference of
  the pre-values before them. `loop oscillate` reads reversed copies from the other side.
- Inner loops (`loop: (start, end, preLoops, postLoops, valueOffset)`) copy the prototype
  region `[start, end)` before and after itself, each copy offset in value, closed by a copy of
  the start knot; knots inside the copied regions are hidden. Inner loops are deprecated in
  OpenUSD, and OpenUSD 26.11 reports no value at some times inside them that the specification
  gives one for; the conformance script reports them separately and does not fail on them.
- Automatic tangents (`pre (w, s, autoEase)`, USDA 1.1) are computed when the spline is
  parsed: widths become a third of the neighboring segment, and the slope is zero at the ends,
  at dual-valued knots, next to value-block segments and at local extremes; elsewhere it blends
  the two neighboring segment slopes, weighted toward the shorter segment, and is limited to
  three times the smaller of them so that the curve does not overshoot. A side with no
  neighboring knot keeps its authored tangent. `custom` marks a hand-set tangent.

## Text and crate formats

- Parsing follows OpenUSD where the grammar allows several readings: a single tangent number is
  the slope (the width becomes 0), two numbers are `(width, slope)`, the first knot authored at
  a time wins, the last item of a kind wins within a knot, and a knot's custom data is dropped
  when a `pre` or `post` item follows it.
- Writing matches OpenUSD's text: the curve type line only for Hermite splines or Bezier
  splines with a curve segment, held extrapolation omitted, the pre tangent only on the first
  knot and after curve segments, post tangents only on curve segments, custom data inline with
  sorted keys, and `half` and `timecode` numbers with six significant digits. Splines with
  tangent algorithms make the layer USDA 1.1.
- Crate blobs are decoded into knots and written back byte for byte. Blob version 1 is the
  Core Specification layout, version 2 adds a tangent-algorithm byte per knot (crate 0.13.0)
  and version 3 marks time-valued splines (crate 0.15.0). FreeUSD reads crate files up to
  0.15.0 and writes the lowest version a document needs.

## Conformance

`python3 scripts/spline_openusd_conformance.py build --seeds 300` writes random splines (both
curve types, all four value types, every interpolation and extrapolation mode, dual values,
regressive tangents, tangent algorithms, custom data, inner loops), some through a sublayer
with a layer offset, and compares:

| Check | Result (seeds 500 to 799) |
| --- | --- |
| Values at 39 times per spline, against `Attribute.Get(time)` | 300 of 300 layers match |
| `.spline` text after USDA to USDC to USDA, against `Layer.ExportToString()` | 300 of 300 |
| OpenUSD's `.usdc` read by FreeUSD | 300 of 300 |
| FreeUSD's `.usdc` read by OpenUSD | 300 of 300 |
| Splines with inner loops (informational) | 323 of 400 match at every time |

Layer offsets in the generator use scales that map times exactly: when a stage time maps onto
a knot or a loop boundary only after rounding, OpenUSD and FreeUSD can pick different sides of
it.

## Not yet

- Spline editing helpers (OpenUSD's breakdown, regression-preventing authoring modes, baking
  loops into knots). Reading works everywhere values are resolved through the engine,
  including `usd::Stage` attribute reads at a time.

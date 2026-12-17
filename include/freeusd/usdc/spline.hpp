#pragma once
/* SPDX-License-Identifier: MIT */

// Animation splines: data model, crate blob codec, USDA text and evaluation.
//
// Clean-room implementation of AOUSD Core Specification 1.0, sections 7.4.2.4 (data model),
// 12.5.3 (evaluation), 16.2.13 (text syntax) and 16.3.10.33 (crate encoding). Where the
// specification leaves details open (text formatting, the evaluation of loops and value
// blocks at the edges), behavior follows OpenUSD v26.11 as observed through black-box
// checks (scripts/spline_openusd_conformance.py). See docs/splines.md.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "freeusd/export.hpp"
#include "freeusd/usdc/value.hpp"

namespace freeusd::usdc {

enum class SplineValueType : std::uint8_t { Double = 1, Float = 2, Half = 3 };

/// Extrapolation modes (7.4.2.4.4), numbered as in the crate encoding.
enum class SplineExtrap : std::uint8_t {
  ValueBlock = 0,
  Held = 1,
  Linear = 2,
  Sloped = 3,
  LoopRepeat = 4,
  LoopReset = 5,
  LoopOscillate = 6,
};

/// Interpolation modes for the segment after a knot (7.4.2.4.2).
enum class SplineInterp : std::uint8_t { ValueBlock = 0, Held = 1, Linear = 2, Curve = 3 };

/// Tangent algorithms (OpenUSD extension; text format 1.1, crate 0.13).
enum class SplineTangentAlgorithm : std::uint8_t { None = 0, Custom = 1, AutoEase = 2 };

struct SplineKnot {
  double time = 0;
  /// Values and slopes are kept as double; they are rounded to the spline's value type when
  /// parsed or decoded.
  double value = 0;
  double pre_value = 0;
  bool dual_valued = false;
  SplineInterp next_interp = SplineInterp::Held;
  double pre_width = 0;
  double post_width = 0;
  double pre_slope = 0;
  double post_slope = 0;
  SplineTangentAlgorithm pre_algorithm = SplineTangentAlgorithm::None;
  SplineTangentAlgorithm post_algorithm = SplineTangentAlgorithm::None;
  /// Per-knot custom data, or null.
  std::shared_ptr<Dictionary> custom_data;
};

struct Spline {
  SplineValueType value_type = SplineValueType::Double;
  /// Values are times (``timecode`` attributes): layer offsets apply to them.
  bool time_valued = false;
  bool hermite = false;
  SplineExtrap pre_extrap = SplineExtrap::Held;
  SplineExtrap post_extrap = SplineExtrap::Held;
  double pre_slope = 0;
  double post_slope = 0;
  bool has_inner_loop = false;
  double loop_start = 0;
  double loop_end = 0;
  std::int32_t num_pre_loops = 0;
  std::int32_t num_post_loops = 0;
  double loop_value_offset = 0;
  /// Sorted by time, times unique.
  std::vector<SplineKnot> knots;
};

/// Spline value type for an attribute type name (``double``, ``float``, ``half``,
/// ``timecode``); false for types that cannot hold a spline.
FREEUSD_API bool SplineValueTypeFor(const std::string& type_name, SplineValueType* out, bool* time_valued);

/// Decode a ``Splines`` value (crate blob plus per-knot custom data).
FREEUSD_API bool DecodeSpline(const Value& value, Spline* out, std::string* err = nullptr);

/// Encode \p spline as a ``Splines`` value. Knots are written in time order.
FREEUSD_API Value EncodeSpline(const Spline& spline);

/// USDA text for a spline value, from ``{`` to ``}``; \p depth is the indentation level of
/// the attribute line.
FREEUSD_API std::string FormatSplineText(const Spline& spline, int depth);

/// Whether the spline needs USDA 1.1 (tangent algorithms).
FREEUSD_API bool SplineNeedsUsda11(const Spline& spline);

/// Evaluate at \p time. Returns false where the spline has no value (no knots, value-block
/// segments or extrapolation). \p pre selects the value approached from earlier times.
FREEUSD_API bool EvaluateSpline(const Spline& spline, double time, double* out, bool pre = false);

/// Parse spline text (``{ ... }``, as after ``.spline =``) for an attribute of type
/// \p type_name and evaluate it at \p times. Returns JSON:
/// ``{"curveType", "preExtrapolation", "postExtrapolation", "innerLoop", "knots": [...],
/// "values": [...]}`` (``null`` where there is no value), or ``{"error": "..."}``.
FREEUSD_API std::string EvaluateSplineJson(const std::string& type_name, const std::string& spline_text,
                                           const std::vector<double>& times);

/// Round to the nearest IEEE binary16 value.
FREEUSD_API double RoundToHalf(double value);

/// Compute automatic tangents (``autoEase``) in place.
FREEUSD_API void UpdateSplineTangents(Spline* spline);

}  // namespace freeusd::usdc

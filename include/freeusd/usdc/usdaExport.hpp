#pragma once
/* SPDX-License-Identifier: MIT */

// Convert a decoded crate document to USDA text.
//
// This is how `.usdc` scenes reach `sdf::Layer` and `usd::Stage`: the crate document is
// rendered as USDA and loaded with the existing USDA reader, so both formats share one
// composition path. It is also a standalone "usdcat"-style conversion.

#include <string>

#include "freeusd/export.hpp"
#include "freeusd/usdc/reader.hpp"

namespace freeusd::usdc {

/// Render \p doc as a USDA document (1.0, or 1.1 when splines use tangent algorithms). Fields
/// that cannot be expressed (for example undecodable spline blobs) are skipped and listed in
/// \p skipped_out when it is non-null.
FREEUSD_API std::string ExportToUsda(const CrateDocument& doc, std::vector<std::string>* skipped_out = nullptr);

/// USDA literal for one value, e.g. ``(1, 2, 3)`` or ``[@a.png@, @b.png@]``.
FREEUSD_API std::string FormatUsdaValue(const Value& value);

/// USDA type name for a value, e.g. ``float3[]``; empty for composite types without one.
FREEUSD_API std::string UsdaTypeName(const Value& value);

}  // namespace freeusd::usdc

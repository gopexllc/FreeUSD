#pragma once
/* SPDX-License-Identifier: MIT */

// UsdGeom transforms and bounds on a composed stage (freeusd::compose::ComposedStage).
//
// Transforms: xformOpOrder with every OpenUSD v26.11 op type (translate, translateX/Y/Z, scale,
// scaleX/Y/Z, rotateX/Y/Z, the six packed Euler rotates, orient, transform), op suffixes,
// "!invert!" and "!resetXformStack!". Bounds: the OpenUSD bounding box cache rules (extents
// authored or computed for intrinsic shapes and point based prims, visibility, purpose, oriented
// boxes combined in the smaller of the two spaces). See docs/geom-bounds.md.

#include <array>
#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"
#include "freeusd/gf/matrix4d.hpp"

namespace freeusd::compose {

/// One xform op from xformOpOrder.
struct XformOp {
  std::string attr;     ///< Attribute name, for example "xformOp:rotateXYZ:pivot".
  std::string type;     ///< Op type, for example "rotateXYZ".
  bool invert = false;  ///< Listed with the "!invert!" prefix.
};

/// The ops a prim applies, after the last "!resetXformStack!" (set in \p resets).
FREEUSD_API std::vector<XformOp> OrderedXformOps(const ComposedStage& stage, const std::string& prim_path,
                                                  bool* resets = nullptr);

/// Local transform of a prim at \p time (identity for prims that are not Xformable). Row vectors:
/// a point p maps to p * M. Returns false and sets \p err when an op cannot be evaluated (the op
/// is then skipped).
FREEUSD_API bool ComputeLocalTransform(const ComposedStage& stage, const std::string& prim_path, double time,
                                       gf::Matrix4d* out, bool* resets = nullptr, std::string* err = nullptr);

/// Local-to-world transform: local transforms of the prim and its ancestors, stopping at a prim
/// that resets the transform stack.
FREEUSD_API gf::Matrix4d ComputeLocalToWorldTransform(const ComposedStage& stage, const std::string& prim_path,
                                                      double time);

/// An oriented box: an axis-aligned range in the space given by \p matrix.
struct OrientedBox {
  std::array<double, 3> min{1, 1, 1};
  std::array<double, 3> max{-1, -1, -1};
  gf::Matrix4d matrix = gf::Matrix4d::Identity();
  bool IsEmpty() const noexcept { return min[0] > max[0] || min[1] > max[1] || min[2] > max[2]; }
  /// The axis-aligned range that contains the box after its matrix.
  OrientedBox Aligned() const;
  /// Combine two boxes in the space (of the two) giving the smaller result.
  static OrientedBox Combine(const OrientedBox& a, const OrientedBox& b);
};

/// Extent of a boundable prim at \p time: the authored "extent", or one computed from the
/// prim's shape (Cube, Sphere, Cylinder, Cone, Capsule, Cylinder_1, Plane, point based prims,
/// Points widths, curve widths). False when there is none.
FREEUSD_API bool ComputeExtent(const ComposedStage& stage, const std::string& prim_path, double time,
                               std::array<double, 3>* min, std::array<double, 3>* max);

/// World-space bound of a prim and its descendants, counting prims whose computed purpose is in
/// \p purposes (OpenUSD's UsdGeomBBoxCache::ComputeWorldBound with useExtentsHint off).
FREEUSD_API OrientedBox ComputeWorldBound(const ComposedStage& stage, const std::string& prim_path, double time,
                                          const std::vector<std::string>& purposes = {"default"});

/// Bound in the prim's own space (its local transform not applied).
FREEUSD_API OrientedBox ComputeUntransformedBound(const ComposedStage& stage, const std::string& prim_path,
                                                  double time,
                                                  const std::vector<std::string>& purposes = {"default"});

/// Computed purpose ("default", "render", "proxy" or "guide") and visibility ("inherited" or
/// "invisible") of a prim.
FREEUSD_API std::string ComputePurpose(const ComposedStage& stage, const std::string& prim_path);
FREEUSD_API std::string ComputeVisibility(const ComposedStage& stage, const std::string& prim_path, double time);

/// JSON for every populated prim: {"prims": [{"path", "local", "world", "resets", "bound",
/// "purpose", "visibility"}]} at \p time, where "local" and "world" are 16 numbers (row major) and
/// "bound" is [[min], [max]] (the aligned world bound) or null. Used by freeusd_composedump --geom
/// and by the language bindings.
FREEUSD_API std::string GeomToJson(const ComposedStage& stage, double time,
                                   const std::vector<std::string>& purposes = {"default"});

}  // namespace freeusd::compose

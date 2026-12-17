#pragma once
/* SPDX-License-Identifier: MIT */

// UsdSkel evaluation on a composed stage (freeusd::compose::ComposedStage): joint transforms
// from a Skeleton and its SkelAnimation, blend shapes, linear blend skinning, and skinned points
// in the skinned prim's own space (what OpenUSD's skinning bake writes). Rules follow OpenUSD
// v26.11, see docs/skel-evaluation.md.

#include <array>
#include <string>
#include <vector>

#include "freeusd/compose/stage.hpp"
#include "freeusd/export.hpp"
#include "freeusd/gf/matrix4d.hpp"

namespace freeusd::compose {

/// Joint transforms of a Skeleton prim at \p time, in the Skeleton's joint order.
struct SkeletonPose {
  std::vector<std::string> joints;
  std::vector<gf::Matrix4d> local;     ///< Relative to the parent joint.
  std::vector<gf::Matrix4d> skel;      ///< In skeleton space (local times the parent's skel).
  std::vector<gf::Matrix4d> skinning;  ///< inverse(bind) times skel.
};

/// Joint transforms of \p skeleton_path at \p time. False (with \p err) when the skeleton has no
/// usable pose (no joints, or neither animation nor rest transforms cover a joint).
FREEUSD_API bool ComputeSkeletonPose(const ComposedStage& stage, const std::string& skeleton_path, double time,
                                     SkeletonPose* out, std::string* err = nullptr);

/// The Skeleton that skins \p prim_path (skel:skeleton on the prim or the closest ancestor that
/// has it, inside a SkelRoot), or empty.
FREEUSD_API std::string BoundSkeleton(const ComposedStage& stage, const std::string& prim_path);

/// True when \p prim_path is skinned: a boundable prim (not a Skeleton or SkelRoot) inside a
/// SkelRoot, with a bound skeleton and no boundable ancestor below the SkelRoot (OpenUSD skins
/// the first boundable prim on each path and nothing under it).
FREEUSD_API bool IsSkinningTarget(const ComposedStage& stage, const std::string& prim_path);

/// Points of a skinned point-based prim at \p time after blend shapes and skinning, in the
/// prim's own space. Joint influences, skinningMethod and geomBindTransform may be inherited
/// from an ancestor as constant primvars. False when the prim is not skinned or the data does not fit.
FREEUSD_API bool ComputeSkinnedPoints(const ComposedStage& stage, const std::string& prim_path, double time,
                                      std::vector<std::array<double, 3>>* out, std::string* err = nullptr);

/// The "normals" of a skinned point-based prim at \p time, skinned and in the prim's own space
/// (unit length). Vertex and varying normals use their point's influences, faceVarying ones
/// the influences of their face vertex's point.
FREEUSD_API bool ComputeSkinnedNormals(const ComposedStage& stage, const std::string& prim_path, double time,
                                       std::vector<std::array<double, 3>>* out, std::string* err = nullptr);

/// Extent of the skinned points in the prim's own space (padded by widths for Points and curves).
FREEUSD_API bool ComputeSkinnedExtent(const ComposedStage& stage, const std::string& prim_path, double time,
                                      std::array<double, 3>* min, std::array<double, 3>* max,
                                      std::string* err = nullptr);

/// For a prim with constant joint influences (rigid skinning, any boundable prim): its skinned
/// local-to-world transform, geomBindTransform times the blended joint transform times the
/// skeleton's local-to-world. This is the world transform OpenUSD's skinning bake gives the prim.
FREEUSD_API bool ComputeSkinnedTransform(const ComposedStage& stage, const std::string& prim_path, double time,
                                         gf::Matrix4d* out, std::string* err = nullptr);

/// Everything skinned about one prim at \p time, as JSON with the keys that apply:
/// {"points":[[x,y,z]...],"normals":[[x,y,z]...],"extent":[[min],[max]],"transform":[16 numbers]}.
/// Empty when the prim is not skinned.
FREEUSD_API std::string SkinnedPrimToJson(const ComposedStage& stage, const std::string& prim_path, double time);

/// Skeleton poses and the skinned results of every skeleton and skinned prim at \p times, as JSON:
/// {"skeletons":[{"path":...,"skel":{"<t>":[[16 numbers]...]}}],
///  "prims":[{"path":...,"points":{"<t>":[[x,y,z]...]},"normals":{...},"extent":{"<t>":[[min],[max]]},
///            "transform":{"<t>":[16 numbers]}}]}. Each map holds only the times that apply.
FREEUSD_API std::string SkelToJson(const ComposedStage& stage, const std::vector<double>& times);

}  // namespace freeusd::compose

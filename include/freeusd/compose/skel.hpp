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

/// Points of a skinned point-based prim at \p time after blend shapes and skinning, in the
/// prim's own space. False when the prim is not skinned or the data does not fit.
FREEUSD_API bool ComputeSkinnedPoints(const ComposedStage& stage, const std::string& prim_path, double time,
                                      std::vector<std::array<double, 3>>* out, std::string* err = nullptr);

/// Skeleton poses and skinned points of every skeleton and skinned prim at \p times, as JSON:
/// {"skeletons":[{"path":...,"skel":{"<t>":[[16 numbers]...]}}],"prims":[{"path":...,"points":{"<t>":[[x,y,z]...]}}]}.
FREEUSD_API std::string SkelToJson(const ComposedStage& stage, const std::vector<double>& times);

}  // namespace freeusd::compose

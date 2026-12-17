# UsdSkel evaluation

`include/freeusd/compose/skel.hpp` evaluates skeletal animation on a composed stage with the
rules of OpenUSD 26.11. The rules come from OpenUSD's public UsdSkel documentation and were
checked as a black box by `scripts/skel_openusd_conformance.py`: random rigs are evaluated by
both libraries and compared (500 of 500 match). No OpenUSD output or source is stored here.

## API

| Language | Skinned points of a prim | Skeleton pose | Everything as JSON |
| --- | --- | --- | --- |
| C++ | `ComputeSkinnedPoints` | `ComputeSkeletonPose` | `SkelToJson` |
| C | `freeusd_composed_stage_skinned_points_json_utf8` | | `freeusd_composed_stage_skel_json_utf8` |
| Python | `ComposedStage.skinned_points` | `skeleton_pose` | `skel_json` |
| Go | `SkinnedPointsJSON` | | `SkelJSON` |
| Rust | `skinned_points_json` | | `skel_json` |
| D | `skinnedPointsJson` | | `skelJson` |

`freeusd_composedump --skel 0,1,2 root.usda` prints the JSON.

Skinned points are in the prim's own space, the same values OpenUSD's skinning bake writes into
`points`. (For a rigidly deformed prim, constant joint influences, the bake changes the prim's
transform instead; FreeUSD still returns the deformed points in the unchanged prim space.)

## Rules

- The Skeleton comes from `skel:skeleton` on the prim or its closest ancestor inside a SkelRoot.
  `skel:joints` (also inherited) maps joint indices to the Skeleton's joint order.
- Joint local transforms: `restTransforms`, replaced joint by joint (matched by name) with the
  animation's translation, rotation and scale (scale, then rotate, then translate). Animated
  rotations interpolate by spherical interpolation.
- Skeleton-space transforms multiply each joint by its parent's (the parent is the closest
  listed ancestor path). Skinning transforms are `inverse(bindTransform) * skel`.
- Blend shapes run before skinning: each shape in `skel:blendShapes` takes the animation's
  weight of the same name. The shape's offsets (sparse with `pointIndices`) sit at weight 1, the
  rest shape at 0, and each `inbetweens:<name>` at its `weight` metadata; the weight blends the
  two neighbouring shapes, and the outermost pair extrapolates outside their range.
- Points go through `primvars:skel:geomBindTransform`, then the skinning:
  - classic linear: the weighted sum of the skinning transforms (weights are used as authored);
  - `dualQuaternion`: each skinning transform splits into a scale / shear part (by polar
    decomposition) and a rotation plus translation dual quaternion; scale / shear blends linearly
    and is applied first, but only when some joint has one; dual quaternions are aligned with the
    influence of the largest weight, blended and normalized.
- Constant joint influences apply the same influences to every point.
- The result goes from skeleton space to the prim's space with the Skeleton's local-to-world
  transform and the inverse of the prim's.

Not yet covered: skinned normals and transforms, extents of skinned prims, joint influences
inherited from ancestors as constant primvars.

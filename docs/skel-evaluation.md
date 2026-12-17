# UsdSkel evaluation

`include/freeusd/compose/skel.hpp` evaluates skeletal animation on a composed stage with the
rules of OpenUSD 26.11. The rules come from OpenUSD's public UsdSkel documentation and were
checked as a black box by `scripts/skel_openusd_conformance.py`: random rigs are evaluated by
both libraries and compared (500 of 500 match). No OpenUSD output or source is stored here.

## API

| Language | Skinned points of a prim | One prim, everything skinned | Skeleton pose | Whole stage as JSON |
| --- | --- | --- | --- | --- |
| C++ | `ComputeSkinnedPoints` | `ComputeSkinnedNormals`, `ComputeSkinnedExtent`, `ComputeSkinnedTransform`, `SkinnedPrimToJson` | `ComputeSkeletonPose` | `SkelToJson` |
| C | `freeusd_composed_stage_skinned_points_json_utf8` | `freeusd_composed_stage_skinned_json_utf8` | | `freeusd_composed_stage_skel_json_utf8` |
| Python | `ComposedStage.skinned_points` | `skinned_normals`, `skinned_extent`, `skinned_transform`, `skinned_json` | `skeleton_pose` | `skel_json` |
| Go | `SkinnedPointsJSON` | `SkinnedJSON` | | `SkelJSON` |
| Rust | `skinned_points_json` | `skinned_json` | | `skel_json` |
| D | `skinnedPointsJson` | `skinnedJson` | | `skelJson` |

`IsSkinningTarget` (Python `is_skinning_target`) says whether a prim is skinned at all. The
per-prim JSON has the keys that apply: `points`, `normals`, `extent` (`[[min],[max]]`) and, for
rigid skinning, `transform` (16 numbers).

`freeusd_composedump --skel 0,1,2 root.usda` prints the JSON.

Skinned points are in the prim's own space, the same values OpenUSD's skinning bake writes into
`points`. (For a rigidly deformed prim, constant joint influences, the bake changes the prim's
transform instead; FreeUSD still returns the deformed points in the unchanged prim space, and
`ComputeSkinnedTransform` gives the world transform the bake would produce.)

## Rules

- Skinned prims: the first boundable prim (a Gprim, PointInstancer and so on; not an Xform,
  Skeleton or SkelRoot) on each path below a SkelRoot. Nothing under a skinned prim is skinned
  on its own.
- Binding properties (`skel:skeleton`, `skel:joints`, the `primvars:skel:*` primvars,
  `skel:blendShapes`) only count on prims that have `SkelBindingAPI` applied.
- The Skeleton comes from `skel:skeleton` on the prim or its closest ancestor inside a SkelRoot.
  `skel:joints` (also inherited) maps joint indices to the Skeleton's joint order.
- `primvars:skel:jointIndices`, `jointWeights`, `skinningMethod` and `geomBindTransform` are the
  prim's own, or inherited from the closest ancestor inside the SkelRoot where they are constant
  (primvar inheritance). Indices and weights each come from wherever they are found.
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
    and is applied first, but only when some joint the prim uses (after `skel:joints`) has one,
    or always for rigid skinning; dual quaternions are aligned with the influence of the largest
    weight, blended and normalized.
- Constant joint influences apply the same influences to every point (rigid skinning). The
  skinned transform is `geomBindTransform` times the blended joint transform (classic linear:
  the weighted sum of the matrices, kept affine; dual quaternion: the blended scale / shear,
  rotation and translation) times the Skeleton's local-to-world.
- Normals (the `normals` attribute; OpenUSD's bake leaves `primvars:normals` alone) use the
  inverse transpose of each matrix. Vertex and varying normals take their point's influences,
  faceVarying normals the influences of their face vertex's point; other interpolations need
  constant influences. Classic linear: the weighted sum of each joint's normal matrix. Dual
  quaternion: the weighted sum of each joint's inverse-transposed scale / shear, then the blended
  rotation. Rigid prims' normals follow the skinned transform. Results are unit length.
- The extent is the box of the skinned points, padded by widths for Points and curves.
- The result goes from skeleton space to the prim's space with the Skeleton's local-to-world
  transform and the inverse of the prim's.

Known difference: dual quaternion normals on joints with scale or shear differ slightly from
OpenUSD (a few thousandths in direction); the random comparison checks those prims' points but
not their normals. All other results above match.

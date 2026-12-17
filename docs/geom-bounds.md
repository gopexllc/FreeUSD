# UsdGeom transforms and bounds on the composed stage

`include/freeusd/compose/geom.hpp` evaluates transforms and bounding boxes on a
`freeusd::compose::ComposedStage`. Behavior follows OpenUSD v26.11, observed as a black box (the
Core Specification 1.0 does not cover UsdGeom), and is checked against it by
`scripts/geom_openusd_conformance.py`: 500 of 500 random scenes match (local and local-to-world
transforms, world bounds for two purpose sets, computed purpose and visibility, at three times).

## Transforms

`ComputeLocalTransform` applies the ops in `xformOpOrder`. Every op type is supported:
`translate`, `translateX/Y/Z`, `scale`, `scaleX/Y/Z`, `rotateX/Y/Z`, the six packed Euler
rotations (`rotateXYZ` ... `rotateZYX`, degrees), `orient` (quaternion) and `transform`
(matrix4d), with any suffix (`xformOp:rotateX:pivot`) and any precision (double, float, half).

- Matrices are row major for row vectors: a point p maps to p * M. The op listed first is
  applied last.
- `!invert!` inverts an op. OpenUSD inverts the single-axis scale ops (`scaleX/Y/Z`) by negating
  the value rather than taking the reciprocal; FreeUSD does the same.
- `!resetXformStack!` drops the ops before it and stops `ComputeLocalToWorldTransform` from
  using the prim's ancestors.
- `orient` rotates about the direction of the quaternion's imaginary part by 2 acos(real). A
  quaternion that is not quite unit length (common with half storage) keeps its real part.
- Prims that are not Xformable (Scope, untyped prims) have the identity transform.

Value resolution changes that came with this work (they apply to every attribute):

- Quaternions interpolate with spherical interpolation computed in their own precision (half,
  float or double), without renormalizing the result.
- half, half2, half3 and half4 values are rounded to half after linear interpolation.

## Extents

`ComputeExtent` returns the authored `extent`, or computes one:

| Prim type | Extent |
| --- | --- |
| Cube | size / 2 on every axis |
| Sphere | radius |
| Cylinder, Cone | radius across, height / 2 along `axis` |
| Capsule | radius across, height / 2 + radius along `axis` |
| Cylinder_1 | the larger of radiusTop and radiusBottom across, height / 2 along `axis` |
| Plane | width / 2 and length / 2 in the plane, 0 along `axis` |
| Points | each point grown by its width / 2 (no extent when the widths count differs from the points count) |
| BasisCurves, NurbsCurves, HermiteCurves | points grown by the largest width / 2 |
| Other point based prims (Mesh, NurbsPatch, TetMesh) | points |

Capsule_1 has no computed extent yet: OpenUSD's result for it does not follow from its
documented shape, so an authored extent is needed.

## Bounds

`ComputeWorldBound(stage, path, time, purposes)` follows OpenUSD's bounding box cache with
`useExtentsHint` off:

1. A boundable prim (any Gprim, for example) contributes its extent with its local-to-world
   transform, if its computed purpose is in `purposes`. Its children are not visited.
2. Otherwise its children are visited, skipping inactive and unloaded prims, invisible prims
   (with their subtrees), and everything below a prim that is not defined (an over, or a prim
   under an over). Instances are followed into their prototypes.
3. A single contributing prim keeps its oriented box. Several are each aligned to the world axes
   and unioned.

The prim the bound is asked for is not checked for visibility. Computed purpose is the prim's
own authored purpose, or else the nearest ancestor's authored purpose, or else "default".
`OrientedBox::Aligned()` gives the world-aligned range.

## Bindings

| Layer | Calls |
| --- | --- |
| C | `freeusd_composed_stage_local_transform`, `_local_to_world`, `_world_bound`, `_geom_json_utf8` |
| Python | `ComposedStage.local_transform`, `local_to_world`, `world_bound`, `geom_json` |
| Go | `LocalTransform`, `LocalToWorld`, `WorldBound`, `GeomJSON` |
| Rust | `local_transform`, `local_to_world`, `world_bound`, `geom_json` |
| D | `localTransform`, `localToWorld`, `worldBound`, `geomJson` |

`freeusd_composedump --geom <time> [--purposes default,render] root.usda` writes the JSON.

## Not covered yet

`extentsHint` on models, the point instancer's per-instance bounds, and skinned (UsdSkel)
bounds.

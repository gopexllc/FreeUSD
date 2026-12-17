#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdSkel evaluation in freeusd::compose against OpenUSD.

Generates random SkelRoots with skeletons (joint trees, bind and rest transforms, animations that
cover some joints in their own order, animated or not), skinned meshes (linear blend and dual quaternion, vertex or constant joint
influences with several influences per point, skel:joints remapping, geomBindTransform, xform
ops on the root, the skeleton and the meshes, skel:skeleton bound at different levels) and blend
shapes (dense and sparse offsets, inbetween shapes at weights inside and outside 0..1,
animated weights). Compared between FreeUSD
(freeusd_composedump --skel) and OpenUSD (pxr.UsdSkel, used only as a local black box; nothing
it produces is stored in the repository): skeleton-space joint transforms, and the points that
OpenUSD's skinning bake writes for each skinned mesh, at several times.

    python3 scripts/skel_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import math
import os
import random
import subprocess
import sys
import tempfile

TIMES = [0, 1, 2]

ORACLE = '''
import json, sys
from pxr import Usd, UsdSkel, UsdGeom, Gf
stage = Usd.Stage.Open(sys.argv[1])
times = json.loads(sys.argv[2])
out = {"skeletons": {}, "prims": {}}
targets = []
for p in stage.Traverse():
    if p.IsA(UsdSkel.Root):
        cache = UsdSkel.Cache()
        root = UsdSkel.Root(p)
        cache.Populate(root, Usd.PrimDefaultPredicate)
        for b in cache.ComputeSkelBindings(root, Usd.PrimDefaultPredicate):
            sq = cache.GetSkelQuery(b.GetSkeleton())
            rec = {}
            for t in times:
                xs = sq.ComputeJointSkelTransforms(t)
                if xs is not None and len(xs):
                    rec[str(t)] = [[m[i][j] for i in range(4) for j in range(4)] for m in xs]
            out["skeletons"][str(b.GetSkeleton().GetPrim().GetPath())] = rec
            aq = sq.GetAnimQuery()
            for q in b.GetSkinningTargets():
                prim = q.GetPrim()
                if not (prim.IsA(UsdGeom.PointBased) and q.HasJointInfluences()):
                    continue
                if not q.IsRigidlyDeformed():
                    targets.append(prim.GetPath())
                    continue
                # The bake keeps a rigidly deformed prim's points and changes its transform
                # instead; compute the deformed points the way the bake does for other prims.
                rec = {}
                for t in times:
                    pts = UsdGeom.PointBased(prim).GetPointsAttr().Get(t)
                    if q.HasBlendShapes() and aq:
                        bsq = UsdSkel.BlendShapeQuery(UsdSkel.BindingAPI(prim))
                        w = q.GetBlendShapeMapper().Remap(aq.ComputeBlendShapeWeights(t))
                        sw, bi, si = bsq.ComputeSubShapeWeights(w)
                        bsq.ComputeDeformedPoints(sw, bi, si, bsq.ComputeBlendShapePointIndices(),
                                                  bsq.ComputeSubShapePointOffsets(), pts)
                    q.ComputeSkinnedPoints(sq.ComputeSkinningTransforms(t), pts, t)
                    xc = UsdGeom.XformCache(t)
                    m = xc.GetLocalToWorldTransform(b.GetSkeleton().GetPrim()) * xc.GetLocalToWorldTransform(prim).GetInverse()
                    rec[str(t)] = [list(m.Transform(Gf.Vec3d(p))) for p in pts]
                out["prims"][str(prim.GetPath())] = rec
        UsdSkel.BakeSkinning(root, Gf.Interval(min(times), max(times)))
for path in targets:
    pts = UsdGeom.PointBased(stage.GetPrimAtPath(path)).GetPointsAttr()
    out["prims"][str(path)] = {str(t): [list(x) for x in pts.Get(t)] for t in times}
print(json.dumps(out))
'''


def mat_str(m):
    return '(' + ', '.join('(' + ', '.join(repr(round(x, 6)) for x in m[r * 4:r * 4 + 4]) + ')' for r in range(4)) + ')'


def quat(r):
    v = [r.gauss(0, 1) for _ in range(4)]
    n = math.sqrt(sum(x * x for x in v))
    return [x / n for x in v]


def trs(r):
    q = quat(r)  # (w, x, y, z)
    w, x, y, z = q
    rot = [1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y),
           2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x),
           2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)]
    s = [r.uniform(0.5, 2) for _ in range(3)] if r.random() < 0.3 else [1, 1, 1]
    t = [r.uniform(-2, 2) for _ in range(3)]
    m = []
    for row in range(3):
        m += [rot[row * 3 + c] * s[row] for c in range(3)] + [0]
    return m + t + [1]


def mul(a, b):
    return [sum(a[r * 4 + k] * b[k * 4 + c] for k in range(4)) for r in range(4) for c in range(4)]


def vec(v):
    return '(' + ', '.join(repr(round(x, 5)) for x in v) + ')'


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def xform(self, ind):
        r = self.r
        if r.random() < 0.5:
            return []
        return [f'{ind}double3 xformOp:translate = {vec([r.uniform(-3, 3) for _ in range(3)])}',
                f'{ind}float xformOp:rotateZ = {round(r.uniform(-90, 90), 3)}',
                f'{ind}uniform token[] xformOpOrder = ["xformOp:translate", "xformOp:rotateZ"]']

    def scene(self, d):
        r = self.r
        # Joint tree.
        joints = ['root']
        for i in range(r.randrange(1, 6)):
            parent = r.choice(joints)
            joints.append(f'{parent}/j{i}')
        n = len(joints)
        local_rest = [trs(r) for _ in joints]
        skel_rest = []
        for i, j in enumerate(joints):
            p = joints.index(j.rsplit('/', 1)[0]) if '/' in j else -1
            skel_rest.append(local_rest[i] if p < 0 else mul(local_rest[i], skel_rest[p]))
        bind = skel_rest if r.random() < 0.6 else [mul(trs(r), m) for m in skel_rest]
        L = ['#usda 1.0', '(', '    startTimeCode = 0', '    endTimeCode = 2', ')', '']
        bind_at = r.choice(['root', 'root', 'mesh', 'group'])
        L += ['def SkelRoot "R" (', '    prepend apiSchemas = ["SkelBindingAPI"]', ')', '{']
        if bind_at == 'root':
            L.append('    rel skel:skeleton = </R/Skel>')
        L += self.xform('    ')
        L += ['    def Skeleton "Skel" (', '        prepend apiSchemas = ["SkelBindingAPI"]', '    )', '    {']
        L.append(f'        uniform token[] joints = [{", ".join(json.dumps(j) for j in joints)}]')
        L.append(f'        uniform matrix4d[] bindTransforms = [{", ".join(mat_str(m) for m in bind)}]')
        has_rest = r.random() < 0.85
        if has_rest:
            L.append(f'        uniform matrix4d[] restTransforms = [{", ".join(mat_str(m) for m in local_rest)}]')
        L += self.xform('        ')
        anim_joints = joints[:] if not has_rest else r.sample(joints, r.randrange(1, n + 1))
        r.shuffle(anim_joints)
        shapes = ['s0', 's1', 's2']
        L.append('        rel skel:animationSource = </R/Skel/Anim>')
        L += ['        def SkelAnimation "Anim"', '        {']
        L.append(f'            uniform token[] joints = [{", ".join(json.dumps(j) for j in anim_joints)}]')
        m = len(anim_joints)
        for name, typ, gen in [('translations', 'float3[]', lambda: vec([r.uniform(-2, 2) for _ in range(3)])),
                               ('rotations', 'quatf[]', lambda: vec(quat(r))),
                               ('scales', 'half3[]', lambda: vec([r.choice([1, 1, 0.5, 2]) for _ in range(3)]))]:
            if r.random() < 0.6:
                samples = ', '.join(f'{t}: [{", ".join(gen() for _ in range(m))}]' for t in (0, 2))
                L.append(f'            {typ} {name}.timeSamples = {{ {samples} }}')
            else:
                L.append(f'            {typ} {name} = [{", ".join(gen() for _ in range(m))}]')
        anim_shapes = r.sample(shapes, r.randrange(0, 4))
        L.append(f'            uniform token[] blendShapes = [{", ".join(json.dumps(s) for s in anim_shapes)}]')
        samples = ', '.join(f'{t}: [{", ".join(repr(round(r.uniform(-0.5, 1.5), 3)) for _ in anim_shapes)}]' for t in (0, 2))
        L.append(f'            float[] blendShapeWeights.timeSamples = {{ {samples} }}')
        L += ['        }', '    }']
        L += ['    def Xform "G" (', '        prepend apiSchemas = ["SkelBindingAPI"]', '    )', '    {']
        if bind_at == 'group':
            L.append('        rel skel:skeleton = </R/Skel>')
        L += self.xform('        ')
        for k in range(r.randrange(1, 3)):
            L += self.mesh(f'/R/G/M{k}', joints, shapes, bind_at == 'mesh', '        ')
        L += ['    }', '}']
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('\n'.join(L) + '\n')
        return os.path.join(d, 'root.usda')

    def mesh(self, path, joints, shapes, bind_here, ind):
        r = self.r
        np_ = r.randrange(3, 7)
        L = [f'{ind}def Mesh "{path.rsplit("/", 1)[1]}" (', f'{ind}    prepend apiSchemas = ["SkelBindingAPI"]', f'{ind})', f'{ind}{{']
        i2 = ind + '    '
        if bind_here:
            L.append(f'{i2}rel skel:skeleton = </R/Skel>')
        L += self.xform(i2)
        L.append(f'{i2}int[] faceVertexCounts = [{np_}]')
        L.append(f'{i2}int[] faceVertexIndices = [{", ".join(str(i) for i in range(np_))}]')
        L.append(f'{i2}point3f[] points = [{", ".join(vec([r.uniform(-2, 2) for _ in range(3)]) for _ in range(np_))}]')
        mapping = None
        if r.random() < 0.4:
            mapping = r.sample(joints, r.randrange(1, len(joints) + 1))
            L.append(f'{i2}uniform token[] skel:joints = [{", ".join(json.dumps(j) for j in mapping)}]')
        nj = len(mapping) if mapping else len(joints)
        es = r.randrange(1, 4)
        constant = r.random() < 0.15
        count = es if constant else es * np_
        idx = [r.randrange(nj) for _ in range(count)]
        w = [round(r.uniform(0, 1), 3) for _ in range(count)]
        if r.random() < 0.7:  # normalized, as authoring tools write them
            for p in range(count // es):
                s = sum(w[p * es:(p + 1) * es]) or 1
                for k in range(es):
                    w[p * es + k] = w[p * es + k] / s
        interp = 'constant' if constant else 'vertex'
        meta = f' (\n{i2}    elementSize = {es}\n{i2}    interpolation = "{interp}"\n{i2})'
        L.append(f'{i2}int[] primvars:skel:jointIndices = [{", ".join(map(str, idx))}]{meta}')
        L.append(f'{i2}float[] primvars:skel:jointWeights = [{", ".join(repr(x) for x in w)}]{meta}')
        if r.random() < 0.3:
            L.append(f'{i2}uniform token primvars:skel:skinningMethod = "dualQuaternion"')
        if r.random() < 0.4:
            L.append(f'{i2}matrix4d primvars:skel:geomBindTransform = {mat_str(trs(r))}')
        if r.random() < 0.5:
            use = r.sample(shapes, r.randrange(1, 4))
            L.append(f'{i2}uniform token[] skel:blendShapes = [{", ".join(json.dumps(s) for s in use)}]')
            L.append(f'{i2}rel skel:blendShapeTargets = [{", ".join(f"<{path}/{s}>" for s in use)}]')
            for s in use:
                L += [f'{i2}def BlendShape "{s}"', f'{i2}{{']
                if r.random() < 0.5:
                    pi = sorted(r.sample(range(np_), r.randrange(1, np_ + 1)))
                    L.append(f'{i2}    uniform int[] pointIndices = [{", ".join(map(str, pi))}]')
                    no = len(pi)
                else:
                    no = np_
                L.append(f'{i2}    uniform vector3f[] offsets = [{", ".join(vec([r.uniform(-1, 1) for _ in range(3)]) for _ in range(no))}]')
                for k in range(r.choice([0, 0, 1, 2])):
                    wt = round(r.choice([r.uniform(0.05, 0.95), r.uniform(-0.8, -0.1), r.uniform(1.1, 1.8)]), 3)
                    L.append(f'{i2}    uniform vector3f[] inbetweens:ib{k} = [{", ".join(vec([r.uniform(-1, 1) for _ in range(3)]) for _ in range(no))}] (')
                    L.append(f'{i2}        weight = {wt}')
                    L.append(f'{i2}    )')
                L.append(f'{i2}}}')
        L.append(f'{ind}}}')
        return L


def close(a, b, tol=2e-3):
    return len(a) == len(b) and all(abs(x - y) <= tol * max(1.0, abs(y)) for x, y in zip(a, b))


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_skel_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(TIMES)], capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    m = subprocess.run([tool, '--skel', ','.join(map(str, TIMES)), root], capture_output=True, text=True)
    if m.returncode != 0:
        return False, d, ['freeusd failed: ' + m.stderr[-300:]]
    data = json.loads(m.stdout)
    sk = {s['path']: s['skel'] for s in data['skeletons']}
    pr = {p['path']: p['points'] for p in data['prims']}
    diffs = []
    for path, per_t in theirs['skeletons'].items():
        for t, mats in per_t.items():
            mine = sk.get(path, {}).get(t)
            if mine is None or len(mine) != len(mats) or not all(close(a, b) for a, b in zip(mine, mats)):
                diffs.append(f'{path} t={t} skel transforms differ: freeusd={mine and [[round(x, 3) for x in q] for q in mine][:2]} openusd={[[round(x, 3) for x in q] for q in mats][:2]}')
    for path, per_t in theirs['prims'].items():
        for t, pts in per_t.items():
            mine = pr.get(path, {}).get(t)
            if mine is None or len(mine) != len(pts) or not all(close(a, b) for a, b in zip(mine, pts)):
                diffs.append(f'{path} t={t} points: freeusd={mine and [[round(x, 3) for x in q] for q in mine][:3]} openusd={[[round(x, 3) for x in q] for q in pts][:3]}')
    return not diffs, d, diffs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tool')
    ap.add_argument('--seeds', type=int, default=50)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--oracle-python', default=os.environ.get('FREEUSD_ORACLE_PYTHON', sys.executable))
    ap.add_argument('--keep', action='store_true')
    a = ap.parse_args()
    ok = skipped = 0
    for s in range(a.first, a.first + a.seeds):
        good, d, diffs = run_seed(s, a.tool, a.oracle_python)
        if good is None:
            skipped += 1
            print(f'seed {s}: skipped: {diffs[0]}')
        elif good:
            ok += 1
        else:
            print(f'seed {s}: {len(diffs)} differences ({d})')
            for x in diffs[:4]:
                print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d):
                os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'skel: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

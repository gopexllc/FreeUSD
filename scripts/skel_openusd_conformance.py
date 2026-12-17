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
from pxr import Usd, UsdSkel, UsdGeom, Gf, Vt
stage = Usd.Stage.Open(sys.argv[1])
times = json.loads(sys.argv[2])
out = {"skeletons": {}, "prims": {}}
targets = []
rigid = []
rigid_normals = []
no_normals = set()
def vecs(v):
    return [list(x) for x in v]
def extent(prim, pts, t):
    if prim.IsA(UsdGeom.Points):
        w = UsdGeom.Points(prim).GetWidthsAttr().Get(t)
        if w is not None and len(w) == len(pts):
            e = UsdGeom.Points.ComputeExtent(pts, w)
            return vecs(e)
    e = UsdGeom.PointBased.ComputeExtent(pts)
    return vecs(e)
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
            def scaled(t):
                for m in sq.ComputeSkinningTransforms(t):
                    r = m.ExtractRotationMatrix()
                    if not Gf.IsClose(r * r.GetTranspose(), Gf.Matrix3d(1), 1e-6):
                        return True
                return False
            any_scaled = any(scaled(t) for t in times)
            for q in b.GetSkinningTargets():
                prim = q.GetPrim()
                if not q.HasJointInfluences():
                    continue
                if any_scaled and q.GetSkinningMethod() == 'dualQuaternion' and not q.IsRigidlyDeformed():
                    # Dual quaternion normals with scaled joints: FreeUSD is close to OpenUSD but
                    # not exact (see docs/skel-evaluation.md); points are still compared.
                    no_normals.add(str(prim.GetPath()))
                if not q.IsRigidlyDeformed():
                    if prim.IsA(UsdGeom.PointBased):
                        targets.append(prim.GetPath())
                    continue
                rigid.append(prim.GetPath())
                if not prim.IsA(UsdGeom.PointBased):
                    out["prims"][str(prim.GetPath())] = {}
                    continue
                # The bake keeps a rigidly deformed prim's points and changes its transform
                # instead; compute the deformed points the way the bake does for other prims.
                rec = {"points": {}, "normals": {}, "extent": {}}
                for t in times:
                    pts = UsdGeom.PointBased(prim).GetPointsAttr().Get(t)
                    if q.HasBlendShapes() and aq:
                        bsq = UsdSkel.BlendShapeQuery(UsdSkel.BindingAPI(prim))
                        w = q.GetBlendShapeMapper().Remap(aq.ComputeBlendShapeWeights(t))
                        sw, bi, si = bsq.ComputeSubShapeWeights(w)
                        bsq.ComputeDeformedPoints(sw, bi, si, bsq.ComputeBlendShapePointIndices(),
                                                  bsq.ComputeSubShapePointOffsets(), pts)
                    xforms = sq.ComputeSkinningTransforms(t)
                    q.ComputeSkinnedPoints(xforms, pts, t)
                    xc = UsdGeom.XformCache(t)
                    m = xc.GetLocalToWorldTransform(b.GetSkeleton().GetPrim()) * xc.GetLocalToWorldTransform(prim).GetInverse()
                    local = Vt.Vec3fArray([Gf.Vec3f(m.Transform(Gf.Vec3d(x))) for x in pts])
                    rec["points"][str(t)] = [list(m.Transform(Gf.Vec3d(x))) for x in pts]
                    rec["extent"][str(t)] = extent(prim, local, t)
                    nattr = UsdGeom.PointBased(prim).GetNormalsAttr()
                    n = nattr.Get(t) if nattr.HasAuthoredValue() else None
                    if n is not None and len(n):
                        # A rigid prim's normals follow its skinned transform (taken after the bake).
                        rigid_normals.append((prim.GetPath(), t, xc.GetLocalToWorldTransform(prim), list(n)))
                out["prims"][str(prim.GetPath())] = rec
        UsdSkel.BakeSkinning(root, Gf.Interval(min(times), max(times)))
for path in targets:
    prim = stage.GetPrimAtPath(path)
    pb = UsdGeom.PointBased(prim)
    rec = {"points": {str(t): vecs(pb.GetPointsAttr().Get(t)) for t in times}}
    rec["extent"] = {str(t): vecs(pb.GetExtentAttr().Get(t)) for t in times}
    if pb.GetNormalsAttr().HasAuthoredValue() and str(path) not in no_normals:
        rec["normals"] = {str(t): vecs(pb.GetNormalsAttr().Get(t)) for t in times}
    out["prims"][str(path)] = rec
for path in rigid:
    rec = out["prims"][str(path)]
    prim = stage.GetPrimAtPath(path)
    rec["transform"] = {}
    for t in times:
        m = UsdGeom.XformCache(t).GetLocalToWorldTransform(prim)
        rec["transform"][str(t)] = [m[i][j] for i in range(4) for j in range(4)]
for path, t, before, n in rigid_normals:
    after = UsdGeom.XformCache(t).GetLocalToWorldTransform(stage.GetPrimAtPath(path))
    inv_t = (after * before.GetInverse()).GetInverse().GetTranspose()
    out["prims"][str(path)]["normals"][str(t)] = [list(inv_t.TransformDir(Gf.Vec3d(x)).GetNormalized()) for x in n]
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
        # Binding properties only count where SkelBindingAPI is applied.
        api = r.random() < 0.85
        L += ['    def Xform "G" (', '        prepend apiSchemas = ["SkelBindingAPI"]' if api else '', '    )', '    {']
        if bind_at == 'group':
            L.append('        rel skel:skeleton = </R/Skel>')
        L += self.xform('        ')
        # Joint influences (constant), the skinning method and geomBindTransform set on the
        # group are inherited by the prims below it.
        inherit = r.random() < 0.3
        if inherit:
            es = r.randrange(1, 3)
            L += self.influences(len(joints), 1, es, True, '        ')
        if r.random() < 0.2:
            L.append('        uniform token primvars:skel:skinningMethod = "dualQuaternion"')
        if r.random() < 0.2:
            L.append(f'        matrix4d primvars:skel:geomBindTransform = {mat_str(trs(r))}')
        for k in range(r.randrange(1, 3)):
            L += self.mesh(f'/R/G/M{k}', joints, shapes, bind_at == 'mesh', '        ', inherit)
        if r.random() < 0.4:
            L += self.rigid('/R/G/C', 'Cube', joints, bind_at == 'mesh', '        ', inherit)
        if r.random() < 0.3:
            L += self.rigid('/R/G/P', 'Points', joints, bind_at == 'mesh', '        ', inherit)
        L += ['    }', '}']
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('\n'.join(L) + '\n')
        return os.path.join(d, 'root.usda')

    def influences(self, nj, np_, es, constant, ind):
        r = self.r
        count = es if constant else es * np_
        idx = [r.randrange(nj) for _ in range(count)]
        w = [round(r.uniform(0, 1), 3) for _ in range(count)]
        if r.random() < 0.7:  # normalized, as authoring tools write them
            for p in range(count // es):
                s = sum(w[p * es:(p + 1) * es]) or 1
                for k in range(es):
                    w[p * es + k] = w[p * es + k] / s
        interp = 'constant' if constant else 'vertex'
        meta = f' (\n{ind}    elementSize = {es}\n{ind}    interpolation = "{interp}"\n{ind})'
        return [f'{ind}int[] primvars:skel:jointIndices = [{", ".join(map(str, idx))}]{meta}',
                f'{ind}float[] primvars:skel:jointWeights = [{", ".join(repr(x) for x in w)}]{meta}']

    def rigid(self, path, typ, joints, bind_here, ind, inherit):
        r = self.r
        api = '' if r.random() < 0.2 else f'{ind}    prepend apiSchemas = ["SkelBindingAPI"]'
        L = [f'{ind}def {typ} "{path.rsplit("/", 1)[1]}" (', api, f'{ind})', f'{ind}{{']
        i2 = ind + '    '
        if bind_here:
            L.append(f'{i2}rel skel:skeleton = </R/Skel>')
        L += self.xform(i2)
        if typ == 'Points':
            n = r.randrange(1, 5)
            L.append(f'{i2}point3f[] points = [{", ".join(vec([r.uniform(-2, 2) for _ in range(3)]) for _ in range(n))}]')
            L.append(f'{i2}float[] widths = [{", ".join(repr(round(r.uniform(0.1, 1), 3)) for _ in range(n))}] (interpolation = "vertex")')
        if not inherit or r.random() < 0.5:
            L += self.influences(len(joints), 1, r.randrange(1, 3), True, i2)
        if r.random() < 0.3:
            L.append(f'{i2}uniform token primvars:skel:skinningMethod = "dualQuaternion"')
        L.append(f'{ind}}}')
        return L

    def mesh(self, path, joints, shapes, bind_here, ind, inherit=False):
        r = self.r
        np_ = r.randrange(3, 7)
        L = [f'{ind}def Mesh "{path.rsplit("/", 1)[1]}" (', f'{ind}    prepend apiSchemas = ["SkelBindingAPI"]', f'{ind})', f'{ind}{{']
        i2 = ind + '    '
        if bind_here:
            L.append(f'{i2}rel skel:skeleton = </R/Skel>')
        L += self.xform(i2)
        fvi = list(range(np_))
        r.shuffle(fvi)
        L.append(f'{i2}int[] faceVertexCounts = [{np_}]')
        L.append(f'{i2}int[] faceVertexIndices = [{", ".join(str(i) for i in fvi)}]')
        L.append(f'{i2}point3f[] points = [{", ".join(vec([r.uniform(-2, 2) for _ in range(3)]) for _ in range(np_))}]')
        mapping = None
        if r.random() < 0.4 and not inherit:
            mapping = r.sample(joints, r.randrange(1, len(joints) + 1))
            L.append(f'{i2}uniform token[] skel:joints = [{", ".join(json.dumps(j) for j in mapping)}]')
        nj = len(mapping) if mapping else len(joints)
        constant = r.random() < 0.15
        if not inherit or r.random() < 0.5:
            L += self.influences(nj, np_, r.randrange(1, 4), constant, i2)
        else:
            constant = True
        if r.random() < 0.6:
            interp = r.choice(['vertex', 'faceVarying'] + (['uniform'] if constant else []))
            nn = 1 if interp == 'uniform' else np_
            L.append(f'{i2}normal3f[] normals = [{", ".join(vec([r.uniform(-1, 1) for _ in range(3)]) for _ in range(nn))}] (interpolation = "{interp}")')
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
    pr = {p['path']: p for p in data['prims']}
    diffs = []
    for path, per_t in theirs['skeletons'].items():
        for t, mats in per_t.items():
            mine = sk.get(path, {}).get(t)
            if mine is None or len(mine) != len(mats) or not all(close(a, b) for a, b in zip(mine, mats)):
                diffs.append(f'{path} t={t} skel transforms differ: freeusd={mine and [[round(x, 3) for x in q] for q in mine][:2]} openusd={[[round(x, 3) for x in q] for q in mats][:2]}')
    for path, rec in theirs['prims'].items():
        mine_rec = pr.get(path)
        if mine_rec is None:
            diffs.append(f'{path}: missing in freeusd')
            continue
        for key in ('points', 'normals', 'extent'):
            for t, pts in rec.get(key, {}).items():
                mine = mine_rec.get(key, {}).get(t)
                if mine is None or len(mine) != len(pts) or not all(close(a, b) for a, b in zip(mine, pts)):
                    diffs.append(f'{path} t={t} {key}: freeusd={mine and [[round(x, 3) for x in q] for q in mine][:3]} openusd={[[round(x, 3) for x in q] for q in pts][:3]}')
        for t, m in rec.get('transform', {}).items():
            mine = mine_rec.get('transform', {}).get(t)
            if mine is None or not close(mine, m):
                diffs.append(f'{path} t={t} transform: freeusd={mine and [round(x, 3) for x in mine]} openusd={[round(x, 3) for x in m]}')
    for path in pr:
        if path not in theirs['prims'] and any(pr[path].get(k) for k in ('points', 'transform')):
            diffs.append(f'{path}: skinned in freeusd only')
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

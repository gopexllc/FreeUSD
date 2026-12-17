#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdGeom transforms and bounds in freeusd::compose against OpenUSD.

Generates random prim hierarchies (Xform, Scope, untyped and over prims, intrinsic shapes, meshes,
points and curves) with random xform ops (every op type, double / float / half precision, op
suffixes, !invert!, !resetXformStack!, time samples), authored extents, purposes and visibility.
Compared between FreeUSD (freeusd_composedump --geom) and OpenUSD (pxr.UsdGeom, used only as a
local black box; nothing it produces is stored in the repository) at several times: local and
local-to-world transforms, aligned world bounds for the default purpose and for default plus
render, computed purpose and visibility.

    python3 scripts/geom_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import math
import os
import random
import subprocess
import sys
import tempfile

TIMES = [0, 1.5, 3]
PURPOSE_SETS = [['default'], ['default', 'render']]

ORACLE = '''
import json, sys
from pxr import Usd, UsdGeom
stage = Usd.Stage.Open(sys.argv[1])
times, purpose_sets = json.loads(sys.argv[2]), json.loads(sys.argv[3])
out = {}
def mat(m):
    return [m[i][j] for i in range(4) for j in range(4)]
for t in times:
    caches = [UsdGeom.BBoxCache(t, ps) for ps in purpose_sets]
    xc = UsdGeom.XformCache(t)
    for p in Usd.PrimRange.Stage(stage, Usd.PrimAllPrimsPredicate):
        if p.IsPrototype() or p.IsInPrototype():
            continue
        rec = out.setdefault(str(p.GetPath()), {})
        x = UsdGeom.Xformable(p)
        rec[str(t)] = {
            "local": mat(x.GetLocalTransformation(t)) if x else mat(__import__("pxr").Gf.Matrix4d(1)),
            "world": mat(xc.GetLocalToWorldTransform(p)),
            "bounds": [],
        }
        for c in caches:
            r = c.ComputeWorldBound(p).ComputeAlignedRange()
            rec[str(t)]["bounds"].append(None if r.IsEmpty() else [list(r.GetMin()), list(r.GetMax())])
        im = UsdGeom.Imageable(p)
        rec[str(t)]["purpose"] = im.ComputePurpose() if im else None
        rec[str(t)]["visibility"] = im.ComputeVisibility(t) if im else None
print(json.dumps(out))
'''

SHAPES = ['Cube', 'Sphere', 'Cylinder', 'Cone', 'Capsule', 'Cylinder_1', 'Plane', 'Mesh', 'Points',
          'BasisCurves']
OPS = ['translate', 'translateX', 'translateY', 'translateZ', 'scale', 'scaleX', 'scaleY', 'scaleZ',
       'rotateX', 'rotateY', 'rotateZ', 'rotateXYZ', 'rotateXZY', 'rotateYXZ', 'rotateYZX', 'rotateZXY',
       'rotateZYX', 'orient', 'transform']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def num(self, lo=-5, hi=5):
        return round(self.r.uniform(lo, hi), 2)

    def op_value(self, op):
        r = self.r
        if op in ('translate',):
            return 3, f'({self.num()}, {self.num()}, {self.num()})'
        if op in ('scale',):
            return 3, f'({self.num(0.2, 3)}, {self.num(-3, 3) or 1}, {self.num(0.2, 3)})'
        if op.startswith('scale'):
            return 1, str(self.num(0.2, 3))
        if op.startswith('translate') or op in ('rotateX', 'rotateY', 'rotateZ'):
            return 1, str(self.num(-90, 90))
        if op.startswith('rotate'):
            return 3, f'({self.num(-180, 180)}, {self.num(-180, 180)}, {self.num(-180, 180)})'
        if op == 'orient':
            q = [self.num(-1, 1) for _ in range(4)]
            n = math.sqrt(sum(x * x for x in q)) or 1
            return 4, '(' + ', '.join(str(round(x / n, 4)) for x in q) + ')'
        rows = []
        for i in range(3):
            rows.append('(' + ', '.join(str(self.num(-2, 2) if i == j or r.random() < 0.4 else 0) for j in range(3)) + ', 0)')
        rows.append(f'({self.num()}, {self.num()}, {self.num()}, 1)')
        return 16, '(' + ', '.join(rows) + ')'

    def xform(self):
        r = self.r
        lines, order = [], []
        if r.random() < 0.15:
            order.append('!resetXformStack!')
        used = set()
        for _ in range(r.choice([0, 1, 1, 2, 3])):
            op = r.choice(OPS)
            name = 'xformOp:' + op + (r.choice(['', '', ':pivot', ':a']))
            if name in used:
                continue
            used.add(name)
            n, val = self.op_value(op)
            if op == 'transform':
                ty = 'matrix4d'
            elif op == 'orient':
                ty = r.choice(['quatd', 'quatf', 'quath'])
            else:
                prec = r.choice(['double', 'float', 'half'] if op != 'transform' else ['double'])
                ty = prec + ('3' if n == 3 else '')
            if r.random() < 0.25:
                n2, val2 = self.op_value(op)
                lines.append(f'{ty} {name}.timeSamples = {{ 0: {val}, 3: {val2} }}')
            else:
                lines.append(f'{ty} {name} = {val}')
            order.append(('!invert!' if r.random() < 0.15 else '') + name)
        if order:
            lines.append('uniform token[] xformOpOrder = [' + ', '.join(f'"{o}"' for o in order) + ']')
        return lines

    def shape(self, ty):
        r = self.r
        props = []
        if ty == 'Cube' and r.random() < 0.7:
            props.append(f'double size = {self.num(0.5, 4)}')
        if ty in ('Sphere', 'Cylinder', 'Cone', 'Capsule') and r.random() < 0.7:
            props.append(f'double radius = {self.num(0.2, 3)}')
        if ty in ('Cylinder', 'Cone', 'Capsule', 'Cylinder_1') and r.random() < 0.7:
            props.append(f'double height = {self.num(0.2, 4)}')
        if ty == 'Cylinder_1':
            props.append(f'double radiusTop = {self.num(0.2, 3)}')
            props.append(f'double radiusBottom = {self.num(0.2, 3)}')
        if ty == 'Plane':
            props.append(f'double width = {self.num(0.2, 4)}')
            props.append(f'double length = {self.num(0.2, 4)}')
        if ty in ('Cylinder', 'Cone', 'Capsule', 'Cylinder_1', 'Plane') and r.random() < 0.6:
            props.append(f'uniform token axis = "{r.choice("XYZ")}"')
        if ty in ('Mesh', 'Points', 'BasisCurves'):
            n = r.choice([2, 3, 4, 5])
            pts = ', '.join(f'({self.num()}, {self.num()}, {self.num()})' for _ in range(n))
            props.append(f'point3f[] points = [{pts}]')
            if ty != 'Mesh' and r.random() < 0.7:
                props.append('float[] widths = [' + ', '.join(str(self.num(0.1, 2)) for _ in range(n)) + ']')
        if r.random() < 0.15:
            props.append(f'float3[] extent = [({self.num(-3, 0)}, {self.num(-3, 0)}, {self.num(-3, 0)}), '
                         f'({self.num(0, 3)}, {self.num(0, 3)}, {self.num(0, 3)})]')
        return props

    def prim(self, name, depth, indent):
        r = self.r
        kind = r.choice(['Xform'] * 4 + ['Scope', '', 'over'] + SHAPES * 1)
        spec = 'over' if kind == 'over' else 'def'
        ty = '' if kind in ('', 'over') else kind
        props = []
        if ty and ty != 'Scope':
            props += self.xform()
        if ty in SHAPES:
            props += self.shape(ty)
        if ty and r.random() < 0.2:
            props.append(f'uniform token purpose = "{r.choice(["default", "render", "proxy", "guide"])}"')
        if ty and r.random() < 0.12:
            if r.random() < 0.3:
                props.append('token visibility.timeSamples = { 0: "inherited", 2: "invisible" }')
            else:
                props.append('token visibility = "invisible"')
        meta = ' (active = false)' if r.random() < 0.05 else ''
        lines = [f'{indent}{spec} {ty + " " if ty else ""}"{name}"{meta}', f'{indent}{{']
        lines += [indent + '    ' + p for p in props]
        if depth > 0:
            for k in range(r.choice([0, 1, 2, 3])):
                lines += self.prim(f'P{k}', depth - 1, indent + '    ')
        lines.append(f'{indent}}}')
        return lines

    def scene(self, d):
        text = ['#usda 1.0', '']
        for k in range(self.r.choice([1, 2])):
            text += self.prim(f'R{k}', 3, '')
        path = os.path.join(d, 'root.usda')
        with open(path, 'w') as f:
            f.write('\n'.join(text) + '\n')
        return path


def close_list(a, b, tol):
    if a is None or b is None:
        return a is None and b is None
    return all(abs(x - y) <= tol * max(1.0, abs(y)) for x, y in zip(a, b))


def close_bound(a, b, tol):
    if a is None or b is None:
        return a is None and b is None
    return close_list(a[0], b[0], tol) and close_list(a[1], b[1], tol)


def freeusd_dump(tool, root):
    res = {}
    for t in TIMES:
        for i, ps in enumerate(PURPOSE_SETS):
            out = subprocess.run([tool, '--geom', str(t), '--purposes', ','.join(ps), root], capture_output=True, text=True)
            if out.returncode != 0:
                return None, out.stderr
            for p in json.loads(out.stdout)['prims']:
                rec = res.setdefault(p['path'], {}).setdefault(str(float(t)) if t != int(t) else str(t), {'bounds': [None, None]})
                rec.update({k: p[k] for k in ('local', 'world', 'purpose', 'visibility')})
                rec['bounds'][i] = p['bound']
    return res, ''


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_geom_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(TIMES), json.dumps(PURPOSE_SETS)],
                       capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    mine, err = freeusd_dump(tool, root)
    if mine is None:
        return False, d, ['freeusd failed: ' + err[-300:]]
    diffs = []
    # half and float values: compare loosely.
    tol = 2e-3
    for path, per_t in theirs.items():
        for t, rec in per_t.items():
            m = mine.get(path, {}).get(t)
            if not m:
                diffs.append(f'{path} missing in FreeUSD')
                break
            for key in ('local', 'world'):
                if not close_list(m[key], rec[key], tol):
                    diffs.append(f'{path} t={t} {key}: freeusd={[round(x, 4) for x in m[key]]} openusd={[round(x, 4) for x in rec[key]]}')
            for i, ps in enumerate(PURPOSE_SETS):
                if not close_bound(m['bounds'][i], rec['bounds'][i], tol):
                    diffs.append(f'{path} t={t} bound {ps}: freeusd={m["bounds"][i]} openusd={rec["bounds"][i]}')
            if rec['purpose'] is not None and m['purpose'] != rec['purpose']:
                diffs.append(f'{path} purpose: freeusd={m["purpose"]} openusd={rec["purpose"]}')
            if rec['visibility'] is not None and m['visibility'] != rec['visibility']:
                diffs.append(f'{path} t={t} visibility: freeusd={m["visibility"]} openusd={rec["visibility"]}')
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
            for x in diffs[:6]:
                print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d):
                os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'geom: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

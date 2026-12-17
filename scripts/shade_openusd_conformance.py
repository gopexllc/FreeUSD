#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdShade material binding resolution in freeusd::compose against OpenUSD.

Generates random prim hierarchies with direct bindings (all-purpose, full, preview),
collection-based bindings (with and without a purpose, targets in either order, wrong target
counts), bindMaterialAs strengths, collections with includes / excludes / expansion rules,
targets that are not Materials or do not exist, MaterialBindingAPI applied or not, and some
opinions coming through a reference. Compared between FreeUSD (freeusd_composedump --shade) and
OpenUSD (pxr.UsdShade, used only as a local black box; nothing it produces is stored in the
repository): for every prim and purpose, the bound material and the winning binding.

    python3 scripts/shade_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

PURPOSES = ['allPurpose', 'full', 'preview']

ORACLE = '''
import json, sys
from pxr import Usd, UsdShade
stage = Usd.Stage.Open(sys.argv[1])
purposes = json.loads(sys.argv[2])
out = {}
for p in Usd.PrimRange.Stage(stage, Usd.PrimAllPrimsPredicate):
    if p.IsPrototype() or p.IsInPrototype() or p.IsPseudoRoot():
        continue
    rec = {}
    for pur in purposes:
        m, r = UsdShade.MaterialBindingAPI(p).ComputeBoundMaterial(pur)
        rec[pur] = None if not r else {"material": str(m.GetPath()) if m else None, "binding": str(r.GetPath())}
    out[str(p.GetPath())] = rec
print(json.dumps(out))
'''

MATERIALS = ['/Looks/M0', '/Looks/M1', '/Looks/M2', '/Looks/Sub/M3', '/Looks/NotMat', '/Looks/Missing']
STRENGTHS = [None, None, 'weakerThanDescendants', 'strongerThanDescendants', 'strongerThanDescendants']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.paths = []

    def tree(self, parent, depth):
        r = self.r
        for i in range(r.randrange(1, 4) if depth < 3 else 0):
            p = f'{parent}/{"ABCD"[i]}{depth}'
            self.paths.append(p)
            self.tree(p, depth + 1)

    def binding_lines(self, prim, ind):
        r = self.r
        lines, apis = [], []
        if r.random() < 0.7:
            apis.append('MaterialBindingAPI')
        for pur in ['', ':full', ':preview']:
            if r.random() < (0.35 if pur == '' else 0.15):
                t = r.choice(MATERIALS)
                targets = f'<{t}>' if r.random() < 0.85 else f'[<{t}>, <{r.choice([m for m in MATERIALS if m != t])}>]'
                lines.append(self.rel(f'material:binding{pur}', targets, ind))
        for name in r.sample(['a', 'b', 'zz'], r.randrange(0, 3)):
            apis.append(f'CollectionAPI:{name}')
            members = r.sample(self.paths, min(len(self.paths), r.randrange(1, 4)))
            lines.append(f'{ind}uniform token collection:{name}:expansionRule = "{r.choice(["expandPrims", "explicitOnly", "expandPrims"])}"')
            lines.append(f'{ind}rel collection:{name}:includes = [{", ".join(f"<{m}>" for m in members)}]')
            if r.random() < 0.3:
                lines.append(f'{ind}rel collection:{name}:excludes = <{r.choice(self.paths)}>')
            pur = r.choice(['', '', 'full:', 'preview:'])
            col, mat = f'<{prim}.collection:{name}>', f'<{r.choice(MATERIALS)}>'
            k = r.random()
            targets = f'[{col}, {mat}]' if k < 0.75 else (f'[{mat}, {col}]' if k < 0.9 else col)
            bname = r.choice([name, name, 'x' + name])
            lines.append(self.rel(f'material:binding:collection:{pur}{bname}', targets, ind))
        return lines, apis

    def rel(self, name, targets, ind):
        s = self.r.choice(STRENGTHS)
        meta = f' (\n{ind}    bindMaterialAs = "{s}"\n{ind})' if s else ''
        return f'{ind}rel {name} = {targets}{meta}'

    def scene(self, d):
        r = self.r
        self.tree('/W', 0)
        self.paths.insert(0, '/W')
        children = {}
        for p in self.paths:
            children.setdefault(p.rsplit('/', 1)[0], []).append(p)
        ref_lines = []

        def emit(p, depth, out, in_ref):
            ind = '    ' * depth
            lines, apis = self.binding_lines(p, ind + '    ')
            if not in_ref and r.random() < 0.15:
                ref_lines.append(p)
            meta = []
            if apis:
                meta.append(f'prepend apiSchemas = [{", ".join(json.dumps(a) for a in apis)}]')
            if p in ref_lines:
                meta.append(f'prepend references = @./ref.usda@</R>')
            head = f'{ind}def {r.choice(["Xform", "Scope", "Mesh", "Xform"])} "{p.rsplit("/", 1)[1]}"'
            if meta:
                head += ' (\n' + ''.join(f'{ind}    {m}\n' for m in meta) + f'{ind})'
            out.append(head)
            out.append(ind + '{')
            out.extend(lines)
            for c in children.get(p, []):
                emit(c, depth + 1, out, in_ref)
            out.append(ind + '}')

        body = []
        emit('/W', 0, body, False)
        looks = ['def Scope "Looks"', '{', '    def Material "M0"', '    {', '    }', '    def Material "M1"', '    {',
                 '    }', '    def Material "M2"', '    {', '    }', '    def Scope "Sub"', '    {',
                 '        def Material "M3"', '        {', '        }', '    }', '    def Shader "NotMat"', '    {', '    }', '}']
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('#usda 1.0\n\n' + '\n'.join(looks) + '\n\n' + '\n'.join(body) + '\n')
        # The referenced prim brings its own bindings (to materials of the root stage).
        mat = r.choice(MATERIALS)
        s = r.choice(STRENGTHS)
        meta = f' (\n        bindMaterialAs = "{s}"\n    )' if s else ''
        with open(os.path.join(d, 'ref.usda'), 'w') as f:
            f.write('#usda 1.0\n\ndef Xform "R" (\n    prepend apiSchemas = ["MaterialBindingAPI"]\n)\n{\n'
                    f'    rel material:binding = <{mat}>{meta}\n'
                    '    def Mesh "Kid"\n    {\n    }\n}\n')
        return os.path.join(d, 'root.usda')


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_shade_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(PURPOSES)], capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    m = subprocess.run([tool, '--shade', ','.join(PURPOSES), root], capture_output=True, text=True)
    if m.returncode != 0:
        return False, d, ['freeusd failed: ' + m.stderr[-300:]]
    mine = {p['path']: p['bindings'] for p in json.loads(m.stdout)['prims']}
    diffs = []
    for path, rec in theirs.items():
        if path not in mine:
            diffs.append(f'{path} missing in FreeUSD')
            continue
        for pur in PURPOSES:
            if mine[path].get(pur) != rec[pur]:
                diffs.append(f'{path} {pur}: freeusd={mine[path].get(pur)} openusd={rec[pur]}')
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
    print(f'shade: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

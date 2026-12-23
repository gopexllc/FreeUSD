#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdShade networks in freeusd::compose against OpenUSD.

Generates random materials with shaders, node graphs (nested in materials and in each other),
interface inputs, inputs with values or connections (single, several, to shader outputs,
node graph outputs, interface inputs, other shaders' inputs, missing prims or properties, and
cycles), render-context outputs (outputs:surface, outputs:ri:surface, outputs:mtlx:displacement
and so on) and coordinate system bindings (coordSys:<name>:binding, with and without
CoordSysAPI, inherited from ancestors). Compared between FreeUSD (freeusd_composedump
--shadenet) and OpenUSD (pxr.UsdShade, used only as a local black box; nothing it produces is
stored in the repository): the value-producing attributes of every input and output, each
material's surface, displacement and volume source for several render contexts, and every
prim's coordinate system bindings.

    python3 scripts/shadenet_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

CONTEXTS = ['', 'ri', 'mtlx']

ORACLE = '''
import json, sys
from pxr import Usd, UsdShade, Sdf
stage = Usd.Stage.Open(sys.argv[1])
contexts = json.loads(sys.argv[2])
out = {"attrs": {}, "materials": {}, "coordsys": {}}
for p in stage.Traverse():
    c = UsdShade.ConnectableAPI(p)
    if p.IsA(UsdShade.Shader) or p.IsA(UsdShade.NodeGraph):
        for a in p.GetAttributes():
            if UsdShade.Input.IsInput(a) or UsdShade.Output.IsOutput(a):
                rec = {}
                for only in (False, True):
                    attrs = UsdShade.Utils.GetValueProducingAttributes(
                        UsdShade.Input(a) if UsdShade.Input.IsInput(a) else UsdShade.Output(a), only)
                    rec["outputs" if only else "all"] = [str(x.GetPath()) for x in attrs]
                out["attrs"][str(a.GetPath())] = rec
    if p.IsA(UsdShade.Material):
        m = UsdShade.Material(p)
        rec = {}
        for kind, fn in (("surface", m.ComputeSurfaceSource), ("displacement", m.ComputeDisplacementSource),
                         ("volume", m.ComputeVolumeSource)):
            r = {}
            for ctx in contexts:
                shader, name, typ = fn(ctx)
                r[ctx or "universal"] = [str(shader.GetPath()), name, str(typ)] if shader else None
            rec[kind] = r
        out["materials"][str(p.GetPath())] = rec
    b = UsdShade.CoordSysAPI.FindBindingsWithInheritanceForPrim(p)
    if b:
        out["coordsys"][str(p.GetPath())] = [[str(x[0]), str(x[1]), str(x[2])] for x in b]
print(json.dumps(out))
'''


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def scene(self, d):
        r = self.r
        self.inputs = []    # (attr path, owner kind, container path)
        self.outputs = []   # (attr path, owner kind)
        mats = []
        for m in range(r.randrange(1, 3)):
            mats.append(self.container(f'/Looks/M{m}', 'Material', 0))
        L = ['#usda 1.0', '', 'def Scope "Looks"', '{']
        for m in mats:
            L += self.emit(m, '    ')
        L += ['}', '']
        L += self.coordsys()
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('\n'.join(L) + '\n')
        return os.path.join(d, 'root.usda')

    # A container (Material or NodeGraph) and its children, as a tree of dicts first so
    # connections can point anywhere in the material.
    def container(self, path, typ, depth):
        r = self.r
        node = {'path': path, 'type': typ, 'inputs': [], 'outputs': [], 'children': [], 'parent': None}
        for i in range(r.randrange(0, 3)):
            node['inputs'].append(self.attr(node, f'inputs:i{i}', 'input'))
        if typ == 'NodeGraph':
            for i in range(r.randrange(1, 3)):
                node['outputs'].append(self.attr(node, f'outputs:o{i}', 'output'))
        else:
            for name in r.sample(['outputs:surface', 'outputs:ri:surface', 'outputs:mtlx:surface', 'outputs:displacement',
                                  'outputs:ri:displacement', 'outputs:volume', 'outputs:mtlx:volume'], r.randrange(1, 5)):
                node['outputs'].append(self.attr(node, name, 'output', typename='token'))
        for s in range(r.randrange(1, 4)):
            sh = {'path': f'{path}/S{s}', 'type': 'Shader', 'inputs': [], 'outputs': [], 'children': [], 'parent': node}
            for i in range(r.randrange(0, 4)):
                sh['inputs'].append(self.attr(sh, f'inputs:p{i}', 'input'))
            for o in r.sample(['outputs:out', 'outputs:rgb', 'outputs:surface'], r.randrange(1, 3)):
                sh['outputs'].append(self.attr(sh, o, 'output', typename='token' if o == 'outputs:surface' else None))
            node['children'].append(sh)
        if depth < 2 and r.random() < 0.6:
            ng = self.container(f'{path}/NG{depth}', 'NodeGraph', depth + 1)
            ng['parent'] = node
            node['children'].append(ng)
        return node

    def attr(self, node, name, kind, typename=None):
        r = self.r
        a = {'name': name, 'kind': kind, 'type': typename or r.choice(['float', 'color3f']), 'node': node}
        if kind == 'input':
            self.inputs.append((f'{node["path"]}.{name}', node))
        else:
            self.outputs.append((f'{node["path"]}.{name}', node))
        return a

    def value(self, typ):
        r = self.r
        if typ == 'float':
            return repr(round(r.uniform(0, 1), 3))
        if typ == 'token':
            return None
        return '(' + ', '.join(repr(round(r.uniform(0, 1), 3)) for _ in range(3)) + ')'

    def targets(self, node, a):
        r = self.r
        pool = [p for p, _ in self.inputs] + [p for p, _ in self.outputs]
        # Mostly the connections a network would have: an input reads a sibling's output or its
        # container's interface input; a container output reads a child's output.
        legal = []
        if a['kind'] == 'input':
            scope = node['parent'] if node['type'] == 'Shader' else node['parent']
            if scope:
                legal += [f'{scope["path"]}.{x["name"]}' for x in scope['inputs']]
                for c in scope['children']:
                    if c is not node:
                        legal += [f'{c["path"]}.{x["name"]}' for x in c['outputs']]
        elif node['type'] != 'Shader':
            for c in node['children']:
                legal += [f'{c["path"]}.{x["name"]}' for x in c['outputs']]
        out = []
        for _ in range(1 if r.random() < 0.85 else 2):
            k = r.random()
            if k < 0.05:
                out.append('/Looks/Missing.outputs:out')
            elif k < 0.1:
                out.append(r.choice(pool).rsplit('.', 1)[0] + '.outputs:nope')
            elif k < 0.25 or not legal:
                out.append(r.choice(pool))
            else:
                out.append(r.choice(legal))
        return list(dict.fromkeys(out))

    def emit(self, node, ind):
        r = self.r
        name = node['path'].rsplit('/', 1)[1]
        L = [f'{ind}def {node["type"]} "{name}"', f'{ind}{{']
        i2 = ind + '    '
        if node['type'] == 'Shader':
            L.append(f'{i2}uniform token info:id = "Test{r.randrange(3)}"')
        for a in node['inputs'] + node['outputs']:
            line = f'{i2}{a["type"]} {a["name"]}'
            v = self.value(a['type'])
            has_value = a['kind'] == 'input' and v is not None and r.random() < 0.6
            connect = r.random() < (0.55 if a['kind'] == 'input' else 0.1 if node['type'] == 'Shader' else 0.75)
            if has_value or not connect:
                L.append(line + (f' = {v}' if has_value else ''))
            if connect:
                t = self.targets(node, a)
                L.append(f'{line}.connect = ' + (f'<{t[0]}>' if len(t) == 1 else '[' + ', '.join(f'<{x}>' for x in t) + ']'))
        for c in node['children']:
            L += self.emit(c, i2)
        L.append(f'{ind}}}')
        return L

    def coordsys(self):
        r = self.r
        names = ['uv', 'world', 'proj']
        L = ['def Xform "Frames"', '{', '    def Xform "F0"', '    {', '    }', '    def Xform "F1"', '    {', '    }', '}', '']
        frames = ['/Frames/F0', '/Frames/F1', '/Frames/Nope', '/Looks']

        def prim(path, depth, ind):
            used = r.sample(names, r.randrange(0, 3))
            apis = [n for n in used if r.random() < 0.8]
            meta = f' (\n{ind}    prepend apiSchemas = [{", ".join(json.dumps("CoordSysAPI:" + n) for n in apis)}]\n{ind})' if apis else ''
            out = [f'{ind}def Xform "{path.rsplit("/", 1)[1]}"{meta}', f'{ind}{{']
            for n in used:
                t = r.choice(frames)
                if r.random() < 0.1:
                    out.append(f'{ind}    rel coordSys:{n}:binding = None')
                elif r.random() < 0.1:
                    out.append(f'{ind}    rel coordSys:{n}:binding = [' + ', '.join(f'<{x}>' for x in dict.fromkeys([t, r.choice(frames)])) + ']')
                else:
                    out.append(f'{ind}    rel coordSys:{n}:binding = <{t}>')
            for i in range(r.randrange(0, 3) if depth < 3 else 0):
                out += prim(f'{path}/C{i}', depth + 1, ind + '    ')
            out.append(f'{ind}}}')
            return out
        return prim('/World', 0, '')


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_shadenet_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(CONTEXTS)], capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    m = subprocess.run([tool, '--shadenet', ','.join(CONTEXTS), root], capture_output=True, text=True)
    if m.returncode != 0:
        return False, d, ['freeusd failed: ' + m.stderr[-300:]]
    mine = json.loads(m.stdout)
    diffs = []
    for key in ('attrs', 'materials', 'coordsys'):
        a, b = mine.get(key, {}), theirs[key]
        for k in sorted(set(a) | set(b)):
            if a.get(k) != b.get(k):
                diffs.append(f'{key} {k}: freeusd={a.get(k)} openusd={b.get(k)}')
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
    print(f'shadenet: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

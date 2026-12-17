#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: payload load rules and population masks in freeusd::compose against OpenUSD.

Generates random scenes: a root layer whose prims carry payloads and references to other
layers, where the referenced and payload layers carry payloads of their own (nested and
ancestral payloads), plus random load rules (all / only / none at random paths, starting from
load-all or load-none) and sometimes a population mask. Compared between FreeUSD
(freeusd_composedump --load-rules --mask --load-state) and OpenUSD (pxr.Usd, used only as a
local black box; nothing it produces is stored in the repository): the populated prims in
order, IsLoaded and HasPayload of each, and each prim's attribute values.

    python3 scripts/load_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

ORACLE = '''
import json, sys
from pxr import Usd, Sdf
root, rules, mask = sys.argv[1], json.loads(sys.argv[2]), json.loads(sys.argv[3])
R = Usd.StageLoadRules
lr = R()
for path, rule in rules:
    lr.AddRule(Sdf.Path(path), {"all": R.AllRule, "only": R.OnlyRule, "none": R.NoneRule}[rule])
if mask:
    stage = Usd.Stage.OpenMasked(root, Usd.StagePopulationMask([Sdf.Path(p) for p in mask]), load=Usd.Stage.LoadAll)
else:
    stage = Usd.Stage.Open(root, load=Usd.Stage.LoadAll)
stage.SetLoadRules(lr)
out = []
for p in Usd.PrimRange.Stage(stage, Usd.PrimAllPrimsPredicate):
    vals = {}
    for a in p.GetAttributes():
        if not a.GetName().startswith("v_"):
            continue
        v = a.Get()
        if v is not None:
            vals[a.GetName()] = v
    out.append([str(p.GetPath()), p.IsLoaded(), p.HasPayload(), vals])
print(json.dumps(out))
'''

NAMES = ['A', 'B', 'C', 'D', 'E']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.layers = {}  # file name -> list of (path, arcs, attr) top-level prim trees
        self.n = 0

    def value(self):
        self.n += 1
        return self.n

    def prim(self, name, depth, layer_index, indent):
        """One prim spec with random arcs to layers with a higher index (no cycles)."""
        r = self.r
        arcs = []
        if layer_index + 1 < self.count:
            for _ in range(r.choice([0, 0, 1, 1, 2])):
                target = r.randrange(layer_index + 1, self.count)
                kind = r.choice(['payload', 'payload', 'references'])
                tpath = '/' + r.choice(self.tops[target])
                if r.random() < 0.3:
                    tpath += '/' + r.choice(['K0', 'K1'])
                arcs.append((kind, f'@./L{target}.usda@<{tpath}>'))
        meta = ''
        if arcs:
            items = []
            for kind in ('payload', 'references'):
                xs = list(dict.fromkeys(t for k, t in arcs if k == kind))
                if xs:
                    items.append(f'{indent}    prepend {kind} = [{", ".join(xs)}]')
            meta = ' (\n' + '\n'.join(items) + f'\n{indent})'
        lines = [f'{indent}def Xform "{name}"{meta}', f'{indent}{{',
                 f'{indent}    int v_{name} = {self.value()}']
        if depth > 0:
            for k in range(r.choice([0, 1, 2])):
                lines += self.prim(f'K{k}', depth - 1, layer_index, indent + '    ')
        lines.append(f'{indent}}}')
        return lines

    def scene(self, d):
        r = self.r
        self.count = r.choice([3, 4, 5])
        self.tops = [r.sample(NAMES, r.choice([2, 3])) for _ in range(self.count)]
        for i in range(self.count):
            text = ['#usda 1.0', '']
            for name in self.tops[i]:
                text += self.prim(name, 2, i, '')
                text.append('')
            with open(os.path.join(d, f'L{i}.usda'), 'w') as f:
                f.write('\n'.join(text))
        paths = ['/' + n for n in self.tops[0]]
        paths += [p + '/K0' for p in paths] + [p + '/K1' for p in paths] + [p + '/K0/K1' for p in paths]
        rules = []
        start = r.choice(['all', 'none', 'none'])
        if start == 'none':
            rules.append(['/', 'none'])
        for _ in range(r.choice([0, 1, 2, 3])):
            rules.append([r.choice(paths), r.choice(['all', 'only', 'none'])])
        mask = r.sample(paths, r.choice([1, 2])) if r.random() < 0.3 else []
        return os.path.join(d, 'L0.usda'), rules, mask


def freeusd_dump(tool, root, rules, mask):
    args = [tool, '--load-state', '--times', '0']
    if rules:
        args += ['--load-rules', ','.join(f'{p}:{k}' for p, k in rules)]
    if mask:
        args += ['--mask', ','.join(mask)]
    out = subprocess.run(args + [root], capture_output=True, text=True)
    if out.returncode != 0:
        return None, out.stderr
    res = []
    for p in json.loads(out.stdout)['prims']:
        if p['path'].startswith('/__Prototype'):
            continue
        vals = {n: a['default'] for n, a in p.get('attrs', {}).items() if a.get('default') is not None}
        res.append([p['path'], p['loaded'], p['hasPayload'], vals])
    return res, ''


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_load_{seed}_')
    root, rules, mask = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(rules), json.dumps(mask)],
                       capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    mine, err = freeusd_dump(tool, root, rules, mask)
    if mine is None:
        return False, d, ['freeusd failed: ' + err[-300:]]
    diffs = []
    tp, mp = [x[0] for x in theirs], [x[0] for x in mine]
    if tp != mp:
        diffs.append(f'prims: freeusd={mp} openusd={tp}')
    mine_by = {x[0]: x for x in mine}
    for path, loaded, has, vals in theirs:
        m = mine_by.get(path)
        if not m:
            continue
        if m[1] != loaded or m[2] != has:
            diffs.append(f'{path} loaded/hasPayload: freeusd={m[1]},{m[2]} openusd={loaded},{has}')
        if m[3] != vals:
            diffs.append(f'{path} values: freeusd={m[3]} openusd={vals}')
    if diffs:
        diffs.insert(0, f'rules={rules} mask={mask}')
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
            print(f'seed {s}: {len(diffs) - 1} differences ({d})')
            for x in diffs[:7]:
                print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d):
                os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'load rules: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

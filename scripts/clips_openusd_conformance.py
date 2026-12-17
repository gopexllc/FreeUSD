#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: value clips in freeusd::compose against OpenUSD.

Generates random scenes: a root layer with sublayers (a stronger layer, the layer that anchors
the clips, a weaker layer, with random layer offsets), clip sets with random asset paths,
active and times mappings (including jumps), clipSets ordering, template clips and clips on an
ancestor prim. Attribute values at many stage times and time sample lists are compared between
FreeUSD (freeusd_composedump) and OpenUSD (pxr.Usd, used only as a local black box; nothing it
produces is stored in the repository).

    python3 scripts/clips_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import math
import os
import random
import subprocess
import sys
import tempfile

TIMES = [-7, -1, 0, 0.5, 1, 2, 2.5, 3, 4.75, 5, 6, 7.5, 9.99, 10, 11, 12.5, 15, 17, 20, 22.5, 30, 41]
ATTRS = ['/W.a', '/W.b', '/W.c', '/W/Kid.k', '/W/Kid.a']

ORACLE = '''
import json, sys
from pxr import Usd
stage = Usd.Stage.Open(sys.argv[1])
times = json.loads(sys.argv[2])
out = {}
for p in json.loads(sys.argv[3]):
    a = stage.GetAttributeAtPath(p)
    if not a:
        continue
    out[p] = {"samples": [round(t, 6) for t in a.GetTimeSamples()],
              "at": [a.Get(t) for t in times]}
print(json.dumps(out))
'''


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def samples(self, lo=-2, hi=14):
        r = self.r
        ts = sorted(set(round(r.uniform(lo, hi) * 2) / 2 for _ in range(r.randint(1, 4))))
        return '{ ' + ', '.join(f'{t:g}: {r.randint(-50, 50)}' for t in ts) + ' }'

    def clip_layer(self, kid):
        r = self.r
        body = ''
        for a in 'abc':
            if r.random() < 0.6: body += f'    double {a}.timeSamples = {self.samples()}\n'
            elif r.random() < 0.2: body += f'    double {a} = {r.randint(-9, 9)}\n'
        if kid:
            k = ''
            for a in 'ka':
                if r.random() < 0.6: k += f'        double {a}.timeSamples = {self.samples()}\n'
            body += f'    over "Kid"\n    {{\n{k}    }}\n'
        return f'#usda 1.0\n\nover "Model"\n{{\n{body}}}\n'

    def mapping(self, n_clips):
        r = self.r
        active = []
        t = r.choice([0, -2, 1])
        for i in range(n_clips):
            active.append((t, i))
            t += r.choice([3, 5, 10])
        times = None
        if r.random() < 0.75:
            times = []
            s, c = r.choice([0, -1]), r.choice([0, 2])
            for _ in range(r.randint(1, 4)):
                times.append((s, c))
                if r.random() < 0.3:  # a jump
                    c = r.choice([0, 1, 5])
                    times.append((s, c))
                ds = r.choice([2.5, 5, 10])
                s += ds
                c += ds * r.choice([1, 1, 0.5, 2])
            times.append((s, c))
            # Dedupe identical consecutive entries.
            ded = []
            for e in times:
                if not ded or ded[-1] != e: ded.append(e)
            times = ded
        return active, times

    def scene(self, d):
        r = self.r
        sets = []
        n_sets = r.choice([1, 1, 2])
        clip_files = 0
        for si in range(n_sets):
            name = r.choice(['default', 'alpha', 'beta', 'zed'])
            if any(s[0] == name for s in sets): continue
            if r.random() < 0.15:
                # Template clips.
                start, stride = r.choice([0, 1]), r.choice([1, 2, 5])
                end = start + stride * r.randint(1, 3)
                t = start
                while t <= end + 1e-9:
                    with open(os.path.join(d, f'tpl_{name}.{int(t):03d}.usda'), 'w') as f:
                        f.write(self.clip_layer(r.random() < 0.5))
                    t += stride
                body = (f'            string templateAssetPath = "./tpl_{name}.###.usda"\n'
                        f'            string primPath = "/Model"\n'
                        f'            double templateStartTime = {start}\n'
                        f'            double templateEndTime = {end}\n'
                        f'            double templateStride = {stride}\n')
                sets.append((name, body))
                continue
            n = r.randint(1, 3)
            paths = []
            for i in range(n):
                fn = f'clip{clip_files}.usda'
                clip_files += 1
                with open(os.path.join(d, fn), 'w') as f:
                    f.write(self.clip_layer(r.random() < 0.6))
                paths.append(f'@./{fn}@')
            active, times = self.mapping(n)
            body = (f'            asset[] assetPaths = [{", ".join(paths)}]\n'
                    f'            string primPath = "/Model"\n'
                    f'            double2[] active = [{", ".join(f"({a:g}, {b})" for a, b in active)}]\n')
            if times: body += f'            double2[] times = [{", ".join(f"({a:g}, {b:g})" for a, b in times)}]\n'
            sets.append((name, body))
        clips = '    clips = {\n' + ''.join(f'        dictionary {n} = {{\n{b}        }}\n' for n, b in sets) + '    }\n'
        meta = clips
        if len(sets) > 1 and r.random() < 0.5:
            order = [n for n, _ in sets]
            r.shuffle(order)
            meta += f'    clipSets = [{", ".join(repr(n).replace(chr(39), chr(34)) for n in order)}]\n'
        anchor_attrs = ''
        for a in 'abc':
            x = r.random()
            if x < 0.25: anchor_attrs += f'    double {a}.timeSamples = {self.samples()}\n'
            elif x < 0.4: anchor_attrs += f'    double {a} = {r.randint(-9, 9)}\n'
            elif x < 0.8: anchor_attrs += f'    double {a}\n'
        kid = '    def "Kid"\n    {\n        double k\n        double a\n    }\n'
        anchor = f'#usda 1.0\n\ndef "W" (\n{meta})\n{{\n{anchor_attrs}{kid}}}\n'
        with open(os.path.join(d, 'anchor.usda'), 'w') as f: f.write(anchor)
        for which in ('strong', 'weak'):
            body = ''
            for a in 'abc':
                x = r.random()
                p = 0.15 if which == 'strong' else 0.5
                if x < p: body += f'    double {a}.timeSamples = {self.samples()}\n'
                elif x < p + 0.2: body += f'    double {a} = {r.randint(-9, 9)}\n'
            kk = ''
            if r.random() < 0.3: kk = f'        double k = {r.randint(-9, 9)}\n'
            with open(os.path.join(d, which + '.usda'), 'w') as f:
                f.write(f'#usda 1.0\n\nover "W"\n{{\n{body}    over "Kid"\n    {{\n{kk}    }}\n}}\n')
        off = ''
        if r.random() < 0.3:
            off = f' (offset = {r.choice([1, 2.5, -3])}; scale = {r.choice([1, 2, 0.5])})'
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write(f'#usda 1.0\n(\n    subLayers = [@./strong.usda@, @./anchor.usda@{off}, @./weak.usda@]\n)\n')
        return os.path.join(d, 'root.usda')


def close(a, b):
    if a is None or b is None: return a is None and b is None
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return math.isclose(a, b, rel_tol=1e-6, abs_tol=1e-6)
    return a == b


def freeusd_dump(tool, root):
    times = ','.join(str(t) for t in TIMES)
    out = subprocess.run([tool, '--times', times, root], capture_output=True, text=True)
    if out.returncode != 0: return None, out.stderr
    data = json.loads(out.stdout)
    res = {}
    for p in data['prims']:
        for name, a in p.get('attrs', {}).items():
            path = p['path'] + '.' + name
            if path not in ATTRS: continue
            at = [x[0] if isinstance(x, list) and len(x) == 1 else x for x in a.get('at', [])]
            res[path] = {'samples': [round(t, 6) for t in a.get('samples') or []], 'at': at}
    return res, ''


def run_seed(seed, tool, oracle, keep):
    d = tempfile.mkdtemp(prefix=f'freeusd_clips_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, json.dumps(TIMES), json.dumps(ATTRS)],
                       capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    mine, err = freeusd_dump(tool, root)
    if mine is None: return False, d, ['freeusd failed: ' + err[-300:]]
    diffs = []
    for p, t in theirs.items():
        m = mine.get(p, {'samples': [], 'at': [None] * len(TIMES)})
        if [round(x, 4) for x in m['samples']] != [round(x, 4) for x in t['samples']]:
            diffs.append(f'{p} samples: freeusd={m["samples"]} openusd={t["samples"]}')
        bad = [(TIMES[i], m['at'][i] if i < len(m['at']) else '?', v) for i, v in enumerate(t['at'])
               if not close(m['at'][i] if i < len(m['at']) else '?', v)]
        if bad: diffs.append(f'{p} at (t, freeusd, openusd): {bad[:5]}')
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
        good, d, diffs = run_seed(s, a.tool, a.oracle_python, a.keep)
        if good is None:
            skipped += 1
        elif good:
            ok += 1
        else:
            print(f'seed {s}: {len(diffs)} differences ({d})')
            for x in diffs[:6]: print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d): os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'clips: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped: OpenUSD rejected the scene)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

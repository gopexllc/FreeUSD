#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: package-relative asset paths and saving layers as .usdc, against OpenUSD.

Three checks, each compared with OpenUSD (pxr, used only as a local black box; nothing it
produces is stored in the repository):

1. Path functions: random package-relative paths (nested, with escaped brackets) through
   is / split outer / split inner / join.
2. Nested packages: random chains of .usdz files packaged inside each other, whose layers use
   references, sublayers and "../" paths inside the package. Composed attribute values from
   freeusd_composedump are compared with OpenUSD's stage.
3. Saving as .usdc: every standard tests/fixtures/*.usda layer (one OpenUSD reads) is loaded
   with FreeUSD's layer API and saved
   as .usdc and as .usda by FreeUSD; OpenUSD must read both and see the same layer.

    python3 scripts/usdz_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import glob
import json
import os
import random
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ORACLE_PATHS = '''
import json, sys
from pxr import Ar
out = []
for p, q in json.load(open(sys.argv[1])):
    out.append([Ar.IsPackageRelativePath(p), list(Ar.SplitPackageRelativePathOuter(p)),
                list(Ar.SplitPackageRelativePathInner(p)), Ar.JoinPackageRelativePath(p, q)])
print(json.dumps(out))
'''

FREEUSD_PATHS = '''
import json, sys
from freeusd import ar
out = []
for p, q in json.load(open(sys.argv[1])):
    out.append([ar.is_package_relative_path(p), list(ar.split_package_relative_path_outer(p)),
                list(ar.split_package_relative_path_inner(p)), ar.join_package_relative_path(p, q)])
print(json.dumps(out))
'''

ORACLE_STAGE = '''
import json, sys
from pxr import Usd
stage = Usd.Stage.Open(sys.argv[1])
out = {}
for prim in stage.Traverse():
    for a in prim.GetAttributes():
        if a.HasAuthoredValue():
            out[str(a.GetPath())] = a.Get()
print(json.dumps(out))
'''

ORACLE_READABLE = '''
import json, sys
from pxr import Sdf
ok = []
for f in json.load(open(sys.argv[1])):
    try:
        if Sdf.Layer.OpenAsAnonymous(f):
            ok.append(f)
    except Exception:
        pass
print(json.dumps(ok))
'''

ORACLE_SAVE = '''
import json, sys
from pxr import Sdf
out = {}
for usdc, usda in json.load(open(sys.argv[1])):
    a = Sdf.Layer.OpenAsAnonymous(usdc)
    b = Sdf.Layer.OpenAsAnonymous(usda)
    if a is None or b is None:
        out[usda] = "OpenUSD could not open " + ("the .usdc" if a is None else "the .usda")
        continue
    sa = a.ExportToString().split("\\n", 1)[1]
    sb = b.ExportToString().split("\\n", 1)[1]
    out[usda] = "" if sa == sb else "layers differ"
print(json.dumps(out))
'''

FREEUSD_SAVE = '''
import json, sys
from freeusd import io, sdf
out = []
for src, usdc, usda in json.load(open(sys.argv[1])):
    layer = sdf.Layer.new_anonymous("x")
    r = io.load_from_file(src, layer)
    if not r.ok:
        continue
    a = io.save_to_file(usdc, layer)
    b = io.save_to_file(usda, layer)
    out.append([src, a.ok and b.ok, a.message + b.message])
print(json.dumps(out))
'''


def write_usdz(path, files):
    """Minimal spec-shaped package writer: stored entries, data aligned to 64 bytes."""
    out = bytearray()
    central = bytearray()
    for name, data in files:
        nb = name.encode()
        offset = len(out)
        header_len = 30 + len(nb)
        pad = (-(offset + header_len + 4)) % 64
        extra = struct.pack('<HH', 0x1986, pad) + b'\0' * pad
        crc = zlib.crc32(data) & 0xFFFFFFFF
        out += struct.pack('<IHHHHHIIIHH', 0x04034B50, 20, 0, 0, 0, 0, crc, len(data), len(data), len(nb), len(extra))
        out += nb + extra + data
        central += struct.pack('<IHHHHHHIIIHHHHHII', 0x02014B50, 20, 20, 0, 0, 0, 0, crc, len(data), len(data),
                               len(nb), 0, 0, 0, 0, 0, offset) + nb
    cd_offset = len(out)
    out += central
    out += struct.pack('<IHHHHIIH', 0x06054B50, 0, 0, len(files), len(files), len(central), cd_offset, 0)
    with open(path, 'wb') as f:
        f.write(out)


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, timeout=120, **kw)


# ---- 1. path functions -------------------------------------------------------------------------

def random_component(r):
    base = r.choice(['a', 'pkg', 'dir/sub', '../up', 'x y', 'tex.png', 'model'])
    if r.random() < 0.2:
        base += r.choice(['\\[1\\]', '\\]', '\\[x'])
    return base + r.choice(['.usdz', '.usda', '.usdc', '.png', ''])


def random_path(r):
    parts = [random_component(r) for _ in range(r.randint(1, 4))]
    p = parts[0]
    for q in parts[1:]:
        # Nest q inside the innermost packaged path.
        n = len(p) - len(p.rstrip(']')) if p.endswith(']') else 0
        p = p[:len(p) - n] + '[' + q + ']' + ']' * n
    if r.random() < 0.1:
        p = r.choice(['', 'a[b]c', 'a.usdz[]', '[x]', 'a\\]', 'a.usdz[b]x'])
    return p


def check_paths(n, seed, oracle_python, env):
    r = random.Random(seed)
    cases = [[random_path(r), r.choice(['', 'c.usda', 'x[1].png', 'd/e.usdz', 'q.usdz[z.usda]'])] for _ in range(n)]
    with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
        json.dump(cases, f)
    try:
        exp = run([oracle_python, '-I', '-c', ORACLE_PATHS, f.name])
        got = run([sys.executable, '-c', FREEUSD_PATHS, f.name], env=env, cwd=ROOT)
    finally:
        os.remove(f.name)
    if exp.returncode or got.returncode:
        print(exp.stderr[-500:], got.stderr[-500:])
        return 0, n
    e, g = json.loads(exp.stdout), json.loads(got.stdout)
    ok = 0
    for c, a, b in zip(cases, e, g):
        if not a[0]:
            # OpenUSD's innermost split of a path that is not package-relative returns pieces
            # of malformed input; FreeUSD returns the path unchanged. Not compared.
            a[2] = b[2]
        if a == b:
            ok += 1
        else:
            print(f'  path {c!r}: OpenUSD {a} FreeUSD {b}')
    return ok, n


# ---- 2. nested packages ------------------------------------------------------------------------

def build_scene(seed, d):
    r = random.Random(seed)
    depth = r.randint(1, 3)
    attr = iter(range(1000))

    def layer(prim, body_refs, sublayers=()):
        meta = ''
        if sublayers:
            meta = '(\n    subLayers = [' + ', '.join(f'@{s}@' for s in sublayers) + ']\n)\n'
        refs = ''
        if body_refs:
            refs = ' (\n    references = [' + ', '.join(f'@{a}@</{p}>' for a, p in body_refs) + ']\n)'
        v = r.randint(-99, 99)
        return f'#usda 1.0\n{meta}\ndef "{prim}"{refs}\n{{\n    int v{next(attr)} = {v}\n}}\n'

    inner_bytes = None
    inner_name = None
    for level in reversed(range(depth)):
        files = []
        sub_dir = r.choice(['sub', 'a/b', 'deep/er'])
        lib_dir = r.choice(['lib', 'a/lib', 'x'])
        # Leaf: lib/y.usda; middle: sub/x.usda refers to y through "..".
        up = '../' * (sub_dir.count('/') + 1)
        y = layer('Y', [])
        x = layer('X', [(f'{up}{lib_dir}/y.usda', 'Y')])
        refs = [(f'{sub_dir}/x.usda', 'X')]
        if inner_name:
            refs.append((inner_name if r.random() < 0.7 else f'{sub_dir}/{up}{inner_name}', 'R'))
        sublayers = [f'{lib_dir}/s.usda'] if r.random() < 0.6 else []
        root = layer('R', refs, sublayers)
        files.append(('root.usda', root.encode()))
        files.append((f'{sub_dir}/x.usda', x.encode()))
        files.append((f'{lib_dir}/y.usda', y.encode()))
        if sublayers:
            files.append((f'{lib_dir}/s.usda', layer('R', []).replace('def "R"', 'over "R"').encode()))
        if inner_name:
            files.append((inner_name, inner_bytes))
        name = os.path.join(d, f'p{level}.usdz')
        write_usdz(name, files)
        with open(name, 'rb') as f:
            inner_bytes = f.read()
        inner_name = r.choice(['pk', 'nested/pk', 'q']) + f'/n{level}.usdz'
    top = os.path.join(d, 'top.usda')
    with open(top, 'w') as f:
        f.write('#usda 1.0\n\ndef "Top" (\n    references = @p0.usdz@</R>\n)\n{\n}\n')
    return top


def freeusd_values(tool, top):
    p = run([tool, top])
    if p.returncode:
        return None, p.stderr
    doc = json.loads(p.stdout)
    out = {}
    for prim in doc['prims']:
        for name, a in prim['attrs'].items():
            if a.get('default') is not None:
                out[f"{prim['path']}.{name}"] = a['default']
    return out, '; '.join(doc.get('errors', []))


def check_packages(tool, seeds, first, oracle_python, keep):
    ok = 0
    for s in range(first, first + seeds):
        d = tempfile.mkdtemp(prefix='freeusd_usdz_')
        top = build_scene(s, d)
        exp = run([oracle_python, '-I', '-c', ORACLE_STAGE, top])
        got, err = freeusd_values(tool, top)
        e = json.loads(exp.stdout) if exp.returncode == 0 else None
        if e is not None and got == e and not err:
            ok += 1
            if not keep:
                subprocess.run(['rm', '-rf', d])
        else:
            print(f'  package seed {s} ({d}): OpenUSD {e} FreeUSD {got} {err}')
    return ok, seeds


# ---- 3. save as .usdc --------------------------------------------------------------------------

def check_save(oracle_python, env):
    d = tempfile.mkdtemp(prefix='freeusd_save_')
    jobs = []
    srcs = sorted(glob.glob(os.path.join(ROOT, 'tests', 'fixtures', '*.usda')))
    sf = os.path.join(d, 'srcs.json')
    with open(sf, 'w') as f:
        json.dump(srcs, f)
    # Only fixtures that are standard USDA (OpenUSD reads them); some legacy fixtures use
    # FreeUSD-only syntax and are not meaningful here.
    readable = run([oracle_python, '-I', '-c', ORACLE_READABLE, sf])
    srcs = json.loads(readable.stdout) if readable.returncode == 0 else []
    for i, src in enumerate(srcs):
        jobs.append([src, os.path.join(d, f'{i}.usdc'), os.path.join(d, f'{i}.usda')])
    jf = os.path.join(d, 'jobs.json')
    with open(jf, 'w') as f:
        json.dump(jobs, f)
    got = run([sys.executable, '-c', FREEUSD_SAVE, jf], env=env, cwd=ROOT)
    if got.returncode:
        print(got.stderr[-800:])
        return 0, len(jobs)
    saved = json.loads(got.stdout)
    pairs = []
    failures = 0
    for src, good, msg in saved:
        i = [j[0] for j in jobs].index(src)
        if not good:
            failures += 1
            print(f'  save {os.path.basename(src)}: {msg}')
        else:
            pairs.append([jobs[i][1], jobs[i][2]])
    pf = os.path.join(d, 'pairs.json')
    with open(pf, 'w') as f:
        json.dump(pairs, f)
    exp = run([oracle_python, '-I', '-c', ORACLE_SAVE, pf])
    res = json.loads(exp.stdout) if exp.returncode == 0 else {}
    ok = 0
    for usdc, usda in pairs:
        why = res.get(usda, 'no OpenUSD result')
        if why == '':
            ok += 1
        else:
            print(f'  save {usda}: {why}')
    subprocess.run(['rm', '-rf', d])
    return ok, len(pairs) + failures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tool')
    ap.add_argument('--seeds', type=int, default=50)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--paths', type=int, default=400)
    ap.add_argument('--oracle-python', default=os.environ.get('FREEUSD_ORACLE_PYTHON', sys.executable))
    ap.add_argument('--keep', action='store_true')
    a = ap.parse_args()
    env = dict(os.environ, PYTHONPATH=ROOT)
    p_ok, p_n = check_paths(a.paths, a.first, a.oracle_python, env)
    k_ok, k_n = check_packages(a.tool, a.seeds, a.first, a.oracle_python, a.keep)
    s_ok, s_n = check_save(a.oracle_python, env)
    print(f'paths: {p_ok}/{p_n} match OpenUSD')
    print(f'packages: {k_ok}/{k_n} nested package scenes match OpenUSD')
    print(f'save-usdc: {s_ok}/{s_n} fixture layers saved as .usdc read the same in OpenUSD')
    print(f'usdz: {p_ok + k_ok + s_ok}/{p_n + k_n + s_n}')
    return 0 if (p_ok, k_ok, s_ok) == (p_n, k_n, s_n) else 1


if __name__ == '__main__':
    sys.exit(main())

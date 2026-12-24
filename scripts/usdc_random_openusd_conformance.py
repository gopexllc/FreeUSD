#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Randomized black-box check of the FreeUSD crate reader and writer against OpenUSD.

OpenUSD (the `usd-core` package from PyPI) is used only as an external program (see
docs/clean-room-policy.md). Generated files stay in a temporary directory and are never
checked in.

Usage:
    /tmp/oracle/bin/python scripts/usdc_random_openusd_conformance.py build/src/freeusd_usdcdump [--seeds N] [--first K]

Each seed generates a random USDA layer (every scalar and array value type, short and long
arrays so that compression is used, time samples, dictionaries, list ops of every kind,
references and payloads with offsets, variants, relationships and connections, layer and prim
metadata) and checks, at a crate version picked from 0.4.0 to 0.13.0:
  read:    OpenUSD writes the layer as .usdc at that version; FreeUSD converts it to USDA and
           OpenUSD must parse a layer identical to its own.
  rewrite: FreeUSD decodes OpenUSD's file and writes it again at that version; OpenUSD must
           read an identical layer.
  write:   FreeUSD converts the USDA text to .usdc at that version; OpenUSD must read a layer
           identical to the text.
"""
import os, random, subprocess, sys, tempfile

VERSIONS = ['0.4.0', '0.5.0', '0.6.0', '0.7.0', '0.8.0', '0.9.0', '0.10.0', '0.11.0', '0.12.0', '0.13.0']

SCALARS = {
    'bool': lambda r: r.choice(['true', 'false']),
    'uchar': lambda r: str(r.randrange(256)),
    'int': lambda r: str(r.randrange(-2**31, 2**31)),
    'uint': lambda r: str(r.randrange(2**32)),
    'int64': lambda r: str(r.randrange(-2**63, 2**63)),
    'uint64': lambda r: str(r.randrange(2**64)),
    'half': lambda r: r.choice(['0', '1', '-2', '0.5', '65504', '0.25']),
    'float': lambda r: r.choice(['0', '1', '-3', '0.5', '1e-7', '3.25', '100000']),
    'double': lambda r: r.choice(['0', '1', '-7', '0.1', '1e300', '2.5', '-0.000123']),
    'timecode': lambda r: r.choice(['0', '1.5', '-24', '100']),
    'string': lambda r: '"' + r.choice(['', 'a', 'hello world', 'tab\\tquote\\"', 'uni\u00e9']) + '"',
    'token': lambda r: '"' + r.choice(['', 'x', 'tokenValue', 'a:b']) + '"',
    'asset': lambda r: '@' + r.choice(['a.usda', './b/c.usdc', 'pkg.usdz[in.usda]']) + '@',
}


def tup(r, n, gen):
    return '(' + ', '.join(gen(r) for _ in range(n)) + ')'


def f_small(r):
    return r.choice(['0', '1', '-2', '0.5', '3.25', '7'])


VECS = {}
for base, gen in (('half', f_small), ('float', f_small), ('double', f_small), ('int', lambda r: str(r.randrange(-50, 50)))):
    for n in (2, 3, 4):
        VECS[f'{base}{n}'] = (lambda n, gen: lambda r: tup(r, n, gen))(n, gen)
for role, base in (('point3f', 3), ('normal3d', 3), ('color3h', 3), ('color4f', 4), ('texCoord2d', 2), ('vector3f', 3)):
    VECS[role] = (lambda n: lambda r: tup(r, n, f_small))(base)
for q in ('quath', 'quatf', 'quatd'):
    VECS[q] = lambda r: tup(r, 4, f_small)
for m in (2, 3, 4):
    VECS[f'matrix{m}d'] = (lambda m: lambda r: '(' + ', '.join(tup(r, m, f_small) for _ in range(m)) + ')')(m)
VECS['frame4d'] = VECS['matrix4d']

ALL = dict(SCALARS)
ALL.update(VECS)


def array(r, gen):
    n = r.choice([0, 1, 3, 15, 16, 17, 40, 200])
    style = r.random()
    if style < 0.3 and n:
        pool = [gen(r) for _ in range(r.randrange(1, 4))]  # few distinct values: lookup table
        items = [r.choice(pool) for _ in range(n)]
    else:
        items = [gen(r) for _ in range(n)]
    return '[' + ', '.join(items) + ']'


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.n = 0

    def name(self, p='n'):
        self.n += 1
        return f'{p}{self.n}'

    def attr(self, ind):
        r = self.r
        typ = r.choice(list(ALL))
        gen = ALL[typ]
        is_array = r.random() < 0.5 and typ not in ('timecode',)
        t = typ + ('[]' if is_array else '')
        val = (lambda: array(r, gen)) if is_array else (lambda: gen(r))
        L = []
        pre = r.choice(['', 'custom ', 'uniform '])
        nm = self.name('a')
        if r.random() < 0.2:
            L.append(f'{ind}{pre}{t} {nm}.timeSamples = {{')
            for k in sorted(r.sample(range(-5, 30), r.randrange(1, 4))):
                L.append(f'{ind}    {k}: {"None" if r.random() < 0.1 else val()},')
            L.append(f'{ind}}}')
            return L
        meta = []
        if r.random() < 0.2:
            meta.append(f'{ind}    doc = "d"')
        if r.random() < 0.2:
            meta.append(f'{ind}    customData = {{\n{ind}        int k = {r.randrange(9)}\n{ind}        string s = "v"\n{ind}    }}')
        if r.random() < 0.15:
            meta.append(f'{ind}    interpolation = "vertex"')
        v = 'None' if r.random() < 0.05 else val()
        if meta:
            L.append(f'{ind}{pre}{t} {nm} = {v} (')
            L += meta
            L.append(f'{ind})')
        else:
            L.append(f'{ind}{pre}{t} {nm} = {v}')
        return L

    def listop(self, kind, items):
        r = self.r
        op = r.choice(['', 'prepend ', 'append ', 'delete '])
        k = r.randrange(0 if op == '' else 1, min(3, len(items)) + 1)
        chosen = r.sample(items, k)
        if k == 1 and kind != 'apiSchemas' and r.random() < 0.5:
            return f'{op}{kind} = {chosen[0]}'
        return f'{op}{kind} = [' + ', '.join(chosen) + ']'

    def prim(self, ind, depth, paths):
        r = self.r
        nm = self.name('P')
        L = []
        spec = r.choice(['def', 'def', 'over', 'class'])
        typ = r.choice(['', 'Xform ', 'Scope ', 'Mesh '])
        meta = []
        refs = ['@r.usda@</R>', '@r.usda@</R> (offset = 2; scale = 0.5)', '</Other>', '@r.usda@']
        pays = ['@p.usda@</P>', '@p.usda@</P> (offset = 1)', '</Q>']
        if r.random() < 0.3:
            meta.append(self.listop('references', refs))
        if r.random() < 0.3:
            meta.append(self.listop('payload', pays))
        if r.random() < 0.2:
            meta.append(self.listop('inherits', ['</C1>', '</C2>']))
        if r.random() < 0.15:
            meta.append(self.listop('specializes', ['</S1>']))
        if r.random() < 0.2:
            meta.append(self.listop('apiSchemas', ['"A1"', '"A2:x"']))
        if r.random() < 0.2:
            meta.append(f'kind = "{r.choice(["component", "group"])}"')
        if r.random() < 0.15:
            meta.append(f'active = {r.choice(["true", "false"])}')
        if r.random() < 0.1:
            meta.append('instanceable = true')
        if r.random() < 0.2:
            meta.append('variants = {\n' + ind + '        string v = "x"\n' + ind + '    }')
            meta.append('prepend variantSets = "v"')
        if r.random() < 0.15:
            meta.append(f'assetInfo = {{\n{ind}        asset identifier = @id.usda@\n{ind}        string name = "n"\n{ind}    }}')
        head = f'{ind}{spec} {typ}"{nm}"'
        if meta:
            L.append(head + ' (')
            for m in meta:
                L.append(f'{ind}    {m}')
            L.append(f'{ind})')
        else:
            L.append(head)
        L.append(f'{ind}{{')
        for _ in range(r.randrange(0, 5)):
            L += self.attr(ind + '    ')
        if r.random() < 0.3:
            L.append(f'{ind}    rel {self.name("r")} = [{", ".join(r.sample(paths, r.randrange(0, 3)))}]')
        if r.random() < 0.2:
            L.append(f'{ind}    float {self.name("c")}.connect = </X.y>')
        if depth < 2:
            for _ in range(r.randrange(0, 3)):
                L += self.prim(ind + '    ', depth + 1, paths)
        if r.random() < 0.15:
            L.append(f'{ind}    variantSet "v" = {{')
            for vn in ('x', 'y'):
                L.append(f'{ind}        "{vn}" {{')
                L += self.attr(ind + '            ')
                L.append(f'{ind}        }}')
            L.append(f'{ind}    }}')
        L.append(f'{ind}}}')
        return L

    def layer(self):
        r = self.r
        L = ['#usda 1.0', '(']
        L.append('    defaultPrim = "P1"')
        if r.random() < 0.5:
            L.append(f'    timeCodesPerSecond = {r.choice([24, 30, 48])}')
            L.append(f'    startTimeCode = {r.randrange(0, 10)}')
            L.append(f'    endTimeCode = {r.randrange(10, 100)}')
        if r.random() < 0.3:
            L.append('    subLayers = [@s1.usda@, @s2.usda@ (offset = 3)]')
        if r.random() < 0.3:
            L.append('    customLayerData = {\n        string creator = "gen"\n        double[] nums = [1, 2]\n    }')
        L.append(')')
        L.append('')
        paths = ['</P1>', '</X>', '</X.y>', '</P1/n2>']
        for _ in range(r.randrange(1, 4)):
            L += self.prim('', 0, paths)
            L.append('')
        return '\n'.join(L) + '\n'


WRITE_AT = r'''
import sys
from pxr import Sdf
l = Sdf.Layer.FindOrOpen(sys.argv[1])
if not l: sys.exit(3)
l.Export(sys.argv[2])
'''

SAME = r'''
import sys
from pxr import Sdf
def load(p):
    if p.endswith('.txt'):
        l = Sdf.Layer.CreateAnonymous('.usda'); l.ImportFromString(open(p).read()); return l
    return Sdf.Layer.FindOrOpen(p)
a, b = load(sys.argv[1]), load(sys.argv[2])
if a is None or b is None: print('cannot open'); sys.exit(2)
x, y = a.ExportToString(), b.ExportToString()
if x == y: sys.exit(0)
import difflib
print(''.join(list(difflib.unified_diff(x.splitlines(1), y.splitlines(1), n=1))[2:12]))
sys.exit(1)
'''


def py(args, env=None):
    e = dict(os.environ, PXR_USDC_EMIT_DEPRECATION_WARNINGS='0')
    if env:
        e.update(env)
    return subprocess.run([sys.executable, '-I', '-c'] + args, capture_output=True, text=True, env=e, timeout=120)


def crate_version(path):
    with open(path, 'rb') as f:
        b = f.read(11)
    return f'{b[8]}.{b[9]}.{b[10]}'


def main():
    dump = sys.argv[1] if len(sys.argv) > 1 else 'build/src/freeusd_usdcdump'
    seeds = int(sys.argv[sys.argv.index('--seeds') + 1]) if '--seeds' in sys.argv else 100
    first = int(sys.argv[sys.argv.index('--first') + 1]) if '--first' in sys.argv else 0
    out = tempfile.mkdtemp(prefix='freeusd_usdc_random_')
    ok = skipped = bad_oracle = 0
    for seed in range(first, first + seeds):
        r = random.Random(seed * 7919)
        version = r.choice(VERSIONS)
        d = os.path.join(out, str(seed))
        os.makedirs(d)
        src = os.path.join(d, 'src.usda')
        with open(src, 'w') as f:
            f.write(Gen(seed).layer())
        theirs = os.path.join(d, 'openusd.usdc')
        w = py([WRITE_AT, src, theirs], {'USD_WRITE_NEW_USDC_FILES_AS_VERSION': version})
        if w.returncode:
            skipped += 1
            continue
        # OpenUSD 26.11 cannot read some files it wrote after raising the version part way
        # through (arrays written before the raise keep the older layout). Then only FreeUSD's
        # own write is checked.
        own_ok = py([SAME, src, theirs]).returncode == 0
        if not own_ok:
            bad_oracle += 1
        fails = []
        # read
        conv = subprocess.run([dump, '--usda', theirs], capture_output=True, text=True) if own_ok else None
        if conv is None:
            pass
        elif conv.returncode:
            fails.append('read: ' + conv.stderr.strip()[:200])
        else:
            mine_txt = os.path.join(d, 'freeusd.txt')
            with open(mine_txt, 'w') as f:
                f.write(conv.stdout)
            c = py([SAME, theirs, mine_txt])
            if c.returncode:
                fails.append('read: ' + c.stdout.strip()[:600])
        # rewrite and write
        checks = (('rewrite', ['--rewrite', theirs]), ('write', ['--from-usda', src]))
        for name, cmd in checks if own_ok else checks[1:]:
            dst = os.path.join(d, f'freeusd_{name}.usdc')
            m = subprocess.run([dump, '--write-version', version] + cmd + [dst], capture_output=True, text=True)
            if m.returncode:
                fails.append(f'{name}: ' + m.stderr.strip()[:200])
                continue
            c = py([SAME, theirs if name == 'rewrite' else src, dst])
            if c.returncode:
                fails.append(f'{name} ({crate_version(dst)}): ' + c.stdout.strip()[:600])
        if fails:
            print(f'seed {seed} (crate {version}, OpenUSD wrote {crate_version(theirs)}): {d}')
            for x in fails:
                print('    ' + x.replace('\n', '\n    '))
        else:
            ok += 1
            for x in os.listdir(d):
                os.remove(os.path.join(d, x))
            os.rmdir(d)
    print(f'usdc random: {ok}/{seeds - skipped} seeds match OpenUSD ({skipped} skipped: OpenUSD rejected the layer; '
          f'{bad_oracle} checked for writing only: OpenUSD could not read back its own file)')
    sys.exit(0 if ok == seeds - skipped else 1)


if __name__ == '__main__':
    main()

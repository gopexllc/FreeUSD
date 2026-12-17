#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: collections and path expressions in freeusd::compose against OpenUSD.

Generates random scenes (prim trees with kinds, types, specifiers, variants, applied API
schemas, deactivated prims, a referenced asset) carrying random collections on /W: some use
includes/excludes/includeRoot, others membership expressions built from random patterns,
predicates and set operators. Each collection's included paths are computed by FreeUSD
(freeusd_composedump --collection) and by OpenUSD (pxr.Usd, used only as a local black box;
nothing it produces is stored in the repository).

    python3 scripts/collection_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import os
import random
import subprocess
import sys
import tempfile

ORACLE = '''
import sys
from pxr import Usd
stage = Usd.Stage.Open(sys.argv[1])
prim = stage.GetPrimAtPath('/W')
for name in sys.argv[2:]:
    c = Usd.CollectionAPI(prim, name)
    try:
        paths = sorted(str(p) for p in Usd.CollectionAPI.ComputeIncludedPaths(c.ComputeMembershipQuery(), stage))
        print(name + ' ' + ' '.join(paths))
    except Exception as e:
        print(name + ' ERROR')
'''

NAMES = ['a', 'b', 'c', 'x', 'y', 'm']
TYPES = ['Xform', 'Xform', 'Mesh', 'Scope', 'Sphere', '']
KINDS = [None, None, 'component', 'group', 'assembly', 'subcomponent']
APIS = ['MaterialBindingAPI', 'GeomModelAPI', 'SkelBindingAPI']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.paths = []

    def prim(self, path, depth, indent, extra_meta=(), extra_body=()):
        r = self.r
        name = path.rsplit('/', 1)[1]
        spec = r.choices(['def', 'over', 'class'], [12, 1, 1])[0]
        typ = r.choice(TYPES)
        meta = list(extra_meta)
        kind = r.choice(KINDS)
        if kind: meta.append(f'kind = "{kind}"')
        if r.random() < 0.08: meta.append('active = false')
        roll, api = r.random(), r.choice(APIS)
        if roll < 0.25 and not extra_meta: meta.append(f'prepend apiSchemas = ["{api}"]')
        variants = r.random() < 0.25
        if variants:
            meta.append('variantSets = "v"')
            meta.append(f'variants = {{ string v = "{r.choice(["red", "blue"])}" }}')
        if r.random() < 0.15: meta.append('prepend references = @./asset.usda@</Asset>')
        head = f'{indent}{spec}{" " + typ if typ else ""} "{name}"'
        out = head + (' (\n' + ''.join(f'{indent}    {m}\n' for m in meta) + f'{indent})\n' if meta else '\n')
        out += f'{indent}{{\n'
        out += ''.join(f'{indent}    {l}\n' for l in extra_body)
        if r.random() < 0.5: out += f'{indent}    float foo = 1\n'
        if r.random() < 0.3: out += f'{indent}    double bar = 2\n'
        if r.random() < 0.2: out += f'{indent}    rel r\n'
        if variants:
            out += f'{indent}    variantSet "v" = {{\n{indent}        "red" {{\n{indent}        }}\n{indent}        "blue" {{\n{indent}        }}\n{indent}    }}\n'
        self.paths.append(path)
        if depth < 3:
            for n in r.sample(NAMES, r.randint(0, 3 if depth < 2 else 2)):
                out += self.prim(path + '/' + n, depth + 1, indent + '    ')
        out += f'{indent}}}\n'
        return out

    def pattern(self):
        r = self.r
        p = r.choice(self.paths)
        rel = p[len('/W/'):] if p.startswith('/W/') else None
        choices = [
            p, p + '//', p + '/*', p.rsplit('/', 1)[0] + '/*', '/W//', '//' + p.rsplit('/', 1)[1],
            '/W/[ab]', '/W/?', '/W/*/*', '/W//x', '//a//', '/W/' + r.choice(NAMES) + '*',
            '//{kind:component}', '//{kind:model}', '//{model}', '//{group}', '//{kind(component, group)}',
            '//{kind(group, strict=true)}', '//{isa:Gprim}', '//{isa:Xform}', '//{isa(Imageable, strict=true)}',
            '//{hasAPI:MaterialBindingAPI}', '//{variant(v=r*)}', '//{variant(v=blue)}', '/W/*{model}',
            '//{specifier:def}', '//{not model}', '//{model and isa:Xform}', '//{group or isa:Mesh}',
            '/W/{kind:component}//', '//{abstract}', '//{defined}', '/W/*.foo', '//*.bar', p + '.foo', p + '.*',
            '//{isa:Mesh}//', '//*{defined(false)}',
        ]
        if rel: choices += [rel, rel + '//', '../W/' + rel]
        return r.choice(choices)

    def expr(self, depth, refs, props=False):
        # Known gaps (see docs/collections.md): with expandPrimsAndProperties, complements and
        # predicates follow OpenUSD's incremental evaluation in ways not modeled yet, so those
        # expressions use plain patterns only.
        r = self.r
        if depth > 2 or r.random() < 0.45:
            if refs and r.random() < 0.12: return '%/W:' + r.choice(refs)
            p = self.pattern()
            while props and '{' in p: p = self.pattern()
            return p
        op = r.choice([' ', ' + ', ' & ', ' - ', '~', '()'])
        if op == '~' and props: op = ' + '
        if op == '~':
            inner = self.expr(depth + 1, refs, props)
            return '~' + (inner if not inner.startswith('~') else '(' + inner + ')')
        if op == '()': return '(' + self.expr(depth + 1, refs, props) + ')'
        return self.expr(depth + 1, refs, props) + op + self.expr(depth + 1, refs, props)

    def collections(self, count):
        r = self.r
        names, out = [], []
        self.rule_based = set()
        for i in range(count):
            name = f'c{i}'
            lines = []
            rule = r.choice(['expandPrims', 'expandPrimsAndProperties', 'explicitOnly'])
            lines.append(f'uniform token collection:{name}:expansionRule = "{rule}"')
            if r.random() < 0.45:
                inc = r.sample(self.paths, min(len(self.paths), r.randint(0, 3)))
                # Known gaps: including expression-based collections, and property paths in
                # includes, are not generated.
                rule_based = [n for n in names if n in self.rule_based]
                if rule_based and r.random() < 0.3: inc.append(f'/W.collection:{r.choice(rule_based)}')
                exc = r.sample(self.paths, min(len(self.paths), r.randint(0, 2)))
                if inc: lines.append(f'rel collection:{name}:includes = [' + ', '.join(f'<{p}>' for p in inc) + ']')
                if exc: lines.append(f'rel collection:{name}:excludes = [' + ', '.join(f'<{p}>' for p in exc) + ']')
                if r.random() < 0.2: lines.append(f'uniform bool collection:{name}:includeRoot = 1')
                self.rule_based.add(name)
            else:
                e = self.expr(0, [n for n in names if n not in self.rule_based], rule == 'expandPrimsAndProperties')
                lines.append(f'pathExpression collection:{name}:membershipExpression = "{e}"')
            names.append(name)
            out.append(lines)
        return names, out

    def scene(self, ncoll):
        # Collections refer to paths, so build the tree first, then again with them attached.
        state = self.r.getstate()
        self.prim('/W', 0, '', ['x'])
        paths = list(self.paths)
        names, colls = self.collections(ncoll)
        self.r.setstate(state)
        self.paths = []
        api = 'prepend apiSchemas = [' + ', '.join(f'"CollectionAPI:{n}"' for n in names) + ']'
        body = self.prim('/W', 0, '', [api], [l for c in colls for l in c])
        assert self.paths == paths
        return '#usda 1.0\n\n' + body, names


ASSET = '''#usda 1.0

def Xform "Asset" (
    kind = "component"
)
{
    float foo = 3
    def Mesh "geo"
    {
    }
    def Scope "x"
    {
        double bar = 1
    }
}
'''


def run_seed(seed, tool, oracle_python, keep_dir):
    g = Gen(seed)
    text, names = g.scene(6)
    d = tempfile.mkdtemp(prefix=f'freeusd_coll_{seed}_', dir=keep_dir)
    root = os.path.join(d, 'root.usda')
    with open(root, 'w') as f: f.write(text)
    with open(os.path.join(d, 'asset.usda'), 'w') as f: f.write(ASSET)
    o = subprocess.run([oracle_python, '-I', '-c', ORACLE, root] + names, capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = {}
    for line in o.stdout.splitlines():
        parts = line.split()
        theirs[parts[0]] = parts[1:]
    diffs = []
    for n in names:
        m = subprocess.run([tool, '--collection', f'/W.collection:{n}', root], capture_output=True, text=True)
        if theirs.get(n) == ['ERROR']:
            continue  # OpenUSD rejected the expression
        mine = sorted(m.stdout.split()) if m.returncode == 0 else ['ERROR: ' + m.stderr.strip()]
        if mine != sorted(theirs.get(n, [])):
            a, b = set(mine), set(theirs.get(n, []))
            diffs.append(f'{n}: extra={sorted(a - b)[:6]} missing={sorted(b - a)[:6]}')
    return not diffs, d, diffs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tool')
    ap.add_argument('--seeds', type=int, default=50)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--oracle-python', default=os.environ.get('FREEUSD_ORACLE_PYTHON', sys.executable))
    ap.add_argument('--keep', action='store_true')
    a = ap.parse_args()
    keep_dir = None
    ok = 0
    for s in range(a.first, a.first + a.seeds):
        good, d, diffs = run_seed(s, a.tool, a.oracle_python, keep_dir)
        if good:
            ok += 1
            if not a.keep:
                for f in os.listdir(d): os.remove(os.path.join(d, f))
                os.rmdir(d)
        else:
            print(f'seed {s}: {len(diffs)} differences ({d})')
            for x in diffs[:8]: print('    ' + x)
    print(f'collections: {ok}/{a.seeds} seeds match OpenUSD')
    return 0 if ok == a.seeds else 1


if __name__ == '__main__':
    sys.exit(main())

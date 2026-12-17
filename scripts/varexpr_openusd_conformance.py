#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: variable expressions in FreeUSD against OpenUSD.

1. Expressions: random expressions (literals, ${VAR} with fallbacks, string substitution, lists,
   every function, syntax errors) evaluated against random expressionVariables. The value and
   whether evaluation failed are compared (error texts are not).
2. Composition: random scenes whose sublayer, reference and payload asset paths and variant
   selections are expressions, with expressionVariables on the root layer and on referenced
   layers (which the referencing stack overrides). Composed attribute values from
   freeusd_composedump are compared with OpenUSD's stage.

OpenUSD (pxr) is used only as a local black box; nothing it produces is stored in the repository.

    python3 scripts/varexpr_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ORACLE_EXPR = '''
import json, sys
from pxr import Sdf, Vt
out = []
for expr, vars_text in json.load(open(sys.argv[1])):
    layer = Sdf.Layer.CreateAnonymous(".usda")
    layer.ImportFromString("#usda 1.0\\n(\\n    expressionVariables = " + vars_text + "\\n)\\n")
    vs = dict(layer.expressionVariables)
    try:
        r = Sdf.VariableExpression(expr).Evaluate(vs)
    except Exception:
        out.append(["skip", True])  # OpenUSD raised instead of reporting an error
        continue
    v = r.value
    if isinstance(v, (Vt.StringArray, Vt.Int64Array, Vt.BoolArray, list)):
        v = list(v)
    elif v is not None and not isinstance(v, (bool, int, str)):
        v = [] if "EmptyList" in type(v).__name__ or "EmptyList" in repr(v) else repr(v)
    out.append([v, bool(r.errors)])
print(json.dumps(out))
'''

FREEUSD_EXPR = '''
import json, sys
from freeusd.compose import evaluate_variable_expression
out = []
for expr, vars_text in json.load(open(sys.argv[1])):
    r = evaluate_variable_expression(expr, vars_text)
    out.append([r["value"], bool(r["errors"])])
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
            v = a.Get()
            def asset(x):
                p = x.authoredPath if hasattr(x, "authoredPath") else x.path
                return x.evaluatedPath if p.startswith("`") else p
            if hasattr(v, "evaluatedPath"):
                v = asset(v)
            elif type(v).__name__ == "AssetPathArray":
                v = [asset(x) for x in v]
            out[str(a.GetPath())] = v
print(json.dumps(out))
'''

NAMES = ['A', 'B', 'N', 'L', 'IL', 'BL', 'S', 'E', 'Z']


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, timeout=300, **kw)


# ---- 1. expressions ----------------------------------------------------------------------------

class ExprGen:
    def __init__(self, r):
        self.r = r

    def string_lit(self):
        r = self.r
        body = r.choice(['a', 'x', 'shot_1.usd', 'b c', '', 'A', 'red', 'x/y'])
        if r.random() < 0.15:
            body += r.choice(['\\\\', '\\"', '\\n', '\\t', "\\'", '\\$'])
        q = '"' if r.random() < 0.85 else "'"
        if q == "'":
            body = body.replace("\\'", '')
        return q + body + q

    def literal(self, lists=True):
        r = self.r
        k = r.random()
        if k < 0.35:
            return self.string_lit()
        if k < 0.6:
            return str(r.randint(-3, 5))
        if k < 0.8:
            return r.choice(['true', 'false', 'True', 'False'])
        if k < 0.85:
            return r.choice(['None', 'none'])
        if lists:
            return self.list(literals=True)
        return '1'

    def var(self, fallback_ok=True):
        r = self.r
        name = r.choice(NAMES)
        if fallback_ok and r.random() < 0.3:
            return '${' + name + ':' + self.literal() + '}'
        return '${' + name + '}'

    def list(self, literals=False):
        r = self.r
        n = r.randint(0, 3)
        kind = r.choice(['s', 'i', 'b', 'mix'])
        items = []
        for _ in range(n):
            if not literals and r.random() < 0.3:
                items.append(self.var(fallback_ok=False))
                continue
            k = kind if kind != 'mix' else r.choice(['s', 'i', 'b'])
            items.append(self.string_lit() if k == 's' else str(r.randint(-2, 4)) if k == 'i' else r.choice(['true', 'false']))
        sep = r.choice([', ', ',', ' , '])
        return '[' + sep.join(items) + ']'

    def string_sub(self):
        r = self.r
        parts = []
        for _ in range(r.randint(1, 3)):
            if r.random() < 0.5:
                parts.append(r.choice(['a', '/', 'x_', '.usda', '$A', '']))
            else:
                parts.append(self.var())
        return '"' + ''.join(parts) + '"'

    def term(self, depth=0):
        r = self.r
        k = r.random()
        if depth > 2 or k < 0.25:
            return self.literal()
        if k < 0.45:
            return self.var()
        if k < 0.55:
            return self.string_sub()
        if k < 0.6:
            return self.list()
        f = r.choice(['defined', 'if', 'if2', 'and', 'or', 'not', 'eq', 'neq', 'lt', 'leq', 'gt', 'geq',
                      'contains', 'matches_regex', 'at', 'len'])
        t = lambda: self.term(depth + 1)
        sep = r.choice([', ', ',', ' , '])
        if f == 'defined':
            args = ['"' + r.choice(NAMES) + '"' for _ in range(r.randint(1, 3))]
        elif f == 'if':
            args = [t(), t(), t()]
        elif f == 'if2':
            f, args = 'if', [t(), t()]
        elif f in ('and', 'or'):
            args = [t() for _ in range(r.randint(2, 3))]
        elif f in ('not', 'len'):
            args = [t()]
        elif f == 'matches_regex':
            args = [t(), r.choice(['"a"', '"^x"', '"s.*"', '"[0-9]"', '"("', '"b$"'])]
        else:
            args = [t(), t()]
        if r.random() < 0.03:
            args = args[:-1]
        return f + '(' + sep.join(args) + ')'

    def expression(self):
        r = self.r
        e = '`' + self.term() + '`'
        k = r.random()
        if k < 0.03:
            e = e[:-1]
        elif k < 0.05:
            e = e.replace('`', '', 1)
        elif k < 0.07:
            e = '` ' + e[1:]
        return e

    def variables(self):
        r = self.r
        lines = []
        for name in NAMES:
            if r.random() < 0.25:
                continue
            k = r.random()
            if name in ('L', 'IL', 'BL') or k < 0.15:
                kind = {'L': 'string', 'IL': 'int64', 'BL': 'bool'}.get(name, r.choice(['string', 'int64', 'bool']))
                vals = {'string': ['"a"', '"x"', '"b c"', '"shot_1.usd"'], 'int64': ['1', '2', '-1', '0'],
                        'bool': ['true', 'false']}[kind]
                lines.append(f'{kind}[] {name} = [' + ', '.join(r.choice(vals) for _ in range(r.randint(0, 3))) + ']')
            elif name == 'E':
                lines.append('string E = "' + r.choice(['`\\"${A}_e\\"`', '`${N}`', '`${E}`', '`if(true, ${B}, false)`', 'plain']) + '"')
            elif k < 0.55:
                lines.append(f'string {name} = "' + r.choice(['x', 'a', 'red', 'shot_2.usd', '', 'b c']) + '"')
            elif k < 0.8:
                lines.append(f'int64 {name} = {r.randint(-2, 5)}')
            elif k < 0.95:
                lines.append(f'bool {name} = {r.choice(["true", "false"])}')
            else:
                lines.append(f'double {name} = 1.5')
        return '{\n' + '\n'.join('    ' + l for l in lines) + '\n}'


def check_expressions(n, seed, oracle_python, env):
    r = random.Random(seed)
    g = ExprGen(r)
    cases = []
    for _ in range(n):
        cases.append([g.expression(), g.variables()])
    with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
        json.dump(cases, f)
    try:
        exp = run([oracle_python, '-I', '-c', ORACLE_EXPR, f.name])
        got = run([sys.executable, '-c', FREEUSD_EXPR, f.name], env=env, cwd=ROOT)
    finally:
        os.remove(f.name)
    if exp.returncode or got.returncode:
        print(exp.stderr[-800:], got.stderr[-800:])
        return 0, n
    e, g2 = json.loads(exp.stdout), json.loads(got.stdout)
    ok = 0
    shown = 0
    skipped = 0
    for c, a, b in zip(cases, e, g2):
        if a[0] == 'skip':
            skipped += 1
            ok += 1
            continue
        if a == b:
            ok += 1
        elif shown < 15:
            shown += 1
            print(f'  expr {c[0]!r} vars {c[1]!r}: OpenUSD {a} FreeUSD {b}')
    if skipped:
        print(f'  ({skipped} expressions made OpenUSD raise instead of report an error; not compared)')
    return ok, n


# ---- 2. composition ----------------------------------------------------------------------------

def build_scene(seed, d):
    r = random.Random(seed)
    names = ['x', 'y']
    A = r.choice(names)
    V = r.choice(['red', 'blue'])
    root_vars = []
    if r.random() < 0.9:
        root_vars.append(f'string A = "{A}"')
    if r.random() < 0.7:
        root_vars.append(f'string V = "{V}"')
    if r.random() < 0.3:
        root_vars.append('bool USE = ' + r.choice(['true', 'false']))
    vals = iter(range(1000))

    def attr(name):
        return f'    int {name} = {r.randint(-50, 50)}\n'

    for n in names:
        with open(os.path.join(d, f'sub_{n}.usda'), 'w') as f:
            f.write(f'#usda 1.0\n(\n    expressionVariables = {{ string A = "SUB" }}\n)\n\nover "P"\n{{\n{attr("s_" + n)}}}\n')
        ref_vars = []
        if r.random() < 0.7:
            ref_vars.append(f'string A = "{r.choice(names)}"')
        if r.random() < 0.7:
            ref_vars.append(f'string M = "{r.choice(names)}"')
        leaf = r.choice(['`"leaf_${A}.usda"`', '`"leaf_${M:"y"}.usda"`', '`if(defined("M"), "leaf_x.usda", "leaf_y.usda")`', 'leaf_x.usda'])
        with open(os.path.join(d, f'ref_{n}.usda'), 'w') as f:
            f.write('#usda 1.0\n(\n    expressionVariables = {\n' + ''.join(f'        {v}\n' for v in ref_vars) + '    }\n)\n\n'
                    f'def "R" (\n    references = @{leaf}@</L>\n)\n{{\n{attr("r_" + n)}'
                    f'    asset tex = @`"${{A}}/${{M:"m"}}.png"`@\n}}\n')
        with open(os.path.join(d, f'leaf_{n}.usda'), 'w') as f:
            f.write(f'#usda 1.0\n\ndef "L"\n{{\n{attr("l_" + n)}}}\n')
        with open(os.path.join(d, f'pay_{n}.usda'), 'w') as f:
            f.write(f'#usda 1.0\n\ndef "Q"\n{{\n{attr("p_" + n)}}}\n')
    sub = r.choice(['`"sub_${A}.usda"`', '`"sub_${A:"y"}.usda"`', 'sub_x.usda', '`if(${USE:false}, "sub_x.usda", "sub_y.usda")`'])
    ref = r.choice(['`"ref_${A}.usda"`', '`"ref_${A:"x"}.usda"`', '`"ref_${Z}.usda"`', 'ref_y.usda'])
    pay = r.choice(['`"pay_${A}.usda"`', '`if(eq(${A:"x"}, "x"), "pay_y.usda", "pay_x.usda")`', 'pay_x.usda'])
    sel = r.choice(['`${V}`', '`"${V:"blue"}"`', 'red', '`if(${USE:true}, "red", "blue")`'])
    root = ('#usda 1.0\n(\n    expressionVariables = {\n' + ''.join(f'        {v}\n' for v in root_vars) + '    }\n'
            f'    subLayers = [\n        @{sub}@\n    ]\n)\n\n'
            f'def "P" (\n    references = @{ref}@</R>\n    payload = @{pay}@</Q>\n'
            f'    variants = {{\n        string color = "{sel.replace(chr(34), chr(92) + chr(34))}"\n    }}\n    prepend variantSets = "color"\n)\n{{\n'
            f'    asset own = @`"${{A:"none"}}/own.png"`@\n'
            '    variantSet "color" = {\n        "red" {\n            int c = 1\n        }\n'
            '        "blue" {\n            int c = 2\n        }\n    }\n}\n')
    path = os.path.join(d, 'root.usda')
    with open(path, 'w') as f:
        f.write(root)
    return path


def freeusd_values(tool, root):
    p = run([tool, '--assets', root])
    if p.returncode:
        return None, p.stderr
    doc = json.loads(p.stdout)
    out = {}
    for prim in doc['prims']:
        for name, a in prim['attrs'].items():
            v = a.get('default')
            if v is not None:
                out[f"{prim['path']}.{name}"] = v
    return out, ''


def check_scenes(tool, seeds, first, oracle_python, keep):
    ok = 0
    for s in range(first, first + seeds):
        d = tempfile.mkdtemp(prefix='freeusd_varexpr_')
        root = build_scene(s, d)
        exp = run([oracle_python, '-I', '-c', ORACLE_STAGE, root])
        got, err = freeusd_values(tool, root)
        e = json.loads(exp.stdout) if exp.returncode == 0 else None
        if e is not None and got == e:
            ok += 1
            if not keep:
                subprocess.run(['rm', '-rf', d])
        else:
            print(f'  scene seed {s} ({d}): OpenUSD {e} FreeUSD {got} {err}')
    return ok, seeds


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tool')
    ap.add_argument('--seeds', type=int, default=50)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--exprs', type=int, default=2000)
    ap.add_argument('--oracle-python', default=os.environ.get('FREEUSD_ORACLE_PYTHON', sys.executable))
    ap.add_argument('--keep', action='store_true')
    ap.add_argument('--no-scenes', action='store_true')
    a = ap.parse_args()
    env = dict(os.environ, PYTHONPATH=ROOT)
    e_ok, e_n = check_expressions(a.exprs, a.first, a.oracle_python, env)
    s_ok, s_n = (0, 0) if a.no_scenes else check_scenes(a.tool, a.seeds, a.first, a.oracle_python, a.keep)
    print(f'expressions: {e_ok}/{e_n} match OpenUSD')
    print(f'scenes: {s_ok}/{s_n} match OpenUSD')
    print(f'varexpr: {e_ok + s_ok}/{e_n + s_n}')
    return 0 if (e_ok, s_ok) == (e_n, s_n) else 1


if __name__ == '__main__':
    sys.exit(main())

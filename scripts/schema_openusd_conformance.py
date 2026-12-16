#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Optional check of the FreeUSD schema registry against OpenUSD v26.11.

Builds one scene with a prim of every concrete typed schema and a prim with each applied API
schema (multiple-apply schemas with an instance name), then compares, per prim, the typed
schemas it is (IsA), its property names (authored and schema defined) and the default-time
value of every schema attribute (its fallback) with what OpenUSD returns. OpenUSD (PyPI
`usd-core`) runs only as an external program; nothing it produces is checked in.

Usage:
    /tmp/oracle/bin/python scripts/schema_openusd_conformance.py build/src/freeusd_composedump
"""
import json, os, re, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from compose_openusd_conformance import close  # noqa: E402

SCHEMA_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'schemas', 'openusd-v26.11')


def schema_classes():
    typed, apis = [], []
    for f in sorted(os.listdir(SCHEMA_DIR)):
        text = open(os.path.join(SCHEMA_DIR, f), encoding='utf-8').read()
        for m in re.finditer(r'^class (?:(\w+) )?"(\w+)" \(\n((?:    .*\n)*?)\)', text, re.M):
            type_name, name, meta = m.group(1), m.group(2), m.group(3)
            kind = re.search(r'apiSchemaType = "(\w+)"', meta)
            if kind: apis.append((name, kind.group(1)))
            elif type_name: typed.append(name)
            elif name != 'APISchemaBase': typed.append(name)
    return typed, apis


def build_scene(path, typed, apis):
    lines = ['#usda 1.0', '']
    concrete = []
    for f in sorted(os.listdir(SCHEMA_DIR)):
        concrete += re.findall(r'^class (\w+) "\w+"', open(os.path.join(SCHEMA_DIR, f), encoding='utf-8').read(), re.M)
    for t in concrete:
        lines += [f'def {t} "T_{t}"', '{', '}']
    for name, kind in apis:
        if kind == 'nonApplied': continue
        entry = f'{name}:inst' if kind == 'multipleApply' else name
        lines += [f'def "A_{name}" (', f'    prepend apiSchemas = ["{entry}"]', ')', '{', '}']
    open(path, 'w').write('\n'.join(lines) + '\n')


def oracle(path, typed):
    from pxr import Usd, Sdf
    stage = Usd.Stage.Open(path)
    def val(v):
        if v is None: return None
        if isinstance(v, bool): return int(v)
        if isinstance(v, (int, float, str)): return v
        if hasattr(v, 'GetReal'):
            im = v.GetImaginary(); return [v.GetReal(), im[0], im[1], im[2]]
        if isinstance(v, Sdf.AssetPath): return v.path
        if isinstance(v, Sdf.TimeCode): return float(v)
        if hasattr(v, 'GetRow'):  # matrices, flattened row-major
            n = len(v); return [v[r][c] for r in range(n) for c in range(n)]
        try: return [val(x) for x in v]
        except TypeError: return str(v)
    out = {}
    reg = Usd.SchemaRegistry()
    for prim in stage.Traverse():
        name = prim.GetName()
        if name.startswith('A_') and reg.FindAppliedAPIPrimDefinition(name[2:]) is None:
            print(f'{prim.GetPath()}: skipped, this OpenUSD build does not register {name[2:]}')
            continue
        if name.startswith('T_') and reg.FindConcretePrimDefinition(name[2:]) is None:
            print(f'{prim.GetPath()}: skipped, this OpenUSD build does not register {name[2:]}')
            continue
        rec = {'isA': sorted(t for t in typed if prim.IsA(t)),
               'propertyNames': list(prim.GetPropertyNames()), 'schemaValues': {}}
        for a in prim.GetAttributes():
            if a.GetTypeName() == Sdf.ValueTypeNames.Opaque: continue
            rec['schemaValues'][a.GetName()] = val(a.Get())
        out[str(prim.GetPath())] = rec
    return out


def numbers(v):
    """FreeUSD writes non-finite numbers as strings; turn them back into floats."""
    if isinstance(v, str) and v in ('inf', '-inf', 'nan'): return float(v)
    if isinstance(v, list): return [numbers(x) for x in v]
    return v


def main():
    dump = sys.argv[1] if len(sys.argv) > 1 else 'build/src/freeusd_composedump'
    typed, apis = schema_classes()
    with tempfile.TemporaryDirectory() as d:
        scene = os.path.join(d, 'schemas.usda')
        build_scene(scene, typed, apis)
        theirs = oracle(scene, typed)
        r = subprocess.run([dump, '--schema', scene], capture_output=True, text=True, timeout=120)
        mine = {p['path']: p for p in json.loads(r.stdout)['prims']}
    bad = 0
    for path, t in sorted(theirs.items()):
        m = mine.get(path)
        if m is None:
            print(f'{path}: missing in FreeUSD'); bad += 1; continue
        diffs = []
        if m['isA'] != t['isA']: diffs.append(f'isA freeusd={m["isA"]} openusd={t["isA"]}')
        if m['propertyNames'] != t['propertyNames']:
            diffs.append(f'propertyNames only freeusd={sorted(set(m["propertyNames"]) - set(t["propertyNames"]))} '
                         f'only openusd={sorted(set(t["propertyNames"]) - set(m["propertyNames"]))}'
                         if set(m['propertyNames']) != set(t['propertyNames']) else 'propertyNames order differs')
        for n, v in t['schemaValues'].items():
            if n not in m['schemaValues']: continue
            if not close(numbers(m['schemaValues'][n]), v): diffs.append(f'{n}: freeusd={m["schemaValues"][n]} openusd={v}')
        if diffs:
            bad += 1
            print(f'{path}:'); [print('   ', x[:300]) for x in diffs[:8]]
    print(f'schemas: {len(theirs) - bad}/{len(theirs)} prims match OpenUSD')
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()

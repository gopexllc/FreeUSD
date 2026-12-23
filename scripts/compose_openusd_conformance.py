#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Optional differential test of the FreeUSD composition engine against OpenUSD.

OpenUSD (the `usd-core` package from PyPI) is used only as an external program: it opens the
same generated scenes and its composed results are compared with `freeusd_composedump`. No
OpenUSD source is read or copied (docs/clean-room-policy.md). Generated scenes are written to a
temporary directory and never checked in.

Usage:
    python3 -m venv /tmp/oracle && /tmp/oracle/bin/pip install usd-core
    /tmp/oracle/bin/python scripts/compose_openusd_conformance.py build/src/freeusd_composedump [--seeds N] [--first K] [--instancing] [--keep]

Each seed generates a random set of layers using sublayers (with time offsets), references
and payloads (internal and external, with offsets), inherits, specializes, variant sets with
selections, attributes with defaults and time samples, relationships, customData and
apiSchemas, then compares every populated prim.
"""
import json, math, os, random, re, subprocess, sys, tempfile

TIMES = [-5, 0, 0.5, 1, 2.5, 7, 10, 13, 24, 100]


def oracle_dump(root, load_payloads=True):
    from pxr import Usd, Sdf
    stage = Usd.Stage.Open(root, Usd.Stage.LoadAll if load_payloads else Usd.Stage.LoadNone)
    out = []
    def val(v):
        if v is None: return None
        if isinstance(v, bool): return int(v)
        if isinstance(v, (int, float, str)): return v
        if hasattr(v, 'GetReal'):  # quaternion: real first
            im = v.GetImaginary(); return [v.GetReal(), im[0], im[1], im[2]]
        if isinstance(v, Sdf.AssetPath): return v.path
        if isinstance(v, dict): return {k: val(x) for k, x in v.items()}
        try: return [val(x) for x in v]
        except TypeError: return str(v)
    prims = list(Usd.PrimRange.Stage(stage, Usd.PrimAllPrimsPredicate))
    for proto in stage.GetPrototypes():
        prims += list(Usd.PrimRange(proto, Usd.PrimAllPrimsPredicate))
    for prim in prims:
        if prim.IsPseudoRoot(): continue
        rec = {'path': str(prim.GetPath()), 'specifier': {Sdf.SpecifierDef: 0, Sdf.SpecifierOver: 1, Sdf.SpecifierClass: 2}[prim.GetSpecifier()],
               'typeName': str(prim.GetTypeName()), 'active': prim.IsActive(),
               'kind': str(prim.GetMetadata('kind') or ''),
               'children': [c.GetName() for c in prim.GetAllChildren()],
               'properties': list(prim.GetAuthoredPropertyNames()),
               'variants': {vs: prim.GetVariantSets().GetVariantSelection(vs) for vs in prim.GetVariantSets().GetNames()
                            if prim.GetVariantSets().GetVariantSelection(vs)},
               'customData': {k: x for k, x in val(prim.GetCustomData()).items() if k != 'userDocBrief'},
               'apiSchemas': list(prim.GetMetadata('apiSchemas').GetAddedOrExplicitItems()) if prim.HasAuthoredMetadata('apiSchemas') else [],
               'attrs': {}, 'rels': {}}
        if prim.IsInstance(): rec['prototype'] = str(prim.GetPrototype().GetPath())
        for prop in prim.GetAuthoredProperties():
            n = prop.GetName()
            if isinstance(prop, Usd.Relationship):
                rec['rels'][n] = [str(t) for t in prop.GetTargets()]
                continue
            a = prop
            # Path expressions come back anchored and re-spelled; collection_openusd_conformance.py
            # checks what they select instead.
            if a.GetTypeName() == Sdf.ValueTypeNames.PathExpression: continue
            d = a.Get() if a.HasAuthoredValue() else None
            rec['attrs'][n] = {'default': val(a.Get(Usd.TimeCode.Default())) if a.HasAuthoredValue() else None,
                               'samples': list(a.GetTimeSamples()),
                               'at': [val(a.Get(t)) if a.HasAuthoredValue() else None for t in TIMES],
                               'connections': [str(c) for c in a.GetConnections()]}
        out.append(rec)
    return {'prims': out}


def close(a, b):
    if type(a) is type(b) and not isinstance(a, (list, dict)) and a == b: return True
    if isinstance(a, bool) or isinstance(b, bool): return int(a) == int(b)
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        if isinstance(a, float) and math.isnan(a): return isinstance(b, float) and math.isnan(b)
        return abs(a - b) <= 1e-5 * max(1.0, abs(a), abs(b))
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(close(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(close(a[k], b[k]) for k in a)
    return a == b


def canonical_prototypes(dump):
    """Prototype names (/__Prototype_N) are not stable across implementations: rename each after
    the first (sorted) of its instances, everywhere in the dump. Prototypes whose instances all
    sit inside other prototypes are named once those prototypes have their canonical names."""
    text = json.dumps(dump)
    for _ in range(16):
        d = json.loads(text)
        groups = {}
        for p in d['prims']:
            if 'prototype' in p: groups.setdefault(p['prototype'], []).append(p['path'])
        todo = {proto: inst for proto, inst in groups.items() if not proto.startswith('/__Prototype_of')}
        if not todo: break
        ready = {}
        for proto, inst in todo.items():
            outside = [i for i in inst if not i.startswith('/__Prototype_')]
            settled = [i for i in inst if i.startswith('/__Prototype_of')]
            if outside: ready[proto] = min(outside)
            elif settled and len(settled) == len(inst): ready[proto] = min(settled)
        if not ready:  # cycle of unnamed prototypes: fall back to any instance
            ready = {proto: min(inst) for proto, inst in todo.items()}
        for proto, first in ready.items():
            canon = '/__Prototype_of' + first.replace('/', '_')
            text = re.sub(re.escape(proto) + r'(?=[/".])', canon, text)
    return json.loads(text)


def compare(mine, theirs):
    mine, theirs = canonical_prototypes(mine), canonical_prototypes(theirs)
    diffs = []
    mp = {p['path']: p for p in mine['prims']}
    tp = {p['path']: p for p in theirs['prims']}
    for path in tp:
        if path not in mp: diffs.append(f'{path}: missing in FreeUSD'); continue
    for path in mp:
        if path not in tp: diffs.append(f'{path}: extra in FreeUSD'); continue
        a, b = mp[path], tp[path]
        for key in ('specifier', 'typeName', 'active', 'kind', 'children', 'variants', 'customData', 'apiSchemas', 'prototype'):
            if not close(a.get(key), b.get(key)): diffs.append(f'{path} {key}: freeusd={a.get(key)} openusd={b.get(key)}')
        if sorted(a['properties']) != sorted(b['properties']):
            diffs.append(f'{path} properties: freeusd={a["properties"]} openusd={b["properties"]}')
        for n, ta in b['attrs'].items():
            ma = a['attrs'].get(n)
            if ma is None: continue
            for key in ('default', 'samples', 'at', 'connections'):
                if not close(ma[key], ta[key]): diffs.append(f'{path}.{n} {key}: freeusd={ma[key]} openusd={ta[key]}')
        for n, tr in b['rels'].items():
            if n in a['rels'] and a['rels'][n] != tr: diffs.append(f'{path}.{n} targets: freeusd={a["rels"][n]} openusd={tr}')
    return diffs


# ---- random scenes ----------------------------------------------------------------------------

class Gen:
    def __init__(self, seed, outdir, instancing=False):
        self.r = random.Random(seed); self.dir = outdir
        # A separate stream, so scenes without --instancing stay identical to earlier runs.
        self.instancing = instancing; self.ri = random.Random(seed * 7919 + 1)
        self.layers = {}  # name -> list of lines
        self.root_prims = {}  # layer -> [prim names]

    def name(self, prefix='P'):
        return prefix + str(self.r.randint(0, 3))

    def value(self, typ):
        r = self.r
        if typ == 'double' or typ == 'float': return str(r.choice([0, 1, 2.5, -3, 10]))
        if typ == 'int': return str(r.randint(-3, 9))
        if typ == 'token': return '"' + r.choice(['a', 'b', 'c']) + '"'
        if typ == 'float3': return '(%s, %s, %s)' % tuple(r.choice(['0', '1', '2.5']) for _ in range(3))
        if typ == 'quatf': return r.choice(['(1, 0, 0, 0)', '(0, 1, 0, 0)', '(0.7071068, 0, 0.7071068, 0)'])
        if typ == 'string': return '"' + r.choice(['x', 'y']) + '"'
        return '0'

    def attrs(self, ind):
        lines = []
        types = ['double', 'float', 'int', 'token', 'float3', 'quatf', 'string']
        used = set()
        for _ in range(self.r.randint(0, 3)):
            i = self.r.randint(0, 6)
            if i in used: continue
            used.add(i)
            typ = types[i]
            n = 'a' + str(i)
            k = self.r.random()
            if k < 0.45:
                lines.append(f'{ind}{typ} {n} = {self.value(typ)}')
            elif k < 0.55:
                lines.append(f'{ind}{typ} {n} = None')
            else:
                ts = sorted(set(self.r.choice([0, 1, 5, 10, 20]) for _ in range(self.r.randint(1, 3))))
                body = ', '.join(f'{t}: {self.value(typ) if self.r.random() > 0.1 else "None"}' for t in ts)
                lines.append(f'{ind}{typ} {n}.timeSamples = {{ {body} }}')
        if self.r.random() < 0.3:
            lines.append(f'{ind}rel r{self.r.randint(0,1)} = [</{self.name()}>, </{self.name()}/{self.name("C")}>]')
        return lines

    def prim_meta(self, layer, others):
        r = self.r; meta = []
        if r.random() < 0.35 and others:
            items = []
            for _ in range(r.randint(1, 2)):
                tgt = r.choice(others + [None])
                path = '</' + self.name() + '>' if r.random() < 0.8 else ''
                off = f' (offset = {r.choice([0, 5])}; scale = {r.choice([1, 2])})' if r.random() < 0.3 else ''
                if off == ' (offset = 0; scale = 1)': off = ''  # same reference as no offset
                if tgt is None: items.append((path or '</P0>') + off)
                else: items.append(f'@./{tgt}.usda@{path}{off}')
            op = r.choice(['', 'prepend ', 'append '])
            meta.append(f'{op}references = [{", ".join(dict.fromkeys(items))}]')
        if r.random() < 0.15 and others:
            meta.append(f'payload = @./{r.choice(others)}.usda@</{self.name()}>')
        if r.random() < 0.2: meta.append(f'inherits = </{self.name("K")}>')
        if r.random() < 0.12: meta.append(f'specializes = </{self.name("S")}>')
        if r.random() < 0.2: meta.append(f'customData = {{ int c{r.randint(0,2)} = {r.randint(0,9)} }}')
        if r.random() < 0.15: meta.append(f'prepend apiSchemas = ["Api{r.randint(0,2)}"]')
        if r.random() < 0.1: meta.append('active = false')
        if r.random() < 0.15: meta.append(f'kind = "{r.choice(["component", "group", "assembly"])}"')
        if r.random() < 0.3:
            meta.append('variants = { string v = "%s" }' % r.choice(['x', 'y']))
        if self.instancing and self.ri.random() < 0.35: meta.append('instanceable = true')
        return meta

    def prim(self, layer, name, others, depth, ind=''):
        r = self.r
        spec = r.choice(['def', 'def', 'over', 'class']) if name[0] not in 'KS' else 'class'
        typ = r.choice(['', '', 'Xform ', 'Scope '])
        lines = [f'{ind}{spec} {typ}"{name}" (']
        lines += [ind + '    ' + m for m in self.prim_meta(layer, others)]
        has_vs = r.random() < 0.3
        if has_vs: lines.append(ind + '    variantSets = "v"')
        lines.append(ind + ')')
        lines.append(ind + '{')
        lines += self.attrs(ind + '    ')
        if depth < 2:
            kids = set()
            for _ in range(r.randint(0, 2)):
                k = self.name('C')
                if k in kids: continue
                kids.add(k)
                lines += self.prim(layer, k, others, depth + 1, ind + '    ')
        if has_vs:
            lines.append(ind + '    variantSet "v" = {')
            for sel in ['x', 'y']:
                lines.append(ind + f'        "{sel}" {{')
                lines += self.attrs(ind + '            ')
                if r.random() < 0.4:
                    lines += self.prim(layer, 'V' + sel, others, 2, ind + '            ')
                lines.append(ind + '        }')
            lines.append(ind + '    }')
        lines.append(ind + '}')
        return lines

    def build(self):
        names = ['root'] + [f'l{i}' for i in range(self.r.randint(1, 4))]
        for i, ln in enumerate(names):
            others = [n for n in names[i + 1:]]  # only weaker layers: no cycles
            head = ['#usda 1.0', '(']
            if self.r.random() < 0.5 and others:
                subs = self.r.sample(others, self.r.randint(1, min(2, len(others))))
                items = []
                for s in subs:
                    off = f' (offset = {self.r.choice([0, 3])}; scale = {self.r.choice([1, 0.5, 2])})' if self.r.random() < 0.5 else ''
                    items.append(f'@./{s}.usda@{off}')
                head.append(f'    subLayers = [{", ".join(items)}]')
            if self.r.random() < 0.5: head.append(f'    defaultPrim = "{self.name()}"')
            head.append(')')
            body = []
            used = set()
            for _ in range(self.r.randint(1, 4)):
                pick = self.r.choice([self.name(), self.name(), self.name('K'), self.name('S')])
                if pick in used: continue
                used.add(pick)
                body += self.prim(ln, pick, others, 0)
            with open(os.path.join(self.dir, ln + '.usda'), 'w') as f:
                f.write('\n'.join(head + body) + '\n')
        return os.path.join(self.dir, 'root.usda')


def oracle_dump_isolated(root, timeout=120):
    """oracle_dump in a child process, so a scene that makes OpenUSD hang cannot stall the run.
    Returns None on timeout; raises on any other OpenUSD failure."""
    r = subprocess.run([sys.executable, '-I', os.path.abspath(__file__), '--oracle-dump', root],
                       capture_output=True, text=True, timeout=timeout)
    if r.returncode:
        raise RuntimeError(r.stderr.strip()[-300:])
    return json.loads(r.stdout)


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--oracle-dump':
        print(json.dumps(oracle_dump(sys.argv[2])))
        return
    dump = sys.argv[1] if len(sys.argv) > 1 else 'build/src/freeusd_composedump'
    seeds = 200
    keep = '--keep' in sys.argv
    if '--seeds' in sys.argv: seeds = int(sys.argv[sys.argv.index('--seeds') + 1])
    first = int(sys.argv[sys.argv.index('--first') + 1]) if '--first' in sys.argv else 0
    if '--fixtures' in sys.argv:
        # Compare the hand-written fixtures (every *_root.usda in a directory) instead.
        fdir = sys.argv[sys.argv.index('--fixtures') + 1]
        bad = 0
        roots = sorted(f for f in os.listdir(fdir) if f.endswith('_root.usda'))
        for f in roots:
            root = os.path.join(fdir, f)
            r = subprocess.run([dump, "--assets", root], capture_output=True, text=True, timeout=60)
            diffs = compare(json.loads(r.stdout), oracle_dump(root))
            print(f'{f}: {"OK" if not diffs else str(len(diffs)) + " differences"}')
            for x in diffs[:10]: print('   ', x[:300])
            bad += bool(diffs)
        print(f'fixtures: {len(roots) - bad}/{len(roots)} match OpenUSD')
        sys.exit(1 if bad else 0)
    out = tempfile.mkdtemp(prefix='freeusd_compose_')
    failed = skipped = timed_out = 0
    for seed in range(first, first + seeds):
        d = os.path.join(out, str(seed)); os.makedirs(d)
        root = Gen(seed, d, '--instancing' in sys.argv).build()
        try:
            theirs = oracle_dump_isolated(root)
        except subprocess.TimeoutExpired:
            timed_out += 1; print(f'seed {seed}: skipped, OpenUSD did not finish in 120 s ({d})'); continue
        except Exception as e:
            skipped += 1; continue
        try:
            r = subprocess.run([dump, "--assets", root], capture_output=True, text=True, timeout=30)
        except subprocess.TimeoutExpired:
            failed += 1; print(f'seed {seed}: freeusd timed out ({d})'); continue
        if r.returncode:
            failed += 1; print(f'seed {seed}: freeusd failed: {r.stderr.strip()[:300]}'); continue
        diffs = compare(json.loads(r.stdout), theirs)
        if diffs:
            failed += 1
            print(f'seed {seed}: {len(diffs)} differences ({d})')
            for x in diffs[:6]: print('   ', x[:300])
    skipped += timed_out
    print(f'compose: {seeds - failed - skipped}/{seeds - skipped} seeds match OpenUSD ({skipped} skipped: '
          f'OpenUSD rejected the scene or, for {timed_out}, did not finish)')
    if keep: print('scenes kept in', out)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()

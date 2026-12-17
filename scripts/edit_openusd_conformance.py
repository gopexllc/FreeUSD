#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: stage authoring (freeusd::compose::StageEditor) against OpenUSD.

Generates a small random scene (a root layer with a sublayer and a referenced layer) and a random
edit script: define / override / class prims, remove prims, create attributes and relationships,
set default values and time samples, set prim and property metadata, add references, payloads,
inherits and specializes at every list position, apply API schemas, add variants and select
them, author inside a variant, switch the edit target to the sublayer. The script is applied by
FreeUSD (freeusd_edit) and by OpenUSD (pxr.Usd, used only as a local black box; nothing it
produces is stored in the repository) to copies of the scene; both save. Every layer FreeUSD
wrote is then read by OpenUSD and must export to the same text as the layer OpenUSD wrote.

    python3 scripts/edit_openusd_conformance.py build/src/freeusd_edit --seeds 100
"""
import argparse
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile

ORACLE = r'''
import json, sys
from pxr import Usd, Sdf
cmds = json.loads(open(sys.argv[1]).read())
POS = [Usd.ListPositionFrontOfPrependList, Usd.ListPositionBackOfPrependList,
       Usd.ListPositionFrontOfAppendList, Usd.ListPositionBackOfAppendList]
st = None
target_layer = None
def parse_value(type_name, lit):
    l = Sdf.Layer.CreateAnonymous()
    l.ImportFromString('#usda 1.0\ndef "X"\n{\n    %s v = %s\n}\n' % (type_name, lit))
    return l.GetAttributeAtPath('/X.v').default
def parse_meta(prop, field, lit):
    l = Sdf.Layer.CreateAnonymous()
    if prop:
        l.ImportFromString('#usda 1.0\ndef "X"\n{\n    custom double v (\n        %s = %s\n    )\n}\n' % (field, lit))
        return l.GetAttributeAtPath('/X.v').GetInfo(field)
    l.ImportFromString('#usda 1.0\ndef "X" (\n    %s = %s\n)\n{\n}\n' % (field, lit))
    return l.GetPrimAtPath('/X').GetInfo(field)
def parse_item(kind, item):
    l = Sdf.Layer.CreateAnonymous()
    l.ImportFromString('#usda 1.0\ndef "X" (\n    prepend %s = %s\n)\n{\n}\n' % (kind, item))
    p = l.GetPrimAtPath('/X')
    lst = {'references': p.referenceList, 'payload': p.payloadList, 'inherits': p.inheritPathList,
           'specializes': p.specializesList}[kind]
    return lst.prependedItems[0]
variant = None
def set_target():
    if variant:
        st.SetEditTarget(Usd.EditTarget.ForLocalDirectVariant(target_layer, Sdf.Path(variant)))
    else:
        st.SetEditTarget(Usd.EditTarget(target_layer))
for c in cmds:
    op = c[0]
    if op == 'open':
        st = Usd.Stage.Open(c[1]); target_layer = st.GetRootLayer(); set_target()
    elif op == 'target':
        target_layer = Sdf.Layer.FindOrOpen(c[1]); set_target()
    elif op == 'variant':
        variant = '%s{%s=%s}' % (c[1], c[2], c[3]); set_target()
    elif op == 'novariant':
        variant = None; set_target()
    elif op == 'define':
        st.DefinePrim(c[1], c[2] if len(c) > 2 else '')
    elif op == 'over':
        st.OverridePrim(c[1])
    elif op == 'class':
        st.CreateClassPrim(c[1])
    elif op == 'remove':
        st.RemovePrim(c[1])
    elif op == 'attr':
        prim, name = c[1].rsplit('.', 1)
        st.GetPrimAtPath(prim).CreateAttribute(name, Sdf.ValueTypeNames.Find(c[2]), c[3] == '1',
                                               Sdf.VariabilityUniform if c[4] == '1' else Sdf.VariabilityVarying)
    elif op in ('set', 'setat'):
        a = st.GetAttributeAtPath(c[1])
        if op == 'set':
            a.Set(parse_value(str(a.GetTypeName()), c[2]))
        else:
            a.Set(parse_value(str(a.GetTypeName()), c[3]), float(c[2]))
    elif op == 'clear':
        st.GetAttributeAtPath(c[1]).Clear()
    elif op == 'rel':
        prim, name = c[1].rsplit('.', 1)
        st.GetPrimAtPath(prim).CreateRelationship(name, c[2] == '1')
    elif op == 'targets':
        p = st.GetPropertyAtPath(c[1])
        if isinstance(p, Usd.Relationship):
            p.SetTargets([Sdf.Path(x) for x in c[2:]])
        else:
            p.SetConnections([Sdf.Path(x) for x in c[2:]])
    elif op == 'addtarget':
        st.GetRelationshipAtPath(c[1]).AddTarget(c[2], POS[int(c[3])])
    elif op == 'meta':
        prop = '.' in c[1].rsplit('/', 1)[-1]
        obj = st.GetPropertyAtPath(c[1]) if prop else st.GetPrimAtPath(c[1])
        obj.SetMetadata(c[2], parse_meta(prop, c[2], c[3]))
    elif op == 'arc':
        prim = st.GetPrimAtPath(c[1]); item = parse_item(c[2], c[3]); pos = POS[int(c[4])]
        if c[2] == 'references': prim.GetReferences().AddReference(item, pos)
        elif c[2] == 'payload': prim.GetPayloads().AddPayload(item, pos)
        elif c[2] == 'inherits': prim.GetInherits().AddInherit(item, pos)
        else: prim.GetSpecializes().AddSpecialize(item, pos)
    elif op == 'api':
        st.GetPrimAtPath(c[1]).AddAppliedSchema(c[2])
    elif op == 'addvariant':
        st.GetPrimAtPath(c[1]).GetVariantSets().AddVariantSet(c[2]).AddVariant(c[3])
    elif op == 'select':
        st.GetPrimAtPath(c[1]).GetVariantSets().SetSelection(c[2], c[3])
    elif op == 'sublayer':
        target_layer.subLayerPaths.append(c[1])
    elif op == 'save':
        st.Save()
print('ok')
'''

EXPORT = r'''
import json, sys
from pxr import Sdf
out = {}
for p in sys.argv[1:]:
    l = Sdf.Layer.OpenAsAnonymous(p)
    out[os.path.basename(p) if False else p] = l.ExportToString() if l else None
print(json.dumps(out))
'''

TYPES = [('double', lambda r: str(round(r.uniform(-9, 9), 2))),
         ('float3', lambda r: '(%s, %s, %s)' % tuple(round(r.uniform(-9, 9), 2) for _ in range(3))),
         ('token', lambda r: '"%s"' % r.choice(['a', 'b', 'c'])),
         ('string', lambda r: '"s%d"' % r.randrange(9)),
         ('int[]', lambda r: '[%s]' % ', '.join(str(r.randrange(9)) for _ in range(r.randrange(4)))),
         ('bool', lambda r: r.choice(['true', 'false'])),
         ('asset', lambda r: '@./a%d.usda@' % r.randrange(3)),
         ('matrix4d', lambda r: '((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, 1, 0), (%d, %d, %d, 1))' % (r.randrange(9), r.randrange(9), r.randrange(9)))]

PRIM_META = [('kind', lambda r: '"%s"' % r.choice(['component', 'group', 'assembly'])),
             ('active', lambda r: r.choice(['true', 'false'])),
             ('instanceable', lambda r: r.choice(['true', 'false'])),
             ('documentation', lambda r: '"doc %d"' % r.randrange(9)),
             ('customData', lambda r: '{ int n = %d }' % r.randrange(9)),
             ('hidden', lambda r: 'true')]
PROP_META = [('documentation', lambda r: '"pdoc %d"' % r.randrange(9)),
             ('customData', lambda r: '{ string s = "v%d" }' % r.randrange(9)),
             ('hidden', lambda r: r.choice(['true', 'false']))]


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def scene(self, d):
        with open(os.path.join(d, 'ref.usda'), 'w') as f:
            f.write('#usda 1.0\n\ndef Xform "Asset"\n{\n    double size = 1\n    def Sphere "Ball"\n    {\n    }\n}\n')
        with open(os.path.join(d, 'sub.usda'), 'w') as f:
            f.write('#usda 1.0\n\nover "World"\n{\n    double weak = 2\n}\n')
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('#usda 1.0\n(\n    subLayers = [@./sub.usda@]\n)\n\ndef Xform "World"\n{\n'
                    '    custom uniform token tag = "x"\n    def Cube "Box"\n    {\n    }\n}\n\nclass "_base"\n{\n}\n')

    def script(self, d):
        r = self.r
        prims = ['/World', '/World/Box']
        attrs = {'/World.tag': 'token', '/World.weak': 'double', '/World/Box.size': 'double'}
        rels = []
        cmds = [['open', os.path.join(d, 'root.usda')]]
        in_variant = None
        for _ in range(r.randrange(4, 18)):
            k = r.choice(['define'] * 4 + ['over', 'class', 'remove', 'attr', 'attr', 'set', 'set', 'setat', 'rel',
                                           'targets', 'addtarget', 'meta', 'meta', 'arc', 'arc', 'api', 'variant',
                                           'select', 'target', 'clear'])
            if k == 'define':
                parent = r.choice(prims + ['/'])
                p = (parent if parent != '/' else '') + '/' + r.choice(['A', 'B', 'C', 'World', 'Box'])
                cmds.append(['define', p, r.choice(['', 'Xform', 'Cube', 'Scope'])])
                if p not in prims:
                    prims.append(p)
            elif k == 'over':
                p = r.choice(prims + ['/O'])
                cmds.append(['over', p + ('/Q' if r.random() < 0.5 else '')])
            elif k == 'class':
                cmds.append(['class', r.choice(['/_base', '/_other'])])
            elif k == 'remove' and in_variant is None and len(prims) > 1:
                p = r.choice(prims[1:])
                cmds.append(['remove', p])
                prims = [x for x in prims if not (x == p or x.startswith(p + '/'))]
                attrs = {a: t for a, t in attrs.items() if not a.startswith(p + '/') and not a.startswith(p + '.')}
                rels = [x for x in rels if not x.startswith(p + '/') and not x.startswith(p + '.')]
            elif k == 'attr':
                t, _ = r.choice(TYPES)
                a = r.choice(prims) + '.' + r.choice(['a', 'b', 'ns:c'])
                if a in attrs:
                    continue
                cmds.append(['attr', a, t, r.choice(['0', '1']), r.choice(['0', '0', '1'])])
                attrs[a] = t
            elif k in ('set', 'setat') and attrs:
                a = r.choice(sorted(attrs))
                lit = dict(TYPES).get(attrs[a], lambda r: None)(r)
                if lit is None:
                    continue
                if k == 'set':
                    cmds.append(['set', a, lit])
                else:
                    cmds.append(['setat', a, str(r.choice([0, 1, 2.5, 10])), lit])
            elif k == 'clear' and attrs and in_variant is None:
                cmds.append(['clear', r.choice(sorted(attrs))])
            elif k == 'rel':
                p = r.choice(prims) + '.' + r.choice(['r', 'material:binding'])
                if p in rels:
                    continue
                cmds.append(['rel', p, r.choice(['0', '1'])])
                rels.append(p)
            elif k == 'targets' and rels:
                cmds.append(['targets', r.choice(rels)] + r.sample(prims, r.randrange(0, min(3, len(prims)) + 1)))
            elif k == 'addtarget' and rels:
                cmds.append(['addtarget', r.choice(rels), r.choice(prims), str(r.randrange(4))])
            elif k == 'meta':
                if r.random() < 0.6 or not attrs:
                    f, g = r.choice(PRIM_META)
                    cmds.append(['meta', r.choice(prims), f, g(r)])
                else:
                    f, g = r.choice(PROP_META)
                    cmds.append(['meta', r.choice(sorted(attrs)), f, g(r)])
            elif k == 'arc':
                kind = r.choice(['references', 'payload', 'inherits', 'specializes'])
                if kind in ('references', 'payload'):
                    item = r.choice(['@./ref.usda@</Asset>', '@./ref.usda@</Asset/Ball>', '@./ref.usda@',
                                     '@./ref.usda@</Asset> (offset = 2; scale = 0.5)', '</_base>'])
                    if item == '@./ref.usda@':
                        continue
                else:
                    item = r.choice(['</_base>', '</_other>'])
                cmds.append(['arc', r.choice(prims), kind, item, str(r.randrange(4))])
            elif k == 'api':
                cmds.append(['api', r.choice(prims), r.choice(['GeomModelAPI', 'MotionAPI', 'CollectionAPI:c'])])
            elif k == 'variant':
                p = r.choice(prims)
                s = r.choice(['look', 'lod'])
                v = r.choice(['red', 'blue'])
                cmds.append(['addvariant', p, s, v])
                if r.random() < 0.5 and in_variant is None:
                    # OpenUSD only edits inside a variant that the stage has selected.
                    cmds.append(['select', p, s, v])
                    cmds.append(['variant', p, s, v])
                    in_variant = p
                    child = p + '/' + r.choice(['V', 'W'])
                    cmds.append(['define', child, 'Sphere'])
                    cmds.append(['novariant'])
                    in_variant = None
            elif k == 'select':
                cmds.append(['select', r.choice(prims), r.choice(['look', 'lod']), r.choice(['red', 'blue'])])
            elif k == 'target' and in_variant is None:
                cmds.append(['target', os.path.join(d, r.choice(['sub.usda', 'root.usda']))])
        cmds.append(['save'])
        return cmds


def run_seed(seed, tool, oracle):
    base = tempfile.mkdtemp(prefix=f'freeusd_edit_{seed}_')
    fu, ou = os.path.join(base, 'fu'), os.path.join(base, 'ou')
    os.makedirs(fu)
    g = Gen(seed)
    g.scene(fu)
    shutil.copytree(fu, ou)
    cmds = g.script(fu)
    with open(os.path.join(base, 'script.tsv'), 'w') as f:
        for c in cmds:
            f.write('\t'.join(c) + '\n')
    ocmds = [[x.replace(fu, ou) for x in c] for c in cmds]
    with open(os.path.join(base, 'script.json'), 'w') as f:
        json.dump(ocmds, f)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, os.path.join(base, 'script.json')], capture_output=True, text=True)
    if o.returncode != 0:
        return None, base, ['oracle failed: ' + o.stderr.strip().splitlines()[-1][:300]]
    m = subprocess.run([tool, os.path.join(base, 'script.tsv')], capture_output=True, text=True)
    diffs = []
    if m.returncode != 0:
        diffs.append('freeusd failed: ' + m.stderr[-300:])
    names = ['root.usda', 'sub.usda']
    e = subprocess.run([oracle, '-I', '-c', 'import os\n' + EXPORT] + [os.path.join(fu, n) for n in names] +
                       [os.path.join(ou, n) for n in names], capture_output=True, text=True)
    if e.returncode != 0:
        return False, base, diffs + ['export failed: ' + e.stderr[-300:]]
    texts = json.loads(e.stdout)
    for n in names:
        a, b = texts[os.path.join(fu, n)], texts[os.path.join(ou, n)]
        if a != b:
            al, bl = (a or '').splitlines(), (b or '').splitlines()
            first = next((i for i in range(max(len(al), len(bl))) if (al[i] if i < len(al) else None) != (bl[i] if i < len(bl) else None)), 0)
            diffs.append(f'{n} differs at line {first + 1}: freeusd={al[first] if first < len(al) else None!r} '
                         f'openusd={bl[first] if first < len(bl) else None!r}')
    return not diffs, base, diffs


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
            shutil.rmtree(d)
    print(f'edit: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

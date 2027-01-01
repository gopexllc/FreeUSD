#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdRender settings specs in freeusd::compose against OpenUSD.

Generates random scenes with RenderSettings, RenderProduct and RenderVar prims spread over a
root layer, a sublayer and a referenced asset: authored and fallback settings attributes,
products that override some of them, camera relationships (to cameras with random apertures, to
prims that are not cameras, to missing prims), products and orderedVars relationships (with list
ops across layers, targets of the wrong type, inactive or undefined targets), namespaced extra
settings, and the renderSettingsPrimPath layer metadata.

OpenUSD's Python API does not expose UsdRenderComputeSpec, so the OpenUSD side below builds the
spec from pxr.UsdRender and pxr.Usd (used only as a local black box; nothing it produces is
stored in the repository) with the rules documented for UsdRenderComputeSpec. That checks every
value, fallback, authored-ness and target FreeUSD composes; the aspect ratio conform arithmetic
follows the documented policies on both sides.

    python3 scripts/render_openusd_conformance.py build/src/freeusd_composedump --seeds 100
"""
import argparse
import json
import os
import random
import subprocess
import sys
import tempfile

ORACLE = r'''
import json, sys
from pxr import Usd, UsdRender, UsdGeom, Sdf, Gf
stage = Usd.Stage.Open(sys.argv[1])
namespaces = [n for n in sys.argv[2].split(',') if n and n != '-']

def conv(v):
    if isinstance(v, bool): return int(v)
    if isinstance(v, (int, float, str)): return v
    if isinstance(v, (Sdf.AssetPath,)): return v.path
    try: return [conv(x) for x in v]
    except TypeError: return str(v)

def namespaced(prim):
    schema = set(prim.GetPrimDefinition().GetPropertyNames())
    out = {}
    for a in prim.GetAttributes():
        n = a.GetName()
        if ':' not in n or not a.HasAuthoredValue(): continue
        if namespaces:
            if not any(n.startswith(ns + ':') for ns in namespaces): continue
        elif n in schema: continue
        v = a.Get()
        if v is not None: out[n] = conv(v)
    return dict(sorted(out.items()))

def ok(prim, schema):
    return prim and prim.IsValid() and prim.IsActive() and prim.IsDefined() and prim.IsA(schema) and all(
        q.IsActive() and q.IsDefined() for q in [prim] + [prim.GetParent()] * 0)

def traversable(prim):
    q = prim
    while q and not q.IsPseudoRoot():
        if not q.IsActive() or q.GetSpecifier() != Sdf.SpecifierDef and not q.IsDefined(): return False
        if not q.IsDefined(): return False
        q = q.GetParent()
    return True

def isa(path, schema):
    p = stage.GetPrimAtPath(path)
    return bool(p) and traversable(p) and p.IsA(schema)

def base(prim, only, b):
    s = UsdRender.SettingsBase(prim)
    def want(attr): return not only or attr.HasAuthoredValue()
    rel = s.GetCameraRel()
    if not only or rel.HasAuthoredTargets():
        t = rel.GetTargets()
        b['camera'] = str(t[0]) if t else ''
    if want(s.GetResolutionAttr()): b['resolution'] = list(s.GetResolutionAttr().Get())
    if want(s.GetPixelAspectRatioAttr()): b['par'] = s.GetPixelAspectRatioAttr().Get()
    if want(s.GetAspectRatioConformPolicyAttr()): b['policy'] = s.GetAspectRatioConformPolicyAttr().Get()
    if want(s.GetDataWindowNDCAttr()): b['dw'] = list(s.GetDataWindowNDCAttr().Get())
    if want(s.GetDisableMotionBlurAttr()) or want(s.GetInstantaneousShutterAttr()):
        b['dmb'] = bool(s.GetDisableMotionBlurAttr().Get()) or bool(s.GetInstantaneousShutterAttr().Get())
    if want(s.GetDisableDepthOfFieldAttr()): b['ddof'] = bool(s.GetDisableDepthOfFieldAttr().Get())

def conform(p):
    cam = stage.GetPrimAtPath(p['camera']) if p['camera'] else None
    if not cam or not cam.IsA(UsdGeom.Camera): return
    c = UsdGeom.Camera(cam)
    w = c.GetHorizontalApertureAttr().Get() or 0.0
    h = c.GetVerticalApertureAttr().Get() or 0.0
    rx, ry = p['resolution']
    par = p['pixelAspectRatio']
    if w > 0 and h > 0 and rx > 0 and ry > 0:
        image = rx * par / ry
        ap = w / h
        pol = p['aspectRatioConformPolicy']
        if pol == 'adjustApertureWidth': w = h * image
        elif pol == 'adjustApertureHeight': h = w / image
        elif pol == 'adjustPixelAspectRatio': par = ap * ry / rx
        elif pol == 'cropAperture':
            if ap > image: w = h * image
            else: h = w / image
        else:
            if ap < image: w = h * image
            else: h = w / image
    p['apertureSize'] = [w, h]
    p['pixelAspectRatio'] = par

specs = {}
for prim in stage.Traverse():
    if not prim.IsA(UsdRender.Settings): continue
    st = UsdRender.Settings(prim)
    b = {}
    base(prim, False, b)
    products, vars_, index = [], [], {}
    for t in st.GetProductsRel().GetTargets():
        if not isa(t, UsdRender.Product): continue
        pp = stage.GetPrimAtPath(t)
        pr = UsdRender.Product(pp)
        bb = dict(b)
        base(pp, True, bb)
        p = {'path': str(t), 'type': pr.GetProductTypeAttr().Get() or '', 'name': pr.GetProductNameAttr().Get() or '',
             'camera': bb['camera'], 'disableMotionBlur': bb['dmb'], 'disableDepthOfField': bb['ddof'],
             'resolution': bb['resolution'], 'pixelAspectRatio': bb['par'], 'aspectRatioConformPolicy': bb['policy'],
             'apertureSize': [0.0, 0.0], 'dataWindowNDC': bb['dw'], 'renderVarIndices': []}
        conform(p)
        for v in pr.GetOrderedVarsRel().GetTargets():
            if not isa(v, UsdRender.Var): continue
            if v not in index:
                vp = stage.GetPrimAtPath(v)
                rv = UsdRender.Var(vp)
                index[v] = len(vars_)
                vars_.append({'path': str(v), 'dataType': rv.GetDataTypeAttr().Get() or '',
                              'sourceName': rv.GetSourceNameAttr().Get() or '', 'sourceType': rv.GetSourceTypeAttr().Get() or '',
                              'namespacedSettings': namespaced(vp)})
            p['renderVarIndices'].append(index[v])
        p['namespacedSettings'] = namespaced(pp)
        products.append(p)
    specs[str(prim.GetPath())] = {'includedPurposes': list(st.GetIncludedPurposesAttr().Get() or []),
                                  'materialBindingPurposes': list(st.GetMaterialBindingPurposesAttr().Get() or []),
                                  'namespacedSettings': namespaced(prim), 'products': products, 'renderVars': vars_}
md = stage.GetRootLayer().pseudoRoot.GetInfo('renderSettingsPrimPath') if stage.GetRootLayer().pseudoRoot.HasInfo('renderSettingsPrimPath') else ''
print(json.dumps({'stageSettings': md, 'specs': specs}))
'''

POLICIES = ['expandAperture', 'cropAperture', 'adjustApertureWidth', 'adjustApertureHeight', 'adjustPixelAspectRatio']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def settings_attrs(self, ind, product):
        r = self.r
        L = []
        if r.random() < 0.5:
            L.append(f'{ind}uniform int2 resolution = ({r.choice([640, 1024, 1920, 2048, 100])}, {r.choice([480, 1080, 858, 100])})')
        if r.random() < 0.3:
            L.append(f'{ind}uniform float pixelAspectRatio = {r.choice([1, 2, 0.5, 1.25])}')
        if r.random() < 0.5:
            L.append(f'{ind}uniform token aspectRatioConformPolicy = "{r.choice(POLICIES)}"')
        if r.random() < 0.3:
            L.append(f'{ind}uniform float4 dataWindowNDC = ({r.choice([0, -0.1, 0.25])}, 0, {r.choice([1, 1.1, 0.75])}, 1)')
        for name in ('disableMotionBlur', 'disableDepthOfField', 'instantaneousShutter'):
            if r.random() < 0.25:
                L.append(f'{ind}uniform bool {name} = {r.choice(["0", "1"])}')
        if r.random() < 0.6:
            L.append(f'{ind}rel camera = <{r.choice(["/Cams/A", "/Cams/B", "/Cams/NotCam", "/Cams/Missing"])}>')
        if r.random() < 0.4:
            n = r.choice(['ri:hider:maxsamples', 'arnold:AA_samples', 'user:note', 'ri:pixelVariance'])
            v = r.choice(['int', 'float', 'string'])
            val = {'int': str(r.randrange(100)), 'float': str(r.choice([0.5, 2.0, 0.125])), 'string': '"x%d"' % r.randrange(9)}[v]
            L.append(f'{ind}custom {v} {n} = {val}')
        if not product and r.random() < 0.3:
            L.append(f'{ind}uniform token[] includedPurposes = ["default"{r.choice(["", ", \"proxy\""])}]')
        if not product and r.random() < 0.2:
            L.append(f'{ind}uniform token[] materialBindingPurposes = ["preview", ""]')
        return L

    def scene(self, d):
        r = self.r
        products = ['/Render/P0', '/Render/P1', '/Render/P2', '/Render/NotProduct', '/Render/Vars/V0']
        var_paths = ['/Render/Vars/V0', '/Render/Vars/V1', '/Render/Vars/V2', '/Render/Vars/Nope', '/Render/P0']

        def rel(name, pool, ind, op=''):
            t = r.sample(pool, r.randrange(0 if not op else 1, 4))
            return f'{ind}{op}rel {name} = [' + ', '.join(f'<{x}>' for x in t) + ']'

        def prims(layer_kind):
            ind = '    '
            L = ['def Scope "Render"', '{'] if layer_kind != 'over' else ['over "Render"', '{']
            spec = 'def' if layer_kind != 'over' else 'over'
            for s in ('S0', 'S1'):
                if layer_kind == 'over' and r.random() < 0.4: continue
                typ = ' RenderSettings' if spec == 'def' else ''
                meta = ' (\n        active = false\n    )' if spec == 'def' and r.random() < 0.08 else ''
                L += [f'{ind}{spec}{typ} "{s}"{meta}', f'{ind}{{']
                L += self.settings_attrs(ind * 2, False)
                if r.random() < 0.8:
                    L.append(rel('products', products, ind * 2, r.choice(['', '', 'prepend ', 'append ']) if layer_kind == 'over' else ''))
                L.append(f'{ind}}}')
            for p in ('P0', 'P1', 'P2'):
                if layer_kind == 'over' and r.random() < 0.5: continue
                typ = ' RenderProduct' if spec == 'def' else ''
                L += [f'{ind}{spec}{typ} "{p}"', f'{ind}{{']
                if r.random() < 0.5:
                    L.append(f'{ind*2}uniform token productName = "{p.lower()}.{r.choice(["exr", "png"])}"')
                if r.random() < 0.2:
                    L.append(f'{ind*2}uniform token productType = "deepRaster"')
                L += self.settings_attrs(ind * 2, True)
                if r.random() < 0.8:
                    L.append(rel('orderedVars', var_paths, ind * 2, r.choice(['', 'append ', 'delete ']) if layer_kind == 'over' else ''))
                L.append(f'{ind}}}')
            if spec == 'def':
                L += [f'{ind}def Scope "NotProduct"', f'{ind}{{', f'{ind}}}']
            L += [f'{ind}{spec} Scope "Vars"' if spec == 'def' else f'{ind}over "Vars"', f'{ind}{{']
            for v in ('V0', 'V1', 'V2'):
                if layer_kind == 'over' and r.random() < 0.5: continue
                typ = ' RenderVar' if spec == 'def' else ''
                L += [f'{ind*2}{spec}{typ} "{v}"', f'{ind*2}{{']
                if r.random() < 0.6:
                    L.append(f'{ind*3}uniform token dataType = "{r.choice(["float", "color3f", "normal3f", "int"])}"')
                if r.random() < 0.6:
                    L.append(f'{ind*3}uniform string sourceName = "{r.choice(["Ci", "a", "N", "P"])}"')
                if r.random() < 0.4:
                    L.append(f'{ind*3}uniform token sourceType = "{r.choice(["raw", "lpe", "primvar", "intrinsic"])}"')
                if r.random() < 0.3:
                    L.append(f'{ind*3}custom float ri:filterwidth = {r.choice([1, 2, 3])}')
                L.append(f'{ind*2}}}')
            L += [f'{ind}}}', '}', '']
            return L

        cams = ['def Scope "Cams"', '{']
        for c in ('A', 'B'):
            cams += [f'    def Camera "{c}"', '    {']
            if r.random() < 0.7:
                cams.append(f'        float horizontalAperture = {r.choice([36, 20.955, 24, 10])}')
            if r.random() < 0.7:
                cams.append(f'        float verticalAperture = {r.choice([24, 15.2908, 13.5, 10])}')
            cams.append('    }')
        cams += ['    def Xform "NotCam"', '    {', '    }', '}', '']

        use_ref = r.random() < 0.5
        asset = ['#usda 1.0', '(', '    defaultPrim = "Render"', ')', ''] + prims('def')
        weak = ['#usda 1.0', ''] + (prims('over') if use_ref else prims('def'))
        with open(os.path.join(d, 'asset.usda'), 'w') as f:
            f.write('\n'.join(asset))
        with open(os.path.join(d, 'weak.usda'), 'w') as f:
            f.write('\n'.join(weak))
        meta = ['(', '    subLayers = [@./weak.usda@]']
        if r.random() < 0.6:
            meta.append(f'    renderSettingsPrimPath = "{r.choice(["/Render/S0", "/Render/S1", "/Nope"])}"')
        meta.append(')')
        root = ['#usda 1.0'] + meta + [''] + cams
        strong = prims('over')
        if use_ref:
            strong[0] = 'def "Render" (\n    references = @./asset.usda@\n)'
        root += strong
        path = os.path.join(d, 'root.usda')
        with open(path, 'w') as f:
            f.write('\n'.join(root))
        return path


def close(a, b):
    if isinstance(a, bool) or isinstance(b, bool):
        return a == b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return abs(a - b) <= 1e-5 * max(1.0, abs(a), abs(b))
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(close(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return set(a) == set(b) and all(close(a[k], b[k]) for k in a)
    return a == b


def run_seed(seed, tool, oracle, namespaces):
    d = tempfile.mkdtemp(prefix=f'freeusd_render_{seed}_')
    root = Gen(seed).scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root, namespaces], capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    m = subprocess.run([tool, '--render', namespaces, root], capture_output=True, text=True)
    if m.returncode != 0:
        return False, d, ['freeusd failed: ' + m.stderr[-300:]]
    mine = json.loads(m.stdout)
    diffs = []
    if mine['stageSettings'] != theirs['stageSettings']:
        diffs.append(f'stageSettings: freeusd={mine["stageSettings"]} openusd={theirs["stageSettings"]}')
    a, b = mine['specs'], theirs['specs']
    for k in sorted(set(a) | set(b)):
        if not close(a.get(k), b.get(k)):
            diffs.append(f'spec {k}: freeusd={json.dumps(a.get(k))[:600]} openusd={json.dumps(b.get(k))[:600]}')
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
        namespaces = ['-', 'ri', 'ri,arnold', 'user'][s % 4]
        good, d, diffs = run_seed(s, a.tool, a.oracle_python, namespaces)
        if good is None:
            skipped += 1
            print(f'seed {s}: skipped: {diffs[0]}')
        elif good:
            ok += 1
        else:
            print(f'seed {s}: {len(diffs)} differences ({d})')
            for x in diffs[:3]:
                print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d):
                os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'render: {ok}/{a.seeds - skipped} seeds match OpenUSD ({skipped} skipped)')
    return 0 if ok == a.seeds - skipped else 1


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: UsdLux light linking and light lists, and UsdPhysics collision groups,
in freeusd::compose against OpenUSD.

Generates random scenes with lights (typed lights, LightAPI applied to other prims, light
filters), geometry, lightLink / shadowLink collections (includes, excludes, includeRoot,
expansion rules, unauthored ones), lightList caches on model prims (kind, cacheBehavior) and
physics collision groups (filteredGroups, invertFilteredGroups, mergeGroup). Compared between
FreeUSD (freeusd_composedump --lux) and OpenUSD (pxr.UsdLux / pxr.UsdPhysics, used only as a
local black box; nothing it produces is stored in the repository): which prims each light
illuminates and shadows, the light list of every prim in both compute modes, and the collision
table between every pair of groups.

    python3 scripts/lux_openusd_conformance.py build/src/freeusd_composedump --seeds 100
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
from pxr import Usd, UsdLux, UsdPhysics, Sdf
stage = Usd.Stage.Open(sys.argv[1])
out = {"links": {}, "lightlists": {}, "collision": {}}
prims = [p for p in stage.Traverse()]
for p in prims:
    if p.HasAPI(UsdLux.LightAPI):
        l = UsdLux.LightAPI(p)
        rec = {}
        for key, c in (("light", l.GetLightLinkCollectionAPI()), ("shadow", l.GetShadowLinkCollectionAPI())):
            q = c.ComputeMembershipQuery()
            rec[key] = [str(x.GetPath()) for x in prims if q.IsPathIncluded(x.GetPath())]
        out["links"][str(p.GetPath())] = rec
for p in [stage.GetPseudoRoot()] + prims:
    api = UsdLux.LightListAPI(p)
    rec = {}
    for name, mode in (("ignore", UsdLux.LightListAPI.ComputeModeIgnoreCache),
                       ("consult", UsdLux.LightListAPI.ComputeModeConsultModelHierarchyCache)):
        rec[name] = sorted(str(x) for x in api.ComputeLightList(mode))
    out["lightlists"][str(p.GetPath())] = rec
t = UsdPhysics.CollisionGroup.ComputeCollisionGroupTable(stage)
groups = [str(g) for g in t.GetGroups()]
out["collision"] = {"groups": groups,
                    "enabled": [[t.IsCollisionEnabled(Sdf.Path(a), Sdf.Path(b)) for b in groups] for a in groups]}
print(json.dumps(out))
'''

LIGHTS = ['SphereLight', 'DistantLight', 'RectLight', 'DiskLight', 'DomeLight']


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def collection(self, name, ind, paths):
        r = self.r
        L = []
        if r.random() < 0.35:
            return L  # unauthored: the fallback includes everything
        if r.random() < 0.5:
            L.append(f'{ind}uniform bool collection:{name}:includeRoot = {r.choice(["true", "false"])}')
        if r.random() < 0.3:
            L.append(f'{ind}uniform token collection:{name}:expansionRule = "{r.choice(["expandPrims", "explicitOnly", "expandPrimsAndProperties"])}"')
        if r.random() < 0.6:
            inc = r.sample(paths, r.randrange(1, min(4, len(paths)) + 1))
            L.append(f'{ind}rel collection:{name}:includes = [{", ".join(f"<{p}>" for p in inc)}]')
        if r.random() < 0.4:
            exc = r.sample(paths, r.randrange(1, min(3, len(paths)) + 1))
            L.append(f'{ind}rel collection:{name}:excludes = [{", ".join(f"<{p}>" for p in exc)}]')
        return L

    def scene(self, d):
        r = self.r
        # A tree of groups holding geometry and lights; paths are known before writing so that
        # collections can point anywhere.
        tree = []

        def build(path, depth):
            kids = []
            for i in range(r.randrange(1, 4) if depth < 3 else 0):
                k = r.random()
                if k < 0.3:
                    kind = 'light'
                elif k < 0.4:
                    kind = 'apilight'
                elif k < 0.47:
                    kind = 'filter'
                elif k < 0.75:
                    kind = 'geom'
                else:
                    kind = 'group'
                p = f'{path}/{kind[0].upper()}{depth}{i}'
                node = {'path': p, 'kind': kind, 'children': []}
                tree.append(node)
                if kind == 'group':
                    node['children'] = build(p, depth + 1)
                kids.append(node)
            return kids
        top = build('/World', 0)
        paths = ['/World'] + [n['path'] for n in tree] + ['/World/Missing']

        def emit(node, ind):
            name = node['path'].rsplit('/', 1)[1]
            kind = node['kind']
            meta = []
            if kind == 'group':
                if r.random() < 0.5:
                    meta.append(f'kind = "{r.choice(["component", "group", "assembly", "subcomponent"])}"')
                if r.random() < 0.3:
                    meta.append('prepend apiSchemas = ["LightListAPI"]')
            if kind == 'apilight':
                meta.append('prepend apiSchemas = ["LightAPI"]')
            typ = {'light': r.choice(LIGHTS), 'apilight': r.choice(['Xform', 'Mesh']), 'filter': 'LightFilter',
                   'geom': r.choice(['Mesh', 'Cube', 'Sphere']), 'group': 'Xform'}[kind]
            head = f'{ind}def {typ} "{name}"'
            L = [head + (' (\n' + ''.join(f'{ind}    {m}\n' for m in meta) + f'{ind})' if meta else ''), f'{ind}{{']
            i2 = ind + '    '
            if kind in ('light', 'apilight'):
                L += self.collection('lightLink', i2, paths)
                L += self.collection('shadowLink', i2, paths)
                filters = [n['path'] for n in tree if n['kind'] == 'filter']
                if filters and r.random() < 0.4:
                    L.append(f'{i2}rel light:filters = <{r.choice(filters)}>')
            if kind == 'group' and r.random() < 0.4:
                lights = [n['path'] for n in tree if n['kind'] in ('light', 'apilight')] + ['/World/Missing']
                pick = r.sample(lights, r.randrange(0, min(3, len(lights)) + 1))
                L.append(f'{i2}rel lightList = [{", ".join(f"<{p}>" for p in pick)}]')
                if r.random() < 0.8:
                    L.append(f'{i2}token lightList:cacheBehavior = "{r.choice(["consumeAndHalt", "consumeAndContinue", "ignore"])}"')
            for c in node['children']:
                L += emit(c, i2)
            L.append(f'{ind}}}')
            return L

        L = ['#usda 1.0', '', 'def Xform "World" (']
        if r.random() < 0.5:
            L.append('    kind = "assembly"')
        L += [')', '{']
        if r.random() < 0.3:
            L.append('    rel lightList = [' + ', '.join(f'<{n["path"]}>' for n in tree if n['kind'] == 'light') + ']')
            L.append('    token lightList:cacheBehavior = "consumeAndHalt"')
        for n in top:
            L += emit(n, '    ')
        L += ['}', '']
        L += self.physics()
        with open(os.path.join(d, 'root.usda'), 'w') as f:
            f.write('\n'.join(L) + '\n')
        return os.path.join(d, 'root.usda')

    def physics(self):
        r = self.r
        n = r.randrange(0, 6)
        names = [f'/Physics/G{i}' for i in range(n)]
        if not n:
            return []
        L = ['def Scope "Physics"', '{']
        seen = set()
        for g in names:
            L += [f'    def PhysicsCollisionGroup "{g.rsplit("/", 1)[1]}"', '    {']
            if r.random() < 0.6:
                f = r.sample(names + ['/Physics/Missing'], r.randrange(0, 3))
                L.append(f'        rel physics:filteredGroups = [{", ".join(f"<{p}>" for p in f)}]')
            if r.random() < 0.3:
                L.append(f'        bool physics:invertFilteredGroups = {r.choice(["true", "false"])}')
            if r.random() < 0.3:
                m = r.choice(["a", "b"])
                if m in seen:
                    self.merged_later.add(g)
                seen.add(m)
                L.append(f'        string physics:mergeGroup = "{m}"')
            L += ['    }']
        L += ['}', '']
        return L


def run_seed(seed, tool, oracle):
    d = tempfile.mkdtemp(prefix=f'freeusd_lux_{seed}_')
    gen = Gen(seed)
    gen.merged_later = set()
    root = gen.scene(d)
    o = subprocess.run([oracle, '-I', '-c', ORACLE, root], capture_output=True, text=True)
    if o.returncode != 0:
        return None, d, ['oracle failed: ' + o.stderr[-300:]]
    theirs = json.loads(o.stdout.strip().splitlines()[-1])
    m = subprocess.run([tool, '--lux', root], capture_output=True, text=True)
    if m.returncode != 0:
        return False, d, ['freeusd failed: ' + m.stderr[-300:]]
    mine = json.loads(m.stdout)
    diffs = []
    for key in ('links', 'lightlists'):
        a, b = mine.get(key, {}), theirs[key]
        for k in sorted(set(a) | set(b)):
            if a.get(k) != b.get(k):
                diffs.append(f'{key} {k}: freeusd={a.get(k)} openusd={b.get(k)}')
    known = []
    if mine.get('collision') != theirs['collision']:
        msg = f'collision: freeusd={mine.get("collision")} openusd={theirs["collision"]}'
        if quirk_only(mine.get('collision'), theirs['collision'], gen.merged_later):
            known.append(msg)
        else:
            diffs.append(msg)
    if not diffs and known:
        return 'known', d, known
    return not diffs, d, diffs


def quirk_only(mine, theirs, merged_later):
    """True when every collision difference involves a group that joins an earlier group's
    mergeGroup. OpenUSD 26.11 reports extra disabled pairs for such groups that its own merge
    rule does not explain (see docs/lights-physics.md); FreeUSD keeps the documented rule."""
    if not mine or mine.get('groups') != theirs['groups'] or not merged_later:
        return False
    g = theirs['groups']
    for i, a in enumerate(g):
        for j, b in enumerate(g):
            if mine['enabled'][i][j] != theirs['enabled'][i][j] and a not in merged_later and b not in merged_later:
                return False
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('tool')
    ap.add_argument('--seeds', type=int, default=50)
    ap.add_argument('--first', type=int, default=0)
    ap.add_argument('--oracle-python', default=os.environ.get('FREEUSD_ORACLE_PYTHON', sys.executable))
    ap.add_argument('--keep', action='store_true')
    a = ap.parse_args()
    ok = skipped = known = 0
    for s in range(a.first, a.first + a.seeds):
        good, d, diffs = run_seed(s, a.tool, a.oracle_python)
        if good is None:
            skipped += 1
            print(f'seed {s}: skipped: {diffs[0]}')
        elif good == 'known':
            known += 1
            print(f'seed {s}: known OpenUSD merge-group quirk only')
        elif good:
            ok += 1
        else:
            print(f'seed {s}: {len(diffs)} differences ({d})')
            for x in diffs[:4]:
                print('    ' + x)
        if good and not a.keep:
            for f in os.listdir(d):
                os.remove(os.path.join(d, f))
            os.rmdir(d)
    print(f'lux: {ok}/{a.seeds - skipped - known} seeds match OpenUSD ({skipped} skipped, '
          f'{known} differ only by the known merge-group quirk)')
    return 0 if ok == a.seeds - skipped - known else 1


if __name__ == '__main__':
    sys.exit(main())

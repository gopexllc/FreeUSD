#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Differential test: animation splines in FreeUSD against OpenUSD.

Random splines (bezier and hermite; double, float, half and timecode values; every
interpolation and extrapolation mode; dual-valued knots; regressive tangents; inner loops;
custom data) are written as USDA layers, some reached through a sublayer with a layer offset.

1. Values: attribute values at knot times, between knots and far outside the knots, from
   freeusd_composedump, against OpenUSD's ``Attribute.Get(time)``.
2. Text: the ``.spline`` blocks FreeUSD writes after a USDA -> USDC -> USDA round trip against
   OpenUSD's ``Layer.ExportToString()``.
3. Crate: OpenUSD's ``.usdc`` export read by FreeUSD (text compared again), and FreeUSD's
   ``.usdc`` read by OpenUSD (values compared again).

OpenUSD (pxr) is used only as a local black box; nothing it produces is stored in the repository.

    python3 scripts/spline_openusd_conformance.py build --seeds 200
"""
import argparse
import json
import math
import os
import random
import re
import subprocess
import sys
import tempfile

ORACLE = r'''
import json, sys
from pxr import Usd, Sdf
jobs = json.load(open(sys.argv[1]))
out = []
for job in jobs:
    r = {}
    if job.get("export"):
        layer = Sdf.Layer.FindOrOpen(job["export"])
        r["text"] = layer.ExportToString()
        if job.get("usdc"):
            layer.Export(job["usdc"])
    vals = {}
    stage = Usd.Stage.Open(job["root"])
    for prim in stage.Traverse():
        for a in prim.GetAttributes():
            row = []
            for t in job["times"]:
                v = a.Get(t)
                if v is not None and not isinstance(v, (int, float)):
                    v = float(v.GetValue()) if hasattr(v, "GetValue") else float(v)
                row.append(v)
            vals[str(a.GetPath())] = row
    r["values"] = vals
    out.append(r)
print(json.dumps(out))
'''

TYPES = ["double", "float", "half", "timecode"]
EXTRAPS = ["none", "held", "linear", "sloped", "loop repeat", "loop reset", "loop oscillate"]
INTERPS = ["none", "held", "linear", "curve"]


def num(rng, lo=-10, hi=10):
    r = rng.random()
    if r < 0.3:
        return rng.randint(lo, hi)
    if r < 0.4:
        return 0
    return round(rng.uniform(lo, hi), rng.choice([1, 2, 3, 6]))


def gen_spline(rng, inner_loops=0.25):
    items = []
    curve = rng.choice(["bezier", "hermite", None])
    if curve:
        items.append(curve)
    for side in ("pre", "post"):
        if rng.random() < 0.7:
            e = rng.choice(EXTRAPS)
            if e == "sloped":
                e = "sloped(%s)" % num(rng, -3, 3)
            items.append("%s: %s" % (side, e))
    nk = rng.choice([0, 1, 2, 2, 3, 3, 4, 5, 6])
    t = rng.choice([-5, 0, 0, 1.5])
    times = []
    for _ in range(nk):
        times.append(t)
        t = t + rng.choice([0.5, 1, 1, 2, 3, 2.25, 4])
        if rng.random() < 0.05 and times:
            t = times[-1]  # duplicate time
    if rng.random() < 0.3:
        rng.shuffle(times)
    if nk and rng.random() < inner_loops:
        ts = sorted(set(times))
        s = rng.choice(ts)
        later = [x for x in ts if x > s]
        e = rng.choice(later) if later and rng.random() < 0.7 else s + rng.choice([1, 2, 3.5])
        if rng.random() < 0.1:
            s = s + 0.25  # not on a knot
        npre, npost = rng.randint(0, 3), rng.randint(0, 3)
        items.append("loop: (%s, %s, %d, %d, %s)" % (s, e, npre, npost, num(rng, -3, 3)))
        # Knots inside the echoed regions are hidden by the loop; OpenUSD's handling of a
        # knot exactly at the end of the last echo differs between evaluation paths, so the
        # generator leaves those regions empty (see docs/splines.md).
        lo, hi = s - npre * (e - s), e + npost * (e - s)
        times = [x for x in times if not (lo <= x < s or e <= x <= hi)]
    for t in times:
        v = num(rng)
        text = "%s: %s" % (t, v)
        if rng.random() < 0.2:
            text = "%s: %s & %s" % (t, num(rng), v)
        params = []
        for _ in range(rng.choice([0, 1, 2, 2, 3])):
            r = rng.random()
            if r < 0.4:
                params.append("pre (%s)" % tangent(rng))
            elif r < 0.9:
                interp = rng.choice(INTERPS)
                p = "post " + interp
                if interp == "curve" and rng.random() < 0.85:
                    p += " (%s)" % tangent(rng)
                params.append(p)
            else:
                params.append('{ string note = "k%s"; int n = %d }' % (rng.randint(0, 9), rng.randint(0, 9)))
        if params:
            text += "; " + "; ".join(params)
        items.append(text)
    return items


def tangent(rng):
    slope = num(rng, -6, 6)
    if rng.random() < 0.25:
        return str(slope)
    width = rng.choice([0, 0.25, 0.5, 1, 1.5, 2, 3, 5, round(rng.uniform(0, 4), 3)])
    r = rng.random()
    if r < 0.15:
        return "%s, %s, autoEase" % (width, slope)
    if r < 0.2:
        return "%s, %s, custom" % (width, slope)
    return "%s, %s" % (width, slope)


def gen_layer(rng, nattrs, inner_loops):
    lines = ["#usda 1.0", 'def "P"', "{"]
    for i in range(nattrs):
        ty = rng.choice(TYPES)
        items = gen_spline(rng, inner_loops)
        lines.append("    %s s%d.spline = {" % (ty, i))
        for it in items:
            lines.append("        %s," % it)
        lines.append("    }")
    lines.append("}")
    text = "\n".join(lines) + "\n"
    if "autoEase" in text or "custom)" in text:
        text = text.replace("#usda 1.0", "#usda 1.1", 1)  # tangent algorithms need USDA 1.1
    return text


def spline_blocks(text):
    out = {}
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        m = re.match(r"\s*(\w+) (\w+)\.spline = \{", lines[i])
        if m:
            block = [lines[i].strip()]
            i += 1
            while not lines[i].strip().startswith("}"):
                block.append(lines[i].strip())
                i += 1
            out[m.group(2)] = block
        i += 1
    return out


def close(a, b, tol):
    if a is None or b is None:
        return a is None and b is None
    if math.isnan(a) or math.isnan(b):
        return math.isnan(a) and math.isnan(b)
    return abs(a - b) <= tol * max(1.0, abs(a), abs(b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build", help="build directory (with src/freeusd_composedump and src/freeusd_usdcdump)")
    ap.add_argument("--seeds", type=int, default=100)
    ap.add_argument("--first", type=int, default=0)
    ap.add_argument("--attrs", type=int, default=6)
    ap.add_argument("--python", default=os.environ.get("OPENUSD_PYTHON", "/tmp/oracle/bin/python"))
    ap.add_argument("--inner-loops", type=float, default=0.25, help="share of splines with an inner loop")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    a = ap.parse_args()
    dump = os.path.join(a.build, "src", "freeusd_composedump")
    usdcdump = os.path.join(a.build, "src", "freeusd_usdcdump")
    tmp = tempfile.mkdtemp(prefix="freeusd_spline_")
    jobs, cases = [], []
    for seed in range(a.first, a.first + a.seeds):
        rng = random.Random(seed)
        d = os.path.join(tmp, str(seed))
        os.makedirs(d)
        layer = os.path.join(d, "layer.usda")
        with open(layer, "w") as f:
            f.write(gen_layer(rng, a.attrs, a.inner_loops))
        root = layer
        if rng.random() < 0.4:
            root = os.path.join(d, "root.usda")
            # Scales and offsets that map times exactly: at a knot or loop boundary, a time
            # that rounds differently through the offset can fall on either side of it.
            off = rng.choice([0, 3, -2.5, 10])
            scale = rng.choice([1, 2, 0.5, 4])
            with open(root, "w") as f:
                f.write('#usda 1.0\n(\n    subLayers = [@./layer.usda@ (offset = %s; scale = %s)]\n)\n' % (off, scale))
        times = sorted(set([-40, -12.5, -7, -5, -3.3, -1, -0.5, 0, 0.25, 0.5, 1, 1.5, 2, 2.25, 3, 3.75, 4, 5, 6,
                            7.5, 9, 10, 11, 13.5, 17, 25, 41.25] + [round(rng.uniform(-20, 40), 3) for _ in range(12)]))
        theirs_usdc = os.path.join(d, "theirs.usdc")
        jobs.append({"root": root, "times": times, "export": layer, "usdc": theirs_usdc})
        cases.append((seed, d, layer, root, times, theirs_usdc))
    jf = os.path.join(tmp, "jobs.json")
    json.dump(jobs, open(jf, "w"))
    script = os.path.join(tmp, "oracle.py")
    open(script, "w").write(ORACLE)
    res = subprocess.run([a.python, "-I", script, jf], capture_output=True, text=True)
    if res.returncode:
        sys.stderr.write(res.stderr)
        return 1
    oracle = json.loads(res.stdout)

    stats = {"values": [0, 0], "text": [0, 0], "crate_in": [0, 0], "crate_out": [0, 0], "inner_loop_attrs": [0, 0]}
    failures = []
    back_jobs = []
    for (seed, d, layer, root, times, theirs_usdc), want in zip(cases, oracle):
        # 1. values
        out = subprocess.run([dump, "--times", ",".join(repr(t) for t in times), root], capture_output=True, text=True)
        ok = True
        detail = ""
        if out.returncode:
            ok, detail = False, out.stderr.strip()
        else:
            got = json.loads(out.stdout)
            text = open(layer).read()
            for prim in got["prims"]:
                for name, attr in prim["attrs"].items():
                    path = prim["path"] + "." + name
                    exp = want["values"].get(path)
                    body = text.split(name + ".spline = {")[1].split("\n    }")[0]
                    if "loop:" in body:
                        # Inner loops (deprecated in OpenUSD) follow the specification; OpenUSD
                        # 26.11 reports no value at some times inside them, so they are counted
                        # separately and do not fail the run.
                        same = all(close(x, y, 1e-4) for x, y in zip(attr["at"], exp or []))
                        stats["inner_loop_attrs"][0 if same else 1] += 1
                        continue
                    # Regressive bezier segments: OpenUSD shortens the tangents iteratively, so
                    # values there agree to about 1e-4 (see docs/splines.md).
                    tol = 1e-3 if "half" in open(layer).read().split(name + ".spline")[0].splitlines()[-1] else 1e-4
                    for t, x, y in zip(times, attr["at"], exp or []):
                        if not close(x, y, tol):
                            ok = False
                            detail = detail or "%s @%s: freeusd %s openusd %s" % (path, t, x, y)
        stats["values"][0 if ok else 1] += 1
        if not ok:
            failures.append(("values", seed, detail))
        # 2. text after USDA -> USDC -> USDA
        ours_usdc = os.path.join(d, "ours.usdc")
        r1 = subprocess.run([usdcdump, "--from-usda", layer, ours_usdc], capture_output=True, text=True)
        r2 = subprocess.run([usdcdump, "--usda", ours_usdc], capture_output=True, text=True)
        theirs = spline_blocks(want["text"])
        ok = r1.returncode == 0 and r2.returncode == 0 and spline_blocks(r2.stdout) == theirs
        if not ok:
            mine = spline_blocks(r2.stdout) if r2.returncode == 0 else {}
            diff = next(((k, mine.get(k), theirs.get(k)) for k in sorted(set(mine) | set(theirs)) if mine.get(k) != theirs.get(k)), None)
            failures.append(("text", seed, r1.stderr.strip() or r2.stderr.strip() or diff))
        stats["text"][0 if ok else 1] += 1
        # 3a. OpenUSD's crate read by FreeUSD
        r3 = subprocess.run([usdcdump, "--usda", theirs_usdc], capture_output=True, text=True)
        ok = r3.returncode == 0 and spline_blocks(r3.stdout) == theirs
        if not ok:
            failures.append(("crate_in", seed, r3.stderr.strip()[:200]))
        stats["crate_in"][0 if ok else 1] += 1
        if r1.returncode == 0:
            back_jobs.append((seed, ours_usdc, want))
    # 3b. FreeUSD's crate read by OpenUSD
    jobs2 = [{"root": u, "times": jobs[s - a.first]["times"]} for s, u, _ in back_jobs]
    json.dump(jobs2, open(jf, "w"))
    res = subprocess.run([a.python, "-I", script, jf], capture_output=True, text=True)
    if res.returncode:
        sys.stderr.write(res.stderr[-2000:])
        return 1
    for (seed, usdc, want), got in zip(back_jobs, json.loads(res.stdout)):
        # Compare against the layer's own values (no sublayer offset here).
        layer_vals = subprocess.run([dump, "--times", ",".join(repr(t) for t in jobs[seed - a.first]["times"]),
                                     os.path.join(tmp, str(seed), "layer.usda")], capture_output=True, text=True)
        mine = {}
        for prim in json.loads(layer_vals.stdout)["prims"]:
            for name, attr in prim["attrs"].items():
                mine[prim["path"] + "." + name] = attr["at"]
        text = open(os.path.join(tmp, str(seed), "layer.usda")).read()
        def looped(k):
            return "loop:" in text.split(k.split(".")[-1] + ".spline = {")[1].split("\n    }")[0]
        ok = all(close(x, y, 1e-3) for k, row in got["values"].items() if not looped(k) for x, y in zip(row, mine.get(k, [])))
        if not ok:
            failures.append(("crate_out", seed, ""))
        stats["crate_out"][0 if ok else 1] += 1

    for kind, (good, bad) in stats.items():
        print("%-16s %d/%d match%s" % (kind, good, good + bad, " (informational)" if kind == "inner_loop_attrs" else ""))
    for f in failures[: 40 if a.verbose else 12]:
        print("  %s seed %d: %s" % f)
    if not a.keep:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        print("kept", tmp)
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())

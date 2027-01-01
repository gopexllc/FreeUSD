#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Weekly parity report: one Markdown page with every parity measurement FreeUSD has.

Runs, against an existing build:
  - the C++ / C / Python test suite (ctest),
  - the roadmap status counts (docs/parity-roadmap.md, core track),
  - the legacy-vs-engine differential (freeusd_stagediff on tests/fixtures/*.usda),
  - and, when an OpenUSD oracle interpreter is given (--oracle), the black-box conformance
    scripts: crate read/write (usdc), composition fixtures and random scenes, schema registry.

OpenUSD (PyPI `usd-core`) runs only as an external program; nothing it produces is written to
the report except pass/fail counts.

The random-scene window moves every week (ISO week number * --seeds), so successive reports
cover new scenes; seeds 0..--seeds are always included as the stable baseline.

Usage:
    python3 scripts/parity_report.py [--build build] [--oracle /tmp/oracle/bin/python]
                                     [--seeds 100] [--out report.md]
Exit status is 0 when every check ran; the report itself records failures.
"""
from __future__ import annotations

import argparse
import datetime
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# A check that printed no summary line: killed, timed out or crashed.
DID_NOT_FINISH = "**INCOMPLETE: did not finish**"


def run(cmd: list[str], timeout: int = 3600, cwd: str = ROOT, preexec_fn=None) -> tuple[int, str]:
    """Exit code and output. The code is negative when the command was killed, timed out or could not start."""
    try:
        r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=timeout, preexec_fn=preexec_fn)
        return r.returncode, r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        return -1, "timed out"
    except OSError as e:
        return -1, str(e)


def last_match(pattern: str, text: str) -> str | None:
    found = re.findall(pattern, text, re.MULTILINE)
    return found[-1] if found else None


def ctest(build: str) -> tuple[str, list[str]]:
    _, out = run(["ctest", "--test-dir", build, "--output-on-failure"], timeout=3600)
    summary = last_match(r"^\d+% tests passed, \d+ tests failed out of \d+", out) or DID_NOT_FINISH
    failed = re.findall(r"^\s*\d+ - (\S+) \(", out, re.MULTILINE)
    return summary, failed


def roadmap_counts() -> dict[str, int]:
    text = open(os.path.join(ROOT, "docs", "parity-roadmap.md"), encoding="utf-8").read()
    # Core track table: rows "| Area | Item | Status |".
    counts: dict[str, int] = {}
    in_core = False
    for line in text.splitlines():
        if line.startswith("| Area | Item | Status |"):
            in_core = True
            continue
        if in_core and not line.startswith("|"):
            break
        if in_core and not line.startswith("| ---"):
            status = line.rstrip(" |").split("|")[-1].strip()
            word = re.match(r"(implemented|partial|missing|planned|resolved)", status)
            key = word.group(1) if word else "other"
            counts[key] = counts.get(key, 0) + 1
    return counts


def limit_memory() -> None:
    """Child-process setup: a runaway check fails by itself instead of exhausting the machine."""
    import resource  # not on Windows, where run() is never given this function
    resource.setrlimit(resource.RLIMIT_AS, (4 << 30, 4 << 30))


def stagediff(build: str) -> str:
    """One process per file, so a file that crashes the tool is named and cannot hide the files after it."""
    tool = os.path.join(build, "src", "freeusd_stagediff")
    files = sorted(glob.glob(os.path.join(ROOT, "tests", "fixtures", "*.usda")))
    agree, differ, unopened, unfinished = 0, [], 0, []
    for path in files:
        code, out = run([tool, path], timeout=60, preexec_fn=limit_memory if os.name == "posix" else None)
        name = os.path.basename(path)
        if code >= 0 and re.search(r"mismatches=0$", out, re.MULTILINE):
            agree += 1
        elif code >= 0 and re.search(r"mismatches=[1-9]", out):
            differ.append(name)
        elif code >= 0 and "open failed" in out:
            unopened += 1
        else:
            unfinished.append(name)
    text = f"{agree} agree, {len(differ)} differ, {unopened} not opened by both"
    if differ:
        text += "; differing: " + ", ".join(differ)
    if unfinished:
        text += f"; **INCOMPLETE: {len(unfinished)} crashed, ran out of memory or timed out**: " + ", ".join(unfinished)
    return text


def oracle_checks(build: str, oracle: str, seeds: int) -> list[tuple[str, str]]:
    rows = []
    src = os.path.join(build, "src")
    code, out = run([oracle, "-I", "scripts/usdc_openusd_conformance.py", os.path.join(src, "freeusd_usdcdump")])
    cases = re.findall(r"^\S+: read (\w+), write (\w+), usda (\w+)", out, re.MULTILINE)
    ok = sum(1 for c in cases if all(x == "OK" for x in c))
    rows.append(("USDC read/write/USDA vs OpenUSD", f"{ok}/{len(cases)} cases"
                 + (" **INCOMPLETE: killed or timed out**" if code < 0 else "" if cases else " **INCOMPLETE: nothing ran**")))
    rows.append(("USDA corpus vs OpenUSD", last_match(r"^corpus: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([oracle, "-I", "scripts/usdc_random_openusd_conformance.py", os.path.join(src, "freeusd_usdcdump"),
                  "--seeds", "200"], timeout=7200)
    rows.append(("Random USDC layers, crate 0.4.0 to 0.13.0, both directions",
                 last_match(r"^usdc random: (.*)$", out) or DID_NOT_FINISH))

    dump = os.path.join(src, "freeusd_composedump")
    _, out = run([oracle, "-I", "scripts/compose_openusd_conformance.py", dump, "--fixtures", "tests/fixtures/compose"])
    rows.append(("Composition fixtures vs OpenUSD", last_match(r"^fixtures: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([oracle, "-I", "scripts/compose_openusd_conformance.py", dump, "--seeds", str(seeds)], timeout=7200)
    rows.append((f"Random scenes, seeds 0-{seeds - 1}", last_match(r"^compose: (.*)$", out) or DID_NOT_FINISH))
    week = datetime.date.today().isocalendar()[1]
    first = week * seeds
    _, out = run([oracle, "-I", "scripts/compose_openusd_conformance.py", dump, "--seeds", str(seeds), "--first", str(first)], timeout=7200)
    rows.append((f"Random scenes, seeds {first}-{first + seeds - 1} (this week's window)",
                 last_match(r"^compose: (.*)$", out) or DID_NOT_FINISH))
    failing = re.findall(r"^seed (\d+): ", out, re.MULTILINE)
    if failing:
        rows.append(("Failing seeds this week", ", ".join(failing[:30])))

    _, out = run([oracle, "-I", "scripts/compose_openusd_conformance.py", dump, "--seeds", "60", "--instancing"], timeout=7200)
    rows.append(("Instancing scenes, seeds 0-59", last_match(r"^compose: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/collection_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Collections, seeds 0-99", last_match(r"^collections: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/clips_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Value clips, seeds 0-99", last_match(r"^clips: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/usdz_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Package paths, nested .usdz, save as .usdc", last_match(r"^usdz: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/varexpr_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Variable expressions and scenes", last_match(r"^varexpr: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/geom_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdGeom transforms and bounds", last_match(r"^geom: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/load_openusd_conformance.py", dump, "--seeds", "100",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Payload load rules and population masks", last_match(r"^load rules: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/skel_openusd_conformance.py", dump, "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdSkel skinning and blend shapes", last_match(r"^skel: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/shade_openusd_conformance.py", dump, "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdShade material binding resolution", last_match(r"^shade: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/shadenet_openusd_conformance.py", dump, "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdShade networks and coordinate systems", last_match(r"^shadenet: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/lux_openusd_conformance.py", dump, "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdLux light links and lists, UsdPhysics collision groups",
                 last_match(r"^lux: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/render_openusd_conformance.py", dump, "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("UsdRender settings specs", last_match(r"^render: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/edit_openusd_conformance.py",
                  os.path.join(os.path.dirname(dump), "freeusd_edit"), "--seeds", "200",
                  "--oracle-python", oracle], timeout=7200)
    rows.append(("Stage authoring (edit targets that write)", last_match(r"^edit: (.*)$", out) or DID_NOT_FINISH))
    _, out = run([sys.executable, "scripts/spline_openusd_conformance.py", os.path.dirname(os.path.dirname(dump)),
                  "--seeds", "200", "--python", oracle], timeout=7200)
    for kind in ("values", "text", "crate_in", "crate_out"):
        rows.append((f"Splines: {kind}", last_match(r"^%s +(.*)$" % kind, out) or DID_NOT_FINISH))

    _, out = run([oracle, "-I", "scripts/schema_openusd_conformance.py", dump])
    rows.append(("Schema registry vs OpenUSD", last_match(r"^schemas: (.*)$", out) or DID_NOT_FINISH))
    return rows


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default="build")
    ap.add_argument("--oracle", help="Python interpreter with usd-core installed (optional)")
    ap.add_argument("--seeds", type=int, default=100)
    ap.add_argument("--out", help="write the report here instead of stdout")
    args = ap.parse_args()
    build = os.path.join(ROOT, args.build) if not os.path.isabs(args.build) else args.build

    _, rev = run(["git", "rev-parse", "--short", "HEAD"])
    lines = [f"# FreeUSD parity report, {datetime.date.today().isoformat()}", "",
             f"Commit `{rev.strip()}`. Targets: AOUSD Core Specification 1.0 and OpenUSD v26.11 schemas "
             "(see docs/parity-roadmap.md).", "", "| Check | Result |", "| --- | --- |"]
    summary, failed = ctest(build)
    lines.append(f"| Test suite (ctest: C++, C ABI, Python, install) | {summary} |")
    counts = roadmap_counts()
    lines.append("| Core roadmap items | " + ", ".join(f"{v} {k}" for k, v in sorted(counts.items())) + " |")
    lines.append(f"| Legacy stage vs engine (tests/fixtures) | {stagediff(build)} |")
    if args.oracle:
        for name, result in oracle_checks(build, args.oracle, args.seeds):
            lines.append(f"| {name} | {result} |")
    else:
        lines.append("| OpenUSD black-box checks | skipped (no --oracle) |")
    if failed:
        lines += ["", "Failing tests: " + ", ".join(failed)]
    text = "\n".join(lines) + "\n"
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())

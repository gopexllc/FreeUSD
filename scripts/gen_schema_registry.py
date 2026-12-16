#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regenerate schemas/openusd-v26.11/*.usda, the schema data embedded in freeusd::compose.

Downloads the published generatedSchema.usda and schema.usda of each OpenUSD schema library at
the pinned tag into a temporary directory and runs tools/schemagen, which keeps class names,
inheritance, API schema kinds, properties, types, variability, fallback values and allowed
tokens, and drops all documentation text. The downloads are not kept.

Run from the repository root after building (needs build/src/freeusd_schemagen):
    python3 scripts/gen_schema_registry.py
Bump OPENUSD_TAG deliberately (see docs/parity-roadmap.md), together with the output folder.
"""
import os, subprocess, sys, tempfile, urllib.request

OPENUSD_TAG = 'v26.11'
BASE = f'https://raw.githubusercontent.com/PixarAnimationStudios/OpenUSD/{OPENUSD_TAG}/pxr/usd'
LIBS = ['usd', 'usdGeom', 'usdShade', 'usdLux', 'usdPhysics', 'usdVol', 'usdSkel', 'usdMedia', 'usdRender',
        'usdRi', 'usdHydra', 'usdMtlx', 'usdProc', 'usdSemantics', 'usdUI']


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
    tool = os.path.join(root, 'build', 'src', 'freeusd_schemagen')
    out = os.path.join(root, 'schemas', 'openusd-' + OPENUSD_TAG)
    os.makedirs(out, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        args = []
        for lib in LIBS:
            files = []
            for name in ('generatedSchema.usda', 'schema.usda'):
                dst = os.path.join(tmp, f'{lib}.{name}')
                urllib.request.urlretrieve(f'{BASE}/{lib}/{name}', dst)
                files.append(dst)
            args.append(f'{lib}={files[0]},{files[1]}')
        subprocess.run([tool, out] + args, check=True)
    print(f'wrote {len(LIBS)} files to {out}')


if __name__ == '__main__':
    sys.exit(main())

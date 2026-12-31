#!/usr/bin/env python3
"""Assemble an isolated touch-acceptance Electron directory from a matching SDK."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument('--web-sdk', type=Path, required=True, help='Matching installed JS SDK')
parser.add_argument('--output', type=Path, required=True, help='New, empty acceptance directory')
args = parser.parse_args()
out = args.output.resolve()
subprocess.run([sys.executable, str(root/'tools/release/demo_package.py'), '--web-sdk', str(args.web_sdk.resolve()), '--output', str(out)], check=True)
for source in (root/'verification/touch_acceptance/web').iterdir():
    if source.is_file(): shutil.copy2(source, out/source.name)
for source in (root/'verification/touch_acceptance/electron').iterdir():
    if source.is_file(): shutil.copy2(source, out/source.name)
# Diagnostic access is injected only into this copied acceptance wrapper.
wrapper = out/'axiom.mjs'
text = wrapper.read_text(encoding='utf-8')
needle = "      getTouchPolicy:()=>call('touchPolicy',{action:'read'}).value,"
assert text.count(needle)==1, 'Unexpected matching SDK wrapper'
text = text.replace(needle, "      __touchAcceptance:()=>call('__touchAcceptance').value,\n"+needle)
wrapper.write_text(text, encoding='utf-8')
collector = out/'pointer_input.mjs'
text = collector.read_text(encoding='utf-8')
needle = '      domTimestamp = rawTime;\n      sample = s;\n      last = fact;'
assert text.count(needle)==1, 'Unexpected matching pointer collector'
text = text.replace(needle, '      try { globalThis.__AXIOM_ACCEPTANCE_INPUT__?.(fact); } catch {}\n'+needle)
collector.write_text(text, encoding='utf-8')
(out/'acceptance-build.json').write_text(json.dumps({'kind':'touch-acceptance-only','runtimeDiagnostics':True},indent=2)+'\n',encoding='utf-8')
print(out)

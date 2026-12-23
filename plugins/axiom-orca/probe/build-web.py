#!/usr/bin/env python3
"""Build a local, unqualified Web SDK using the repository's locked packages."""
import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(root))
sys.path.insert(0, str(root / 'tools/skia'))
from fetch import verify_installed
from tools.semantic.cmake_consumer import consumer_cmake_arguments

p = argparse.ArgumentParser()
p.add_argument('--facts', required=True, type=Path)
p.add_argument('--skia', required=True, type=Path)
p.add_argument('--emsdk', required=True, type=Path)
p.add_argument('--build', required=True, type=Path)
args = p.parse_args()
facts = json.loads(args.facts.read_text())
if facts.get('target') != 'web-wasm32' or not facts.get('semantic', {}).get('enabled'):
    p.error('facts must resolve the locked web-wasm32 Semantic SDK')
if not (root / '.deps/nlohmann-json/LICENSE.MIT').is_file():
    p.error('run the repository core dependency setup first')
skia = args.skia.resolve(strict=True)
emsdk = args.emsdk.resolve(strict=True)
verify_installed(skia, json.loads((root / 'r1-full-skia-sdk.lock.json').read_text()),
                 'web-wasm-webgl2', root / 'tools/skia/profiles/r1-full-v1.json')
env = os.environ.copy()
env.update(facts['environment'])
env.update(EMSDK=str(emsdk), EM_CONFIG=str(emsdk / '.emscripten'))
command = ['cmake', '-S', str(root), '-B', str(args.build.resolve()), '-G', 'Ninja',
           '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF', '-DCANVAS_BUILD_POC01=OFF',
           '-DCANVAS_BUILD_SEMANTIC=ON', '-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON',
           '-DCANVAS_BUILD_RENDER=ON', '-DCANVAS_BUILD_RF01=ON',
           '-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON', '-DCANVAS_SKIA_SDK_VARIANT=release',
           f'-DCANVAS_SKIA_SDK_ROOT={skia}', f'-DCanvasSkia_DIR={skia}/lib/cmake/CanvasSkia',
           '-DAXIOM_CPU_PENDING_ERASE=ON', '-DAXIOM_BUILD_JS_SDK=ON',
           f'-DCMAKE_TOOLCHAIN_FILE={emsdk}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake',
           *consumer_cmake_arguments(Path(env['AXIOM_SEMANTIC_RUNTIME_ROOT']), Path(env['AXIOM_PROTOC']))]
subprocess.run(command, cwd=root, env=env, check=True)
subprocess.run(['cmake', '--build', str(args.build.resolve()), '--target', 'axiom_js_runtime', '--parallel', '6'],
               cwd=root, env=env, check=True)

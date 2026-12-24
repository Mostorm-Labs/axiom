"""Build a local Web SDK from the locked consumer SDKs, without packaging."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.semantic.cmake_consumer import consumer_cmake_arguments

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--facts', type=Path, required=True)
parser.add_argument('--emsdk', type=Path, required=True)
parser.add_argument('--skia', type=Path, required=True)
parser.add_argument('--build', type=Path, required=True)
args = parser.parse_args()
facts = json.loads(args.facts.read_text())
env = {**os.environ, **facts['environment']}
emsdk, skia, build = args.emsdk.resolve(strict=True), args.skia.resolve(strict=True), args.build.resolve()
node = emsdk / ('node/24.19.0_64bit/node.exe' if os.name == 'nt' else 'node/24.19.0_64bit/bin/node')
env.update({'EMSDK':str(emsdk),'EM_CONFIG':str(emsdk/'.emscripten'),'EMSDK_NODE':str(node),'EMSDK_PYTHON':sys.executable})
env['PATH'] = str(emsdk/'upstream/emscripten') + os.pathsep + env['PATH']
configure = ['cmake','-S',str(ROOT),'-B',str(build),'-G','Ninja',
    '-DCMAKE_BUILD_TYPE=Release','-DBUILD_TESTING=OFF','-DCANVAS_BUILD_POC01=OFF',
    '-DCANVAS_BUILD_SEMANTIC=ON','-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON',
    '-DCANVAS_BUILD_RENDER=ON','-DCANVAS_BUILD_RF01=ON','-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON',
    '-DCANVAS_SKIA_SDK_VARIANT=release','-DCANVAS_SKIA_SDK_ROOT='+str(skia),
    '-DCanvasSkia_DIR='+str(skia/'lib/cmake/CanvasSkia'),
    *consumer_cmake_arguments(Path(env['AXIOM_SEMANTIC_RUNTIME_ROOT']),Path(env['AXIOM_PROTOC'])),
    '-DAXIOM_CPU_PENDING_ERASE=ON',
    '-DCMAKE_TOOLCHAIN_FILE='+str(emsdk/'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'),
    '-DAXIOM_BUILD_JS_SDK=ON']
subprocess.run(configure,cwd=ROOT,env=env,check=True)
subprocess.run(['cmake','--build',str(build),'--target','axiom_js_runtime','--parallel','6'],cwd=ROOT,env=env,check=True)

"""Configure the shared G1 and SDK consumer build in one Linux checkout."""
import os
from pathlib import Path
import subprocess
import sys

from tools.semantic.cmake_consumer import consumer_cmake_arguments
from tools.semantic.contract import load_profile
from tools.semantic.toolchain import target_cmake_arguments


def configure():
    if sys.platform != "linux" or os.environ["TARGET_KEY"] != "linux-x86_64":
        raise RuntimeError("expected Linux x86_64 consumer")
    runtime = Path(os.environ["AXIOM_SEMANTIC_RUNTIME_ROOT"])
    protoc = Path(os.environ["AXIOM_PROTOC"])
    subprocess.run([
        "cmake", "-S", ".", "-B", "out/g1-hosted", "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Debug", "-DCANVAS_BUILD_POC01=OFF",
        "-DCANVAS_BUILD_SEMANTIC=ON", "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON",
        *target_cmake_arguments(load_profile(), "linux-x86_64"),
        *consumer_cmake_arguments(runtime, protoc),
    ], check=True)

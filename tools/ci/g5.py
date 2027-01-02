"""Required G5 drivers by capability. Keep the inventory independent of CMake discovery."""
import json
from pathlib import Path
import subprocess
import sys


def cases(driver, names):
    return {name: driver for name in names.split()}


# No native Linux archive in r1-full-skia-sdk.lock.json.
CPU = {
    "G5GpuRetirementContract": "axiom_gpu_retirement_contract_tests",
    "G5TileWork": "axiom_tile_work_tests",
    "G5RenderDamage": "axiom_render_damage_tests",
    "G5ObjectInteractionLayoutIdentity": "axiom_object_interaction_continuity_r2_tests",
    "G5GeometryChunkLocality": "canvas_g5_geometry_chunk_locality",
    **cases("axiom_shared_scene_tests",
            "G5SharedScenePayload G5SharedSceneSnapshot G5SharedSceneIndex G5SharedSceneReaders"),
    **cases("axiom_ur2c_mask_scene_tests",
            "G5UR2CMaskOnlyScene G5UR2CMixedMaskScene G5UR2CAtomicRecovery G5MixedIndependentInkInsert"),
}

# An explicit allowlist avoids selecting full pixel or benchmark modes from
# the same binaries. Keep the original, strict CTests runnable on demand.
SKIA_CORE = {
    "G5IncrementalEraseDamage": "axiom_incremental_erase_damage_tests",
    "G5CpuContourReuse": "axiom_cpu_contour_reuse_tests",
    "G5PreparedBodyIndexCore": "axiom_prepared_body_index_tests",
    "G5RenderMemoryBudget": "axiom_render_memory_budget_tests",
    "G5TemporaryRetirementSafetyRaster": "axiom_temporary_retirement_safety_tests",
    "G5MaskPrimitiveSharing_lifetime": "axiom_mask_primitive_sharing_tests",
    **cases("axiom_navigation_mask_reuse_tests",
            "G5NavigationMaskReuse_filled-core G5NavigationMaskRepair_repair-interleaved-core "
            "G5NavigationMaskRepair_repair-reaper G5NavigationMaskRepair_repair-adoption"),
}

HEADLESS = {
    **CPU,
    **SKIA_CORE,
    "G5CpuLocalExactCornerContact": "axiom_cpu_local_exact_numeric_tests",
    "G5CpuLocalExactIdentity": "axiom_cpu_local_exact_protocol_tests",
}

APPLE = {
    **SKIA_CORE,
    "SDKAppleHost": "axiom_apple_host_tests",
    "NearHubAppleQualification": "axiom_nearhub_apple_qualification",
    "G5TemporaryRetirementSafety": "axiom_temporary_retirement_safety_tests",
    "G5CanonicalLatencyBodyCore": "axiom_canonical_latency_body_material_tests",
    **cases("axiom_postworker_render_reuse_tests",
            "G5PostworkerRenderReuse-warm-core G5PostworkerRenderReuse-leases-core"),
}


def configure(platform):
    """Keep qualification flags and objects out of the install/package build."""
    from tools.release.build_native_sdk import TARGETS, resolve_skia
    from tools.semantic.cmake_consumer import consumer_cmake_arguments

    if platform != sys.platform or platform not in ("win32", "darwin"):
        raise ValueError("G5 Skia platform mismatch")
    apple = platform == "darwin"
    semantic, target = TARGETS["macos-arm64" if apple else "windows-x64"]
    facts = json.loads(Path("out/ci-facts.json").read_bytes())
    if facts["target"] != semantic:
        raise ValueError("G5 Semantic target mismatch")
    env = facts["environment"]
    skia = resolve_skia(target, offline=not apple)
    directory = Path("out/g5-metal" if apple else "out/g5-headless")
    options = [
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0", "-DAXIOM_BUILD_NATIVE_SDK=ON", "-DAXIOM_ENABLE_NEARHUB_IMPORT=ON",
    ] if apple else ["-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded", "-DAXIOM_CPU_PENDING_ERASE=ON"]
    subprocess.run([
        "cmake", "-S", ".", "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_PROJECT_INCLUDE=" + Path("tools/ci/render_checks.cmake").resolve().as_posix(),
        "-DBUILD_TESTING=ON", "-DCANVAS_BUILD_RENDER=ON", "-DCANVAS_RENDER_BUILD_TESTS=ON",
        "-DAXIOM_BUILD_RUNTIME_QUALIFICATION=ON", "-DAXIOM_RENDER_BUILD_MASK_SHARING_TESTS=ON",
        "-DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON", "-DCANVAS_RENDER_ENABLE_SKIA_HEADLESS=ON",
        "-DCANVAS_SKIA_SDK_VARIANT=release", "-DCANVAS_SKIA_SDK_ROOT=" + skia.as_posix(),
        *consumer_cmake_arguments(Path(env["AXIOM_SEMANTIC_RUNTIME_ROOT"]), Path(env["AXIOM_PROTOC"])),
        *options,
    ], check=True)
    return directory

#!/usr/bin/env python3
"""Keep the isolated POC-03 workflow a source-free Skia SDK consumer."""

from pathlib import Path
import re


ROOT = Path(__file__).resolve().parents[4]
WORKFLOW = ROOT / ".github/workflows/poc03.yml"
FORBIDDEN = {
    r"bootstrap_deps\.py[^\n]*--skia": "Skia source bootstrap",
    r"sync-skia": "Skia dependency sync",
    r"\.deps/skia/out": "Skia source output cache",
    r"actions/cache": "worktree-crossing hidden cache",
    r"tools/build_skia\.py": "legacy Skia builder",
    r"tools/skia/build\.py": "SDK producer builder",
    r"(?:verification/)?pocs/shared_engine": "POC-01 implementation coupling",
}


def main() -> int:
    text = WORKFLOW.read_text(encoding="utf-8")
    # The archived workflow is dispatch-only and has no automatic path filters.
    trigger = text.split("concurrency:", 1)[0]
    if "  workflow_dispatch:" not in trigger or re.search(r"^  (pull_request|push|schedule):", trigger, re.M):
        raise RuntimeError("POC-03 must remain manual-only")
    violations = [
        label for pattern, label in FORBIDDEN.items() if re.search(pattern, text)
    ]
    if violations:
        raise RuntimeError("POC-03 CI violation: " + ", ".join(violations))
    for required in (
        "host-core:",
        "web:",
        "windows:",
        "android:",
        "cross-platform-acceptance:",
        "web-wasm-webgl2",
        "windows-x64-d3d12",
        "android-arm64-v8a-gles3",
        "android-x86_64-gles3",
        "verification/pocs/large_scene/tools/check_ci.py",
        "verification/pocs/large_scene/platform/web",
        "verification/pocs/large_scene/platform/android",
        "cmake --preset poc03-host-debug",
        "cmake --preset poc03-web-release",
        "cmake --preset poc03-windows-release",
        "canvas_poc03_integrated_benchmark",
        "tools/skia/profiles/r1-full-v1.json",
        "r1-full-skia-sdk.lock.json",
        "--variant release",
    ):
        if required not in text:
            raise RuntimeError(f"POC-03 workflow is missing {required}")
    if '"skia-sdk.lock.json"' in text:
        raise RuntimeError(
            "POC-03 workflow must not track the historical POC-01 SDK lock"
        )
    print("POC-03 workflow is isolated and consumes the R1 Full release Skia SDK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

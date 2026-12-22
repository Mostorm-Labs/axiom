#!/usr/bin/env python3
"""Validate repository-local Markdown links, fences, and POC-01 terminology."""

from __future__ import annotations

import os
from pathlib import Path
import re
import sys
from urllib.parse import unquote, urlsplit


ROOT = Path(__file__).resolve().parents[1]
LINK = re.compile(r"(?<!!)\[[^\]]*\]\(([^)]+)\)")


def local_link_path(raw: str) -> str | None:
    """Return the filesystem part of a local link, keeping URL escapes intact."""
    parts = urlsplit(raw)
    if parts.scheme or parts.netloc or not parts.path:
        return None
    return parts.path


def source_markdown():
    for base, directories, names in os.walk(ROOT):
        # Local SDK installs and restored historical checkouts live under out/.
        directories[:] = [name for name in directories if name not in {".git", ".deps", "node_modules"}
                          and not (Path(base) == ROOT and name == "out")]
        # Prepared RN apps contain third-party Pods and SDK packages with their own docs.
        if Path(base).is_relative_to(ROOT / "demos/react-native/hosts"):
            directories[:] = [name for name in directories if name not in {"Pods", "vendor"}
                              and not name.startswith(".assemble-")]
        for name in names:
            if name.endswith(".md"):
                yield Path(base) / name


def source_target(path: Path, target: str) -> Path:
    resolved = (path.parent / unquote(target)).resolve()
    # The standalone README is installed at the ZIP root alongside sdk/android.
    if path == ROOT / "sdk/native/standalone-sdk.md" and target == "android/README.md":
        return ROOT / "sdk/android/README.md"
    # Preserve the frozen report. Its two links identify the original POC tree.
    if (path == ROOT / "docs/evidence/poc05/consolidated-validation-20260820.md"
            and resolved.is_relative_to(ROOT / "pocs")):
        return ROOT / "verification" / resolved.relative_to(ROOT)
    return resolved


def main() -> int:
    failures: list[str] = []
    markdown = sorted(source_markdown())
    for path in markdown:
        text = path.read_text(encoding="utf-8")
        if text.count("```") % 2:
            failures.append(f"{path.relative_to(ROOT)}: unbalanced code fence")
        prose = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
        for match in LINK.finditer(prose):
            raw = match.group(1).strip()
            if raw.startswith("<") and raw.endswith(">"):
                raw = raw[1:-1]
            target = local_link_path(raw)
            if target is None:
                continue
            resolved = source_target(path, target)
            if not resolved.exists():
                failures.append(
                    f"{path.relative_to(ROOT)}: missing local link {target}"
                )

    required = (
        "Visual Document Runtime",
        "SceneCompiler",
        "Skia Ganesh",
        "WebGL2",
        "D3D12",
        "Ganesh/Metal",
        "Native `CanvasView` + JNI",
        "47826449b895ac4f4a57b4f386379775",
    )
    combined = "\n".join(path.read_text(encoding="utf-8") for path in markdown)
    for term in required:
        if term not in combined:
            failures.append(f"missing required documentation term: {term}")
    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1
    print(f"validated {len(markdown)} Markdown files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

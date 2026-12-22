"""Validate checked-in skill and plugin metadata without privileged tooling."""
import json
import sys
from pathlib import Path


def validate(kind):
    if kind == "skill":
        root = Path("skills")
        if root.exists():
            for child in root.iterdir():
                if child.is_dir() and not (child / "SKILL.md").is_file():
                    raise ValueError(f"missing SKILL.md: {child}")
    elif kind == "plugin":
        root = Path("plugins")
        if root.exists():
            for child in root.iterdir():
                if child.is_dir():
                    manifest = child / "orca-plugin.json"
                    if not manifest.is_file():
                        raise ValueError(f"missing orca-plugin.json: {child}")
                    if not isinstance(json.loads(manifest.read_text()), dict):
                        raise ValueError(f"invalid plugin metadata: {manifest}")
    else:
        raise ValueError(kind)


if __name__ == "__main__":
    validate(sys.argv[1])

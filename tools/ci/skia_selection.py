import json
import os
import subprocess

from tools.ci.classify import changed_paths
from tools.skia.classify_r1_changes import classify


def lock_at(revision):
    try:
        return json.loads(subprocess.check_output(['git', 'show', f'{revision}:deps.lock.json']))
    except (subprocess.SubprocessError, ValueError):
        return None


def selection(paths, before, after):
    result = classify(paths, lock_before=before, lock_after=after)
    # Producer precedence must not hide a changed consumer lock or downloader.
    if result["mode"] in ("full", "platform") and any(
            path in ("r1-full-skia-sdk.lock.json", "tools/skia/fetch.py") for path in paths):
        result["mode"] = "both"
    result["desktop"] = "r1-full-skia-sdk.lock.json" in paths
    return result


if __name__ == '__main__':
    base, head = os.environ['BASE_SHA'], os.environ['HEAD_SHA']
    paths = changed_paths(base, head)
    if not paths:
        raise SystemExit('Empty or unavailable PR diff')
    print(json.dumps(selection(paths, lock_at(base), lock_at(head)), separators=(',', ':')))

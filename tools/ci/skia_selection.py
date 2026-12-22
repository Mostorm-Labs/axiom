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


if __name__ == '__main__':
    base, head = os.environ['BASE_SHA'], os.environ['HEAD_SHA']
    paths = changed_paths(base, head)
    if not paths:
        raise SystemExit('Empty or unavailable PR diff')
    print(json.dumps(classify(paths, lock_before=lock_at(base), lock_after=lock_at(head)), separators=(',', ':')))

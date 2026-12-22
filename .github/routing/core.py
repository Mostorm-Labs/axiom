"""Prime a disposable CI checkout with complete archives of the three locked core inputs.

The normal resolver validates the revision markers before using the downloads.
Avoid shallow clone plus lazy blob fetches on unreliable HTTPS links.
"""
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tools'))
import bootstrap_deps


def stage():
    lock = json.loads((ROOT/'deps.lock.json').read_text())['dependencies']
    for key, directory in (('googletest','googletest'), ('nlohmann_json','nlohmann-json'), ('xxhash','xxhash')):
        item = lock[key]
        bootstrap_deps.github_codeload_archive(directory, item['url'], item['commit'])


if __name__ == '__main__':
    stage()

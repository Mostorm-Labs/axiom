"""Archive the current decision in the Actions job log and run summary."""
import json
import os
from pathlib import Path

root = Path("out/g0-15")


def read(path):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return {"status": "MISSING_OR_INVALID"}


report = {key: read(root / "records/repeat-1" / f"{key}.json")
          for key in "schema protocol semantic web windows android ios ipados".split()}
report["decision"] = read(root / "platform-release-decision-1.json")
body = json.dumps(report, indent=2)
print(body)
if os.getenv("GITHUB_STEP_SUMMARY"):
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as summary:
        print("### G0 logical release evidence\n```json", body, "```", sep="\n", file=summary)

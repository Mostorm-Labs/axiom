"""Read the frozen audit index or run the self-contained G5 guard subset."""
import argparse
import csv
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
G5 = ("g5_canonical_latency_guard.test.mjs", "g5_canonical_prepared_body.test.mjs")


def inventory():
    with Path(__file__).with_name("legacy-inventory.tsv").open(encoding="utf-8") as stream:
        rows = list(csv.DictReader(stream, delimiter="\t"))
    paths = {row["审计路径"]: row for row in rows}
    if len(rows) != 269 or len(paths) != 269 or any(
            not row["处置依据"] or not row["运行或定位方式"] for row in rows):
        raise ValueError("incomplete audit index")
    prefix = "verification/tests/g5_"
    keep = paths[prefix + "crossframe_history_pose.test.mjs"]
    removed = paths[prefix + "long_query_preparation_pose.test.mjs"]
    if keep["当前对象"] != removed["当前对象"] or not removed["处置依据"].startswith("删除"):
        raise ValueError("unproven duplicate")
    print("269 historical entries, one identical copy retired")


def g5():
    for name in G5:
        output = subprocess.check_output(
            ["node", "--test", "--test-reporter=tap", "verification/tests/" + name],
            cwd=ROOT, text=True)
        print(output)
        if not re.search(r"^# pass [1-9]\d*$", output, re.M) or re.search(
                r"^# (?:skipped|todo|cancelled) [1-9]", output, re.M):
            raise ValueError("empty or skipped historical guard: " + name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", choices=["inventory", "g5"])
    args = parser.parse_args()
    inventory()
    if args.profile == "g5":
        g5()

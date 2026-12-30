"""Read-only evidence for 659/v2.12.1. Never grants publication authority."""
from datetime import datetime, timezone
import json
import re
import sys

from tools.release import mosapi

TAG = "v2.12.1"
QUERY = "updates?publicationState=preview&filters[products][id][$eq]=659"
POPULATE = "&populate[otaFiles][populate]=*&populate[products]=*"


def require(condition):
    if not condition:
        raise ValueError("Incomplete CMS evidence")


def scan(exact):
    query = QUERY + ("&filters[version][$eq]=" + TAG if exact else "")
    seen = {}
    total = None
    for page in range(1, 101):
        response = mosapi.request(query + f"&sort=id:asc&pagination[page]={page}&pagination[pageSize]=25")
        meta = response["meta"]["pagination"]
        rows = response["data"]
        if total is None:
            total = meta["total"]
        require(type(total) is int and 0 <= total <= 2500)
        pages = (total + 24) // 25
        require(meta["total"] == total and meta["page"] == page and meta["pageSize"] == 25
                and meta["pageCount"] == pages and isinstance(rows, list)
                and len(rows) == min(25, total - len(seen)))
        for row in rows:
            key = mosapi.positive(row["id"])
            version = row["attributes"]["version"]
            require(key > max(seen, default=0) and isinstance(version, str) and version)
            require(not exact or version == TAG)
            seen[key] = version
        if len(seen) == total:
            return seen
    raise ValueError("Incomplete pagination")


def detail(key, version):
    row = mosapi.request(f"updates/{mosapi.positive(key)}?publicationState=preview" + POPULATE)["data"]
    attrs = row["attributes"]
    require(row["id"] == key and attrs["version"] == version
            and 659 in [p["id"] for p in attrs["products"]["data"]])
    files = attrs["otaFiles"]
    require(isinstance(files, list))
    bindings = {}
    for entry in files:
        name = entry["type"]
        require(name in mosapi.FILES and name not in bindings)
        require(re.fullmatch("[0-9a-f]{32}", entry["md5"]))
        bindings[name] = (mosapi.positive(entry["file"]["data"]["id"]), entry["md5"])
    require(len({key for key, _ in bindings.values()}) == len(files))
    require(set(bindings) == set(mosapi.FILES))
    require(attrs["slug"] == "axiom-sdk-" + version)
    published = attrs["publishedAt"]
    require(published is None or isinstance(published, str) and published)
    return published is None, bindings


def inspect(report):
    matches = scan(True)
    report["matches"] = len(matches)
    history = scan(False)
    require(matches == {k: v for k, v in history.items() if v == TAG})
    # Capture relationships in memory only. Re-read both lists and every
    # binding to detect movement across pages, edits and media reuse.
    prior, = [k for k, v in history.items() if v == "v2.10.12"]
    facts = {key: detail(key, version) for key, version in history.items()}
    report.update(drafts=sum(facts[k][0] for k in matches),
                  published=sum(not facts[k][0] for k in matches),
                  attachments=sum(len(facts[k][1]) for k in matches),
                  historical=len(history) - len(matches),
                  visible_drafts=sum(draft for draft, _ in facts.values()))
    ids = [media for _, bindings in facts.values() for media, _ in bindings.values()]
    require(len(ids) == len(set(ids)))
    require(scan(False) == history)
    require(all(detail(k, v) == facts[k] for k, v in history.items()))
    require(scan(True) == matches)
    report["preview"] = "visible-with-history"


def classify(report):
    # An absent capability is never inferred from the update collection.
    # No CLI flag, workflow input or environment value supplies these facts.
    counts = [report.get(key) for key in ("matches", "folder562", "inflight")]
    if any(type(n) is int and n > 0 for n in counts):
        return "conflict", 1
    if (report.get("preview") == "visible-with-history" and report.get("draft_scope") == "complete"
            and all(type(n) is int and n == 0 for n in counts)):
        return "clear", 0
    return "unresolved", 2


def main():
    report = dict(product=659, version=TAG, preview="unknown", matches=None,
                  draft_scope="unconfirmed", folder562="unknown", inflight="unknown")
    try:
        require(len(sys.argv) == 1)
        inspect(report)
    except Exception:
        report["preview"] = "incomplete"
    report["utc"] = datetime.now(timezone.utc).isoformat()
    report["result"], code = classify(report)
    print(json.dumps(report, sort_keys=True))
    return code


if __name__ == "__main__":
    sys.exit(main())

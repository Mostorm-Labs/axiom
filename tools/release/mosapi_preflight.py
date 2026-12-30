"""Read-only evidence for 659/v2.12.1. Never grants publication authority."""
from datetime import datetime, timezone
import json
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
    ids = [mosapi.positive(f["file"]["data"]["id"]) for f in files]
    require(len(set(ids)) == len(files))
    if version != TAG:
        require(sorted(f["type"] for f in files) == sorted(mosapi.FILES))
    published = attrs["publishedAt"]
    require(published is None or isinstance(published, str) and published)
    return published is None, len(ids)


def inspect(report):
    matches = scan(True)
    report["matches"] = len(matches)
    history = scan(False)
    require(matches == {k: v for k, v in history.items() if v == TAG})
    facts = [detail(key, TAG) for key in matches]
    report.update(drafts=sum(draft for draft, _ in facts),
                  published=sum(not draft for draft, _ in facts),
                  attachments=sum(count for _, count in facts))
    # A known delivery tests visibility, not completeness of the token's scope.
    prior, = [k for k, v in history.items() if v == "v2.10.12"]
    detail(prior, "v2.10.12")
    require(scan(True) == matches)
    report["preview"] = "visible-with-history"


def main():
    report = dict(product=659, version=TAG, preview="unknown", matches=None,
                  draft_scope="unconfirmed", folder562="unknown", inflight="unknown")
    try:
        require(len(sys.argv) == 1)
        inspect(report)
    except Exception:
        report["preview"] = "incomplete"
    report["utc"] = datetime.now(timezone.utc).isoformat()
    report["result"] = "conflict" if report["matches"] else "unresolved"
    print(json.dumps(report, sort_keys=True))
    return 1 if report["matches"] else 2


if __name__ == "__main__":
    sys.exit(main())

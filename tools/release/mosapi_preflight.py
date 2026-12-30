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


def scan(exact=None):
    query = QUERY + ("&filters[version][$eq]=" + exact if exact else "")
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
            require(not exact or version == exact)
            seen[key] = (version, row["attributes"].get("publishedAt", False))
        if len(seen) == total:
            return seen
    raise ValueError("Incomplete pagination")


def detail(key, expected, target):
    row = mosapi.request(f"updates/{mosapi.positive(key)}?publicationState=preview" + POPULATE)["data"]
    attrs = row["attributes"]
    require(row["id"] == key and (attrs["version"], attrs["publishedAt"]) == expected
            and 659 in [p["id"] for p in attrs["products"]["data"]])
    if not target:
        return ()
    bindings = []
    for item in attrs["otaFiles"]:
        bindings.append((item["type"], mosapi.positive(item["file"]["data"]["id"]), item["md5"]))
    return sorted(bindings)


def inspect(report):
    report["missing"] = "exact-preview"
    matches = scan(TAG)
    report["matches"] = len(matches)
    report["missing"] = "product-pagination"
    history = scan()
    found = {k: v for k, v in history.items() if v[0] == TAG}
    report["matches"] = len(matches.keys() | found.keys())
    require(matches == found)
    report["drafts"] = sum(stamp is None for _, stamp in matches.values())
    report["published"] = sum(isinstance(stamp, str) and bool(stamp) for _, stamp in matches.values())
    report["missing"] = "target-media"
    links = {k: detail(k, v, True) for k, v in matches.items()}
    report.update(attachments=sum(map(len, links.values())), historical=len(history)-len(matches))
    if matches:
        require(all(detail(k, matches[k], True) == links[k] for k in links))
        report["missing"] = None
        return

    # Exercise both query shapes with a real draft and published product row.
    # Nothing about their slug, file count or delivery layout is required.
    for draft in (True, False):
        report["missing"] = "draft-visibility" if draft else "published-visibility"
        for key, (version, stamp) in history.items():
            if not re.fullmatch(r"v?[0-9]+(?:[.][0-9]+){2,3}(?:-[A-Za-z0-9.-]+)?", version):
                continue
            if draft and stamp is not None:
                continue
            if not draft and not (isinstance(stamp, str) and stamp):
                continue
            if not draft:
                require(datetime.fromisoformat(stamp).tzinfo is not None)
            require(scan(version) == {k: v for k, v in history.items() if v[0] == version})
            detail(key, history[key], False)
            break
        else:
            return
    report["missing"] = "snapshot-drift"
    require(scan() == history and scan(TAG) == matches)
    report["missing"] = None


def main():
    report = dict(product=659, version=TAG, matches=None, folder562="not-audited",
                  backend_queue="not-audited", missing="arguments")
    try:
        require(len(sys.argv) == 1)
        inspect(report)
    except Exception:
        # Preserve the stage, never log the response or exception.
        report["missing"] = report["missing"] or "invalid-response"
    report["utc"] = datetime.now(timezone.utc).isoformat()
    if report["matches"]:
        result, code = "conflict", 1
    elif report["missing"] is None and report["matches"] == 0:
        result, code = "visible-version-free", 0
    else:
        result, code = "unresolved", 2
    print(json.dumps(dict(report, result=result), sort_keys=True))
    return code


if __name__ == "__main__":
    sys.exit(main())

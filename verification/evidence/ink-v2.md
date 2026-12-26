# Ink v2 measured evidence

The [original directory](https://github.com/Mostorm-Labs/axiom/tree/db121ecb52f8c44c51be55f9fcb9dbe4c825cd45/verification/evidence/ink-v2)
contains 78 files (3,359,335 bytes), including the original manifests. The
[index](ink-v2.sha256-size) lists SHA-256, byte count and repository path.
Append each path to [the pinned revision](https://github.com/Mostorm-Labs/axiom/blob/db121ecb52f8c44c51be55f9fcb9dbe4c825cd45/)
for a permanent file link. These measurements are historical records.
Current tests do not fetch them.

Run from the repository root with the pinned commit available locally.
A shallow checkout may need to fetch that revision first.

```sh
set -e
rev=db121ecb52f8c44c51be55f9fcb9dbe4c825cd45
dst=$(mktemp -d)
git archive "$rev" verification/evidence/ink-v2 | tar -xf - -C "$dst"
python3 - "$dst" <<'PY'
import hashlib, sys
from pathlib import Path
root = Path(sys.argv[1])
rows = Path("verification/evidence/ink-v2.sha256-size").read_text().splitlines()
files = sorted(p for p in root.rglob("*") if p.is_file())
actual = [f"{hashlib.sha256(p.read_bytes()).hexdigest()} {p.stat().st_size} {p.relative_to(root).as_posix()}" for p in files]
if len(rows) != 78 or actual != rows:
    raise SystemExit("archive verification failed")
print("Verified 78 files in", root)
PY
```

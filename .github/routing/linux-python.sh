#!/usr/bin/env bash
# A pinned prebuilt Python for the trusted Linux worker, isolated per job.
set -euo pipefail
export PATH=/usr/local/bin:/usr/bin:/bin
test "$RUNNER_NAME/$RUNNER_OS/$RUNNER_ARCH" = linux-amd64-ci-01/Linux/X64
sandbox="$RUNNER_TEMP/axiom-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT-$GITHUB_JOB"
mkdir -p "$sandbox/python-dist"
archive="$sandbox/python.tar.gz"
curl --fail --location --retry 4 --retry-all-errors --connect-timeout 20 --max-time 240 \
  'https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.12.16%2B20261215-x86_64-unknown-linux-gnu-install_only.tar.gz' \
  --output "$archive"
printf '%s  %s\n' bcf13b51a5db1de95ae4e72498c0d46f14dd79a7fee55b58cb7f4166687b9093 "$archive" | sha256sum --check --status
tar -xzf "$archive" -C "$sandbox/python-dist"
"$sandbox/python-dist/python/bin/python3" --version
printf '%s\n' "$sandbox/python-dist/python/bin" >> "$GITHUB_PATH"

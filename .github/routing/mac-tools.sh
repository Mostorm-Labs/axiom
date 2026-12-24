# Source from an isolated checkout. Do not reuse a logged-in user's caches or profiles.
set -euo pipefail
python_bin=/Library/Frameworks/Python.framework/Versions/3.12/bin
if [[ "${RUNNER_ENVIRONMENT:-}" == github-hosted && "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@* ]]; then
  test "$RUNNER_OS/$RUNNER_ARCH" = macOS/ARM64
  python_bin="${pythonLocation:?}/bin"
else
  test "$RUNNER_NAME/$RUNNER_OS/$RUNNER_ARCH" = mac-ci-arm64-02/macOS/ARM64
fi
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
root=$(mktemp -d "$RUNNER_TEMP/axiom.XXXXXXXX")
mkdir "$root/home" "$root/tmp"
# Stage only the archive named by the lock. bootstrap_deps verifies its SHA256
# before extraction and replaces a missing or corrupt seed from upstream.
node_archive=$(python3 -c 'import json; n=json.load(open("deps.lock.json"))["dependencies"]["node"]; print("node-v"+n["version"]+"-darwin-arm64."+n["archives"]["darwin-arm64"]["extension"])')
seed="$HOME/Library/Caches/axiom-ci-public-v1/$node_archive"
if [[ -f "$seed" && ! -L "$seed" ]]; then
  mkdir -p .deps/downloads
  cp "$seed" ".deps/downloads/$node_archive"
fi
export HOME="$root/home" TMPDIR="$root/tmp" SSL_CERT_FILE=/etc/ssl/cert.pem
export PATH="$python_bin:/usr/bin:/bin:/usr/sbin:/sbin"
export GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export NPM_CONFIG_USERCONFIG=/dev/null NPM_CONFIG_CACHE="$root/npm" AXIOM_SDK_STORE="$root/store"
python3 -m venv "$root/v"
export PATH="$root/v/bin:$PWD/.deps/node/bin:$PATH"
python tools/bootstrap_deps.py --node
node --version
if [[ "${ROLE:-}" != g0 && "${ROLE:-}" != *-test ]]; then
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
fi

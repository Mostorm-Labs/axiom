# Source from an isolated checkout. Do not reuse a logged-in user's caches or profiles.
set -euo pipefail
bootstrap_python=(python3)
python_bin=/Library/Frameworks/Python.framework/Versions/3.12/bin
if [[ "${RUNNER_ENVIRONMENT:-}" == github-hosted && "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/*-release.yml@* ]]; then
  test "$RUNNER_OS/$RUNNER_ARCH" = macOS/ARM64
  python_bin="${pythonLocation:?}/bin"
else
  bash "${BASH_SOURCE[0]%/*}/mac-identity.sh"
  if [[ -n "${AXIOM_MAIN_PYTHON:-}" || "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/main-local-mac.yml@refs/heads/main ]]; then
    # The verified main step supplies an absolute executable, including for
    # Homebrew installations whose bin directory lacks an unversioned python3.
    bootstrap_python=("${AXIOM_MAIN_PYTHON:?Missing main Mac Python preflight}" -I -B)
    python_bin="${AXIOM_MAIN_PYTHON%/*}"
    unset PYTHONHOME PYTHONPATH
    export PYTHONNOUSERSITE=1
  fi
fi
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
if [[ "${GITHUB_EVENT_NAME:-}" == push || "${GITHUB_JOB:-}" == native || "${GITHUB_JOB:-}" == validation ]]; then
  root="$RUNNER_TEMP/axiom-tools-$GITHUB_RUN_ID"
  mkdir -m 700 "$root"
else
  root=$(mktemp -d "$RUNNER_TEMP/axiom.XXXXXXXX")
  if [[ "${GITHUB_JOB:-}" == verify ]]; then
    trap 'rm -rf -- "$root"' EXIT
  fi
fi
mkdir "$root/home" "$root/tmp"
if [[ "$RUNNER_ENVIRONMENT" == self-hosted && "${GITHUB_JOB:-}" == native ]]; then
  # Use the same Apple tool and SDK checks as the sandbox. Native packaging
  # keeps the original toolchain paths for CMake and the receipt verifier.
  mkdir "$root/bin"
  guard=$(cd "${BASH_SOURCE[0]%/*}" && pwd)
  PYTHON_BIN="${AXIOM_MAIN_PYTHON:?}"
  source "$guard/apple-tools.sh"
  export DEVELOPER_DIR="$developer"
fi
# Stage only the archive named by the lock. bootstrap_deps verifies its SHA256
# before extraction and replaces a missing or corrupt seed from upstream.
node_archive=$("${bootstrap_python[@]}" -c 'import json; n=json.load(open("deps.lock.json"))["dependencies"]["node"]; print("node-v"+n["version"]+"-darwin-arm64."+n["archives"]["darwin-arm64"]["extension"])')
seed="$HOME/Library/Caches/axiom-ci-public-v1/$node_archive"
if [[ -f "$seed" && ! -L "$seed" ]]; then
  mkdir -p .deps/downloads
  cp "$seed" ".deps/downloads/$node_archive"
fi
export HOME="$root/home" TMPDIR="$root/tmp" SSL_CERT_FILE=/etc/ssl/cert.pem
export PATH="$python_bin:/usr/bin:/bin:/usr/sbin:/sbin"
export GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export NPM_CONFIG_USERCONFIG=/dev/null NPM_CONFIG_CACHE="$root/npm" AXIOM_SDK_STORE="$root/store"
"${bootstrap_python[@]}" -m venv "$root/v"
export PATH="$root/v/bin:$PWD/.deps/node/bin:$PATH"
python tools/bootstrap_deps.py --node
node --version
if [[ "${ROLE:-}" != g0 && "${ROLE:-}" != *-test ]]; then
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
fi

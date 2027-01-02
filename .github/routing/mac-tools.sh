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
# mac-identity.sh checked the assignment before isolating HOME.
node_args=(tools/bootstrap_deps.py --node)
public_cache="$HOME/Library/Caches/axiom-ci-public-v1"
if [[ "$RUNNER_ENVIRONMENT/${RUNNER_NAME:-}" == self-hosted/mac-ci-arm64-03-Gin ]]; then
  # A frozen product may only understand --node. Keep the installer with
  # this admitted controller and resolve the product lock in the current tree.
  node_args=(-I -B "${BASH_SOURCE[0]%/*}/../../tools/ci/mac_node.py" --install "$public_cache")
else
  node_archive=$("${bootstrap_python[@]}" -c 'import json; n=json.load(open("deps.lock.json"))["dependencies"]["node"]; print("node-v"+n["version"]+"-darwin-arm64."+n["archives"]["darwin-arm64"]["extension"])')
  seed="$public_cache/$node_archive"
  if [[ -f "$seed" && ! -L "$seed" ]]; then
    mkdir -p .deps/downloads
    cp "$seed" ".deps/downloads/$node_archive"
  fi
fi
export HOME="$root/home" TMPDIR="$root/tmp" SSL_CERT_FILE=/etc/ssl/cert.pem
export PATH="$python_bin:/usr/bin:/bin:/usr/sbin:/sbin"
export GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export NPM_CONFIG_USERCONFIG=/dev/null NPM_CONFIG_CACHE="$root/npm" AXIOM_SDK_STORE="$root/store"
"${bootstrap_python[@]}" -m venv "$root/v"
"$root/v/bin/python" "${node_args[@]}"
export PATH="$root/v/bin:$PWD/.deps/node/bin:$PATH"
node --version
if [[ "${ROLE:-}" != g0 && "${ROLE:-}" != *-test ]]; then
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
fi

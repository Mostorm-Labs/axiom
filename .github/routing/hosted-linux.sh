# Source only in hosted release jobs. Isolate build tools from the runner profile.
set -euo pipefail
test "$RUNNER_ENVIRONMENT/$RUNNER_OS/$RUNNER_ARCH" = github-hosted/Linux/X64
test "$GITHUB_EVENT_NAME/$GITHUB_RUN_ATTEMPT" = push/1
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
root="$RUNNER_TEMP/axiom-tools-$GITHUB_RUN_ID"
mkdir -m 700 "$root"
mkdir "$root/home" "$root/tmp"
export HOME="$root/home" TMPDIR="$root/tmp" SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt
export GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export NPM_CONFIG_USERCONFIG=/dev/null NPM_CONFIG_CACHE="$root/npm" AXIOM_SDK_STORE="$root/store"
"${pythonLocation:?}/bin/python3" -m venv "$root/v"
export PATH="$root/v/bin:$PWD/.deps/node/bin:/usr/bin:/bin"
python tools/bootstrap_deps.py --node
node --version
if [[ "${ROLE:-}" != g0 ]]; then
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
fi

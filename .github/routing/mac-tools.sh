# Source from an isolated checkout. Do not reuse a logged-in user's caches or profiles.
set -euo pipefail
test "$RUNNER_NAME/$RUNNER_OS/$RUNNER_ARCH" = mac-ci-arm64-02/macOS/ARM64
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
root=$(mktemp -d "$RUNNER_TEMP/axiom.XXXXXXXX")
mkdir "$root/home" "$root/tmp"
export HOME="$root/home" TMPDIR="$root/tmp" SSL_CERT_FILE=/etc/ssl/cert.pem
export PATH="/Library/Frameworks/Python.framework/Versions/3.12/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0
export NPM_CONFIG_USERCONFIG=/dev/null NPM_CONFIG_CACHE="$root/npm" AXIOM_SDK_STORE="$root/store"
python3 -m venv "$root/v"
export PATH="$root/v/bin:$PWD/.deps/node/bin:$PATH"
python tools/bootstrap_deps.py --node
node --version
for attempt in 1 2 3 4; do
  if python -m pip --isolated --disable-pip-version-check install --timeout 60 --cert "$SSL_CERT_FILE" --no-cache-dir --only-binary=:all: --no-deps cmake==3.30.5 ninja==1.11.1.4; then break; fi
  if [[ $attempt == 4 ]]; then exit 1; fi
  sleep "$((attempt * 5))"
done
python .github/routing/core.py

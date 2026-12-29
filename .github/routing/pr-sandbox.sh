# Trusted main only. No runner command files, tokens or persistent user caches.
set -euo pipefail
umask 077
root=$(mktemp -d /private/tmp/axiom-pr.XXXXXXXX)
trap 'rm -rf -- "$root"' EXIT
mkdir "$root/tmp" "$root/bin"
guard=$(cd "$(dirname "$0")" && pwd -P)
PYTHON_BIN=${AXIOM_MAIN_PYTHON:?}
source "$guard/apple-tools.sh"
cp "$guard/pr-build.sh" "$root/run"
exec_env=(HOME="$root" TMPDIR="$root/tmp/" CFFIXED_USER_HOME="$root"
  RUNNER_TEMP="$root/tmp" DEVELOPER_DIR="$developer" CMAKE_BUILD_PARALLEL_LEVEL=3
  PATH="$root/bin:${PYTHON_BIN%/*}:/usr/bin:/bin:/usr/sbin:/sbin"
  SSL_CERT_FILE=/etc/ssl/cert.pem PIP_CERT=/etc/ssl/cert.pem LANG=en_US.UTF-8 GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0)
for key in GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID GITHUB_RUN_ATTEMPT \
  RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT; do
  exec_env+=("$key=${!key}")
done
if [[ "$ROLE" == bundle ]]; then
  if [[ -n "${WEB_RECEIPT:-}" ]]; then
    /usr/bin/codesign --verify --strict -R='anchor apple generic and identifier "com.google.Chrome" and certificate leaf[subject.OU] = "EQHXZ8M8AV"' "/Applications/Google Chrome.app"
    test ! -e out
    mkdir out
    mv "$GITHUB_WORKSPACE/web$GITHUB_RUN_ID" out/mcp-sdk
    exec_env+=("WEB_RECEIPT=$WEB_RECEIPT" "WEB_IDENTITY=$WEB_IDENTITY")
    # Only the reviewed installed tests need loopback and a private Chrome profile.
    cat >> "$root/build.sb" <<'PROFILE'
(allow network-bind network-inbound (local ip "localhost:*"))
(allow file-read-data (subpath "/Applications/Google Chrome.app"))
PROFILE
  fi
  exec_env+=("BUNDLE_IDENTITY=$BUNDLE_IDENTITY" AXIOM_PR_APPLE_BUILD=1)
fi
/usr/bin/nice -n 15 /usr/bin/env -i "${exec_env[@]}" /usr/bin/sandbox-exec -D ROOT="$root" -D TREE="$(pwd -P)" \
  -f "$root/build.sb" /bin/bash --noprofile --norc "$root/run"

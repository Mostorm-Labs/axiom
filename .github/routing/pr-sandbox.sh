# Trusted main only. No runner command files, tokens or persistent user caches.
set -euo pipefail
umask 077
root=$(mktemp -d /private/tmp/axiom-pr.XXXXXXXX)
trap 'rm -rf -- "$root"' EXIT
mkdir "$root/tmp"
guard=$(cd "$(dirname "$0")" && pwd -P)
cp "$guard/pr-build.sh" "$root/run"
exec_env=(HOME="$root" TMPDIR="$root/tmp/" CFFIXED_USER_HOME="$root"
  PATH="/Library/Frameworks/Python.framework/Versions/3.12/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
  SSL_CERT_FILE=/etc/ssl/cert.pem PIP_CERT=/etc/ssl/cert.pem LANG=en_US.UTF-8 GIT_CONFIG_NOSYSTEM=1 GIT_TERMINAL_PROMPT=0)
for key in GITHUB_ACTIONS GITHUB_EVENT_NAME GITHUB_WORKFLOW_REF GITHUB_RUN_ID GITHUB_RUN_ATTEMPT \
  RUNNER_NAME ROLE MERGE AXIOM_BUILD_NUMBER AXIOM_APPLE_PHYSICAL_EXECUTION AXIOM_EVIDENCE_SOURCE_COMMIT; do
  exec_env+=("$key=${!key}")
done
if [[ "$ROLE" == bundle ]]; then
  exec_env+=("BUNDLE_IDENTITY=$BUNDLE_IDENTITY" AXIOM_PR_APPLE_BUILD=1)
fi
/usr/bin/env -i "${exec_env[@]}" /usr/bin/sandbox-exec -D ROOT="$root" -D TREE="$(pwd -P)" \
  -f "$guard/pr-build.sb" /bin/bash --noprofile --norc "$root/run"

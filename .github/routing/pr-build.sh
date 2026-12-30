set -euo pipefail
git --version
if [[ "$ROLE" == bundle ]]; then
  export GITHUB_SHA="$MERGE"
  selected=$(python3.12 -c 'import json, os; print(" ".join(json.loads(os.environ["BUNDLE_IDENTITY"])["roles"]))')
  failed=0
  for role in $selected; do
    case "$role" in
      mac_host|macos-arm64|ios-arm64|ios-simulator-arm64|adapter) ;;
      apple-*|render-*|metal|ink-work|w5-*|w6-*) continue ;;
      *) exit 1 ;;
    esac
    mkdir "$HOME/$role"
    if [[ "$role" == adapter ]]; then
      git worktree add --detach "$HOME/reference" "$MERGE"
      (cd "$HOME/reference" && HOME="$HOME/$role" ROLE="$role" /bin/bash "$0") || failed=1
    else
      HOME="$HOME/$role" ROLE="$role" /bin/bash "$0" || failed=1
    fi
  done
  test "$failed" = 0
  if [[ -d "$HOME/macos-arm64/venv" ]]; then
    export PATH="$HOME/macos-arm64/venv/bin:$PWD/.deps/node/bin:$PATH"
    export AXIOM_SDK_STORE="$HOME/macos-arm64/store"
  fi
  python3.12 - <<'PYTHON'
import json, os, subprocess
from pathlib import Path
from tools.ci.pr_mac import verify_files, TARGETS
identity = json.loads(os.environ["BUNDLE_IDENTITY"])
if identity["tree"] != subprocess.check_output(["git", "rev-parse", "HEAD^{tree}"], text=True).strip():
    raise ValueError("Wrong checkout")
selected = identity["roles"]
steps = {key for key, role in TARGETS.items() if role in selected}
if "adapter" in selected:
    steps.add("adapter")
adapter = Path.home() / "reference/verification/evidence/g0/gt-g0-13"
verify_files(Path("out"), adapter, steps, os.environ, identity["tree"])
from tools.ci import targets, target_checks
checks = sorted(set(selected) & (targets.LOCAL_MAC | targets.mac_consumers.ALL))
handoff = {}
if targets.mac_consumers.ALL.intersection(checks):
    import hashlib
    from tools.ci import mac_schedule
    mac_schedule.run_reviewed(identity, os.environ)
    browser_out = Path("out/w5-browser-out.json")
    raw_out = browser_out.read_bytes()
    if browser_out.is_symlink() or not 20 < len(raw_out) <= 4 * 1024 * 1024:
        raise ValueError("Invalid w5-browser native handoff")
    handoff = dict(web=os.environ["WEB_RECEIPT"], web_identity=os.environ["WEB_IDENTITY"],
                   browser_in=os.environ["W5_BROWSER_IN"],
                   browser_out_sha256=hashlib.sha256(raw_out).hexdigest(),
                   browser_out_json=raw_out.decode("utf-8"))
if checks:
    if sorted(target_checks.mac(checks)) != checks:
        raise ValueError("Not all selected Mac checks ran")
    receipt = dict(targets.identity(os.environ), parent=identity["parent"], executor="mac", passed=checks)
proof = {"identity":identity}
if handoff:
    proof["handoff"] = handoff
for role in selected:
    if role in checks:
        proof[role] = receipt
    elif role == "mac_host":
        proof[role] = "passed"
    elif role == "adapter":
        proof[role] = json.loads((adapter / "manifest.json").read_text())
    else:
        proof[role] = json.loads(Path(f"out/ci-native-evidence-{role}.json").read_text())
with open("bundle.json","x") as out:
    json.dump(proof, out)
PYTHON
  exit 0
fi
python3.12 -m venv "$HOME/venv"
export PATH="$HOME/venv/bin:$PATH"
export GITHUB_SHA="$MERGE"
export AXIOM_SDK_STORE="$HOME/store"
python -c 'import sys; assert sys.version_info[:2] == (3, 12)'
if [[ "$ROLE" == mac_host || "$ROLE" == adapter ]]; then
  python tools/bootstrap_deps.py --node
  export PATH="$PWD/.deps/node/bin:$PATH"
  test "$(node --version)" = v24.18.0
fi
if [[ "$ROLE" == mac_host ]]; then
  for script in mac-checkout mac-identity mac-tools; do
    /bin/bash -n ".github/routing/$script.sh"
  done
  node --test .github/routing/main-route.test.cjs
elif [[ "$ROLE" == adapter ]]; then
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
  (cd verification && npm ci --ignore-scripts && npm run build)
  bash .github/routing/apple-adapter.sh
  if [[ -n "${BUNDLE_IDENTITY:-}" ]]; then
    log=out/g0-13-apple/Testing/Temporary/LastTest.log
    grep -E '^[0-9]+/[0-9]+ Test: axiom_verification_build_boundary$' "$log"
    grep '^boundary on: ' "$log"
    grep '^boundary off: ' "$log"
  fi
  test -n "$(find verification/evidence/g0/gt-g0-13 -type f -print -quit)"
else
  python tools/bootstrap_deps.py --node
  export PATH="$PWD/.deps/node/bin:$PATH"
  test "$(node --version)" = v24.18.0
  python .github/routing/locked-wheels.py
  python .github/routing/core.py
  export AXIOM_NATIVE_PARALLEL=3
  python tools/setup_build_environment.py --core --semantic --target "$ROLE" --status
  python tools/setup_build_environment.py --semantic --target "$ROLE" --offline --status
  python tools/ci/verify_native_sdk.py "$ROLE"
  if [[ "$ROLE" == macos-arm64 ]]; then
    sdk="$PWD/out/ci-native-install-macos-arm64"
    sysroot=$(xcrun --sdk macosx --show-sdk-path)
    test -f "$sysroot/usr/include/math.h"
    clang -isysroot "$sysroot" verification/sdk_controller/native_c_test.c -I "$sdk/include" -F "$sdk/lib" \
      -framework axiom "-Wl,-rpath,$sdk/lib" -o out/consumer
    out/consumer "$PWD/assets"
  fi
  test -s "out/ci-native-evidence-$ROLE.json"
fi

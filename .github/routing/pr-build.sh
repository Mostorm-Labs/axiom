set -euo pipefail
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
  python -m pip install cmake==3.30.5 ninja==1.11.1.4
  (cd verification && npm ci --ignore-scripts && npm run build)
  bash .github/routing/apple-adapter.sh
  test -n "$(find verification/evidence/g0/gt-g0-13 -type f -print -quit)"
else
  export PATH="/opt/axiom/node22/bin:$PATH"
  [[ "$(node --version)" == v22.* ]]
  python -m pip install cmake==3.30.5 ninja==1.11.1.4
  python tools/ci/verify_native_sdk.py "$ROLE"
  test -s "out/ci-native-evidence-$ROLE.json"
fi

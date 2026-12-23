# npm may report success after dropping the optional platform-specific tsc binary.
set -euo pipefail
cd verification
for attempt in 1 2 3; do
  if npm ci --include=optional --ignore-scripts --no-audit --no-fund && node_modules/.bin/tsc --version; then
    break
  fi
  if [[ $attempt == 3 ]]; then exit 1; fi
  sleep "$((attempt * 5))"
done
npm run build

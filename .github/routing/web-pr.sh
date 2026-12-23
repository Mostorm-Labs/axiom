set -euo pipefail
source .github/routing/mac-tools.sh
chrome='/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'
export PYTHONUTF8=1
node tools/release/chrome_probe.mjs "$chrome" out/preview-build-web/chrome-probe.json
python tools/setup_build_environment.py --core --semantic --target web-wasm32 --facts-output out/preview-facts.json --status
python tools/setup_build_environment.py --semantic --target web-wasm32 --offline --status
# Only retry toolchain provisioning. Never retry build or test failures.
for attempt in 1 2 3 4; do
  if python tools/bootstrap_deps.py --web; then break; fi
  if [[ $attempt == 4 ]]; then exit 1; fi
  sleep "$((attempt * 5))"
done
python tools/skia/fetch.py --profile tools/skia/profiles/r1-full-v1.json --lock r1-full-skia-sdk.lock.json --target web-wasm-webgl2 --variant release
python -m unittest tools.release.tests.test_preview_package tools.release.tests.test_consumer_package tools.release.tests.test_npm_publish tools.release.tests.test_native_package tools.release.tests.test_version_identity -v
npx --yes --ignore-scripts --package typescript@5.9.3 -- tsc --noEmit --strict --target es2022 --module nodenext --moduleResolution nodenext verification/sdk_js/api_types_test.mts
python -m unittest verification.sdk_js.test_server -v
preview=()
if [[ "$WEB_PREVIEW" == true ]]; then preview=(--npm-preview-dir out/web-preview); fi
python tools/release/build_preview.py --platform web --facts out/preview-facts.json --skia .deps/skia-sdk/web-wasm-webgl2/release --build out/preview-build-web --output out/preview-assets --revision "$GITHUB_SHA" --emsdk .deps/emsdk --chrome "$chrome" ${preview[@]+"${preview[@]}"}
python .github/routing/pr_summary.py web
if [[ "$FULL_CI" == true ]]; then
  python -m tools.ci.test_mcp_sdk out/preview-assets/axiom-sdk-js.zip "$GITHUB_SHA" out/preview-assets
  python -m tools.release.local_delivery web
fi

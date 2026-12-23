# Public trusted Mac jobs only. Start with /.github/ and preserve each job's exclusions.
set -euo pipefail
test "$RUNNER_NAME/$RUNNER_OS/$RUNNER_ARCH" = mac-ci-arm64-02/macOS/ARM64
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
export GIT_TERMINAL_PROMPT=0 GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
# Optional blob-only seed from public ac35d6253 (excluding .aegis/results, fonts and WASM).
# It contains no refs, history or configuration. Git resolves changes from origin.
digest=8aaec74aab8d21345fee5fc96517a0c8173186d6cbf0bf3b9b4d0f4cb42373ef
pack="$HOME/Library/Caches/axiom-ci-public-v1/$digest.pack"
if [[ -f "$pack" && ! -L "$pack" ]]; then
  copy=$(mktemp "$RUNNER_TEMP/axiom-seed.XXXXXXXX")
  trap 'rm -f "$copy"' EXIT
  cp "$pack" "$copy"
  if [[ "$(shasum -a 256 "$copy" | cut -d' ' -f1)" = "$digest" ]]; then
    git index-pack --strict --stdin < "$copy"
  fi
fi
patterns=$(git rev-parse --git-path info/sparse-checkout)
grep -Fxq '/.github/' "$patterns"
exclusions=$(grep '^!' "$patterns")
expand() {
  printf '%s\n' "$@" "$exclusions" | git -c http.version=HTTP/1.1 sparse-checkout set --no-cone --stdin
}
for part in '/runtime/' '/sdk/' '/verification/' '/*'; do
  includes+=("$part")
  expand "${includes[@]}" || { sleep 5; expand "${includes[@]}"; }
done
git diff --quiet HEAD --

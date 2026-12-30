# Run before staging inputs. Never evict device jobs or remove other caches.
set -euo pipefail
test "$RUNNER_ENVIRONMENT/$RUNNER_OS/$RUNNER_ARCH" = self-hosted/macOS/ARM64
test "$(uname -m)" = arm64
case "$RUNNER_NAME" in
  mac-ci-arm64-02) test "$(scutil --get LocalHostName)" = MBP1573 ;;
  mac-ci-arm64-03-Gin) ;;
  *) exit 1 ;;
esac
if [[ -e "$HOME/.axiom-mac-reserved" || -L "$HOME/.axiom-mac-reserved" ]]; then
  echo "Mac reserved for other work" >&2
  exit 1
fi
for volume in "$GITHUB_WORKSPACE" "$RUNNER_TEMP" /private/tmp; do
  free=$(df -k "$volume" | awk 'END {print $4}')
  echo "Available KiB: $free"
  test "$free" -ge 12582912
done

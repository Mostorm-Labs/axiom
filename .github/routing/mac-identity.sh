# Called from the checked-out commit by both sparse checkout and tool setup.
set -euo pipefail
test "$RUNNER_OS/$RUNNER_ARCH" = macOS/ARM64
if [[ "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/main-local-mac.yml@refs/heads/main ]]; then
  # Only this workflow verifies the numeric ID via the Jobs API before checkout.
  test "$RUNNER_ENVIRONMENT" = self-hosted
  test "$GITHUB_REPOSITORY" = Mostorm-Labs/axiom
  test "$GITHUB_REPOSITORY_ID" = 1306396623
  test "$GITHUB_EVENT_NAME/$GITHUB_REF" = push/refs/heads/main
  test "$GITHUB_ACTOR/$GITHUB_TRIGGERING_ACTOR" = luckievan/luckievan
  test "$GITHUB_JOB/$GITHUB_RUN_ATTEMPT" = verify/1
  test "$AXIOM_BUILD_NUMBER/$FULL_CI/$DELIVER/$WEB_PREVIEW" = 0/false/false/false
  case "$RUNNER_NAME/$AXIOM_MAIN_MAC_ID" in
    mac-ci-arm64-02/490|mac-ci-arm64-03-Gin/666) ;;
    *) echo "Unexpected main Mac" >&2; exit 1 ;;
  esac
else
  # SDK and RN workflows retain their existing single-machine boundary.
  test "$RUNNER_NAME" = mac-ci-arm64-02
fi

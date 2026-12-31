# Called from the checked-out commit by both sparse checkout and tool setup.
set -euo pipefail
test "$RUNNER_OS/$RUNNER_ARCH" = macOS/ARM64
if [[ "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/main-local-mac.yml@refs/heads/main ]]; then
  # Main and release use separate assignment proofs.
  test "$RUNNER_ENVIRONMENT" = self-hosted
  test "$GITHUB_REPOSITORY" = Mostorm-Labs/axiom
  test "$GITHUB_REPOSITORY_ID" = 1306396623
  test "$GITHUB_EVENT_NAME/$GITHUB_REF" = workflow_dispatch/refs/heads/main
  test "$GITHUB_ACTOR/$GITHUB_TRIGGERING_ACTOR" = 'github-actions[bot]/github-actions[bot]'
  test "$GITHUB_JOB/$GITHUB_RUN_ATTEMPT" = verify/1
  test "$AXIOM_BUILD_NUMBER/$FULL_CI/$DELIVER/$WEB_PREVIEW" = 0/false/false/false
  case "$RUNNER_NAME/$AXIOM_MAIN_MAC_ID" in
    mac-ci-arm64-02/490|mac-ci-arm64-03-Gin/666) ;;
    *) echo "Unexpected main Mac" >&2; exit 1 ;;
  esac
elif [[ "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@* ||
        "${GITHUB_WORKFLOW_REF:-}" == Mostorm-Labs/axiom/.github/workflows/rn-sdk-release.yml@* ]]; then
  test "${GITHUB_WORKFLOW_REF#*@}" = "$GITHUB_REF"
  if [[ "$RUNNER_ENVIRONMENT" == github-hosted ]]; then
    test "${AXIOM_RELEASE_MAC_ID:-}" = hosted
    exit 0
  fi
  test "$RUNNER_ENVIRONMENT" = self-hosted
  test "$GITHUB_REPOSITORY/$GITHUB_REPOSITORY_ID" = Mostorm-Labs/axiom/1306396623
  test "$GITHUB_ACTOR" = "$GITHUB_TRIGGERING_ACTOR"
  if [[ "$GITHUB_JOB" == native && "$GITHUB_REF" == refs/tags/v*-rc.* ]]; then
    # The admitted controller and the product may be different commits on main.
    # Bind each checkout to its own SHA and the original per-attempt proof.
    [[ "$GITHUB_RUN_ID" =~ ^[1-9][0-9]*$ ]]
    control="$GITHUB_WORKSPACE/g$GITHUB_RUN_ID"
    test "${BASH_SOURCE[0]}" = "$control/.github/routing/mac-identity.sh"
    test "$PWD" -ef "$GITHUB_WORKSPACE/w$GITHUB_RUN_ID"
    test "$(git --no-replace-objects -C "$control" rev-parse HEAD)" = "$CONTROL_SHA"
    test "$(git --no-replace-objects rev-parse HEAD)" = "$GITHUB_SHA"
    test "$(git --no-replace-objects rev-parse 'HEAD^{tree}')" = "$AXIOM_NATIVE_TREE"
    "$AXIOM_MAIN_PYTHON" -I -B -c 'import os, runpy, sys
sys.exit(0 if runpy.run_path(sys.argv[1])["automatic"](os.environ) else 1)' "$control/tools/release/apple_source.py"
  else
    test "${CONTROL_SHA:-}" = "$GITHUB_SHA"
  fi
  case "$GITHUB_EVENT_NAME/$GITHUB_REF" in
    push/refs/tags/v*|workflow_dispatch/refs/tags/v*)
      test "$GITHUB_REF_PROTECTED" = true
      ;;
    workflow_dispatch/refs/heads/main)
      if [[ "${DELIVER:-false}" == true ]]; then
        test "$GITHUB_REF_PROTECTED" = true
      fi
      ;;
    *) exit 1 ;;
  esac
  test "$GITHUB_RUN_ATTEMPT" = 1
  if [[ "$GITHUB_JOB" == native && "$DELIVER" == true ]]; then
    test "$GITHUB_REF_PROTECTED/$PORTABLE" = true/true
    test "$GITHUB_ACTOR" = luckievan
    test "$GITHUB_WORKFLOW_REF" = "Mostorm-Labs/axiom/.github/workflows/sdk-preview-release.yml@$GITHUB_REF"
    if [[ "$GITHUB_EVENT_NAME" == workflow_dispatch ]]; then
      test "$AXIOM_MANUAL_REVIEW" = "$GITHUB_SHA"
      [[ "$GITHUB_REF" == refs/heads/main || "$GITHUB_REF" == refs/tags/v* ]]
    else
      [[ "$GITHUB_EVENT_NAME/$GITHUB_REF" == push/refs/tags/v* ]]
    fi
  fi
  case "$RUNNER_NAME/${AXIOM_RELEASE_MAC_ID:-}" in
    mac-ci-arm64-02/490) ;;
    mac-ci-arm64-03-Gin/666)
      case "${AXIOM_MAC_SCOPE:-}/$GITHUB_JOB" in
        pool/native|03/native) ;;
        pool/validation|03/validation) test "$DELIVER" = false ;;
        666/build|666/native|666/protocol-candidate|666/validation) ;;
        *) exit 1 ;;
      esac
      ;;
    *) echo "Unexpected release Mac" >&2; exit 1 ;;
  esac
else
  echo "Unexpected Mac workflow" >&2
  exit 1
fi

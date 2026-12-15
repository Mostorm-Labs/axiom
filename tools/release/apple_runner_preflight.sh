#!/usr/bin/env bash
# Uses the selected tools without changing the runner's global Xcode configuration.
set -euo pipefail

fail() {
  echo "Apple release runner preflight: $*" >&2
  exit 1
}

[[ "$(uname -s):$(uname -m)" == Darwin:arm64 ]] || fail 'Apple silicon macOS is required'
host_version="$(sw_vers -productVersion)"
echo "macOS $host_version (arm64)"
developer_dir="$(xcode-select -p)"
echo "Developer directory: $developer_dir"
# The locked Apple Skia packages and the macos-15 arm64 release image use Xcode 16.4.
xcode_version="$(xcodebuild -version)" || fail 'select full Xcode 16.4 (16F6) on a supported macOS host (15.3 or later)'
echo "$xcode_version"
[[ "$xcode_version" == $'Xcode 16.4\nBuild version 16F6' ]] || fail 'expected Xcode 16.4 (16F6)'
xcodebuild -checkFirstLaunchStatus || fail 'the runner administrator must complete Xcode first-launch setup'

for sdk in macosx iphoneos iphonesimulator; do
  sdk_path="$(xcrun --sdk "$sdk" --show-sdk-path)"
  [[ -d "$sdk_path" ]] || fail "missing $sdk SDK"
  echo "$sdk $(xcrun --sdk "$sdk" --show-sdk-version): $sdk_path"
done
xcrun --find clang
xcrun --find codesign

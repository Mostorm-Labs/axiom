set -euo pipefail
if [[ "${AXIOM_NATIVE_PRECOMPILED:-false}" != true ]]; then
  source .github/routing/mac-tools.sh
else
  root="$RUNNER_TEMP/axiom-tools-$GITHUB_RUN_ID"
  test -d "$root/v/bin" && test ! -L "$root" && test "$HOME" = "$root/home"
  test "$ANDROID_NDK_HOME" = "$root/android-ndk-r27c" && test "$AXIOM_SDK_STORE" = "$root/store"
fi
python tools/release/version_identity.py --require-fresh-build
python -m unittest discover -s tools/release/tests
if [[ "${AXIOM_NATIVE_PRECOMPILED:-false}" == true ]]; then
  python -m tools.release.parallel_native stage
else
  source .github/routing/ndk.sh
  python tools/setup_build_environment.py --core
  python -m tools.release.parallel_native
fi
mkdir out/native-verify-macos
package="$PWD/out/payload-macos"
frameworks="$package/native/macos"
codesign --verify --strict "$frameworks/axiom.framework"
sysroot=$(xcrun --sdk macosx --show-sdk-path)
test -f "$sysroot/usr/include/math.h"
clang -isysroot "$sysroot" verification/sdk_controller/native_c_test.c \
  -I "$package/native/include" -F "$frameworks" -framework axiom \
  "-Wl,-rpath,$frameworks" -o out/native-verify-macos/consumer
out/native-verify-macos/consumer "$package/native/assets"
echo "::notice::Packed macOS framework signature and C consumer passed"
python tools/release/consumer_package.py --package-native out --output out/native-release-assets --revision "$GITHUB_SHA"

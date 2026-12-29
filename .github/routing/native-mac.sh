set -euo pipefail
source .github/routing/mac-tools.sh
python tools/release/version_identity.py --require-fresh-build
python -m unittest discover -s tools/release/tests
source .github/routing/ndk.sh
python tools/setup_build_environment.py --core
python -m tools.release.parallel_native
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

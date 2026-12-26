set -euo pipefail
source .github/routing/mac-tools.sh
python tools/release/version_identity.py --require-fresh-build
python -m unittest discover -s tools/release/tests
source .github/routing/ndk.sh
for target in macos-arm64 ios-arm64 ios-simulator-arm64 android-arm64-v8a android-x86_64; do
  echo "::group::Build $target"
  python tools/release/build_native_sdk.py --target "$target" \
    --build "out/build-$target" --output "out/install-$target" --ndk "$ANDROID_NDK_HOME"
  echo "::endgroup::"
  echo "::notice::Installed $target at $GITHUB_SHA build $AXIOM_BUILD_NUMBER"
done

python tools/release/native_package.py --platform macos \
  --install macos-arm64=out/install-macos-arm64 --output out/rn-macos --revision "$GITHUB_SHA"
python tools/release/native_package.py --platform ios \
  --install ios-arm64=out/install-ios-arm64 --install ios-simulator-arm64=out/install-ios-simulator-arm64 \
  --output out/rn-ios --revision "$GITHUB_SHA"
python tools/release/native_package.py --platform android \
  --install android-arm64-v8a=out/install-android-arm64-v8a --install android-x86_64=out/install-android-x86_64 \
  --output out/rn-android --revision "$GITHUB_SHA"
# The native SDKs and Demo consumers share this one set of verified installs.
# Always test the actual packed macOS framework, including native-only releases.
packages=(macos)
if [[ "${INCLUDE_RN:-true}" == true ]]; then
  python tools/release/native_package.py --common --output out/rn-common --revision "$GITHUB_SHA"
  packages+=(common ios android)
fi
mkdir -p out/rn-tarballs out/rn-verify-macos
for package in "${packages[@]}"; do
  npm pack "./out/rn-$package" --ignore-scripts --pack-destination out/rn-tarballs
done
version=$(node -p 'require("./sdk/version.json").version')
tar -xzf "out/rn-tarballs/mostorm-axiom-react-native-macos-$version.tgz" -C out/rn-verify-macos
package="$PWD/out/rn-verify-macos/package"
frameworks="$package/native/macos"
codesign --verify --strict "$frameworks/axiom.framework"
clang verification/sdk_controller/native_c_test.c \
  -I "$package/native/include" -F "$frameworks" -framework axiom \
  "-Wl,-rpath,$frameworks" -o out/rn-verify-macos/consumer
out/rn-verify-macos/consumer "$package/native/assets"
echo "::notice::Packed macOS framework signature and C consumer passed"
python tools/release/consumer_package.py --package-native out --output out/native-release-assets --revision "$GITHUB_SHA"

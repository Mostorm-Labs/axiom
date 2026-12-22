# Only the NDK is needed to build/strip the two native shared libraries.
set -euo pipefail
ndk_version=$(python -c "import json; print(json.load(open('deps.lock.json'))['dependencies']['android_ndk']['version'])")
test "$ndk_version" = 27.2.12479018
archive="$root/android-ndk-r27c-darwin.zip"
curl -q -fLsS --retry 5 --retry-all-errors --max-time 1800 --continue-at - \
  -o "$archive" https://dl.google.com/android/repository/android-ndk-r27c-darwin.zip
echo "8c5685457c58a88527367d46d3f14e8c727d962c39f85344cff0c0768a73c3b7  $archive" | shasum -a 256 -c -
unzip -q "$archive" -d "$root"
export ANDROID_NDK_HOME="$root/android-ndk-r27c"
grep -Fx "Pkg.Revision = $ndk_version" "$ANDROID_NDK_HOME/source.properties"

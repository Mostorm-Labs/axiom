# Source only from the trusted control tree, before entering the sandbox.
# Bypass the xcrun shim only for Git inside this sandbox.
stage=xcode-selection
developer=$(/usr/bin/xcode-select -p)
case "$developer" in
  /Applications/Xcode.app/Contents/Developer|/Applications/Xcode-27.0.0.app/Contents/Developer) ;;
  *) echo "Unapproved Xcode selection" >&2; exit 1 ;;
esac
bundle=${developer%/Contents/Developer}
echo "Selected ${bundle##*/}"
stage=git-location
git_bin="$developer/usr/bin/git"
test "$(/usr/bin/xcrun --find git)" = "$git_bin"
test -x "$git_bin"
"$PYTHON_BIN" -I -B -c 'import pathlib,sys; p=pathlib.Path(sys.argv[1]); sys.exit(p.resolve(strict=True)!=p or not p.is_file())' "$git_bin"
stage=git-signature
/usr/bin/codesign -v -R='identifier "com.apple.git" and anchor apple' "$git_bin"
stage=sandbox-profile
# Replace the single read-only bundle rule, never grant both or all of /Applications.
sed "s|/Applications/Xcode[.]app|$bundle|" "$guard/pr-build.sb" > "$root/build.sb"
grep -Fq "(subpath \"$bundle\")" "$root/build.sb"
printf '#!/bin/sh\nexec "%s" "$@"\n' "$git_bin" > "$root/bin/git"
chmod 700 "$root/bin/git"
stage=xcode-tools
# The system shims write xcrun_db outside TMPDIR. Resolve only fixed
# lookups before sandboxing and execute the signed tools inside it.
tools="$developer/Toolchains/XcodeDefault.xctoolchain/usr/bin"
for tool in clang nm lipo vtool xcodebuild; do
  binary="$tools/$tool"
  if [[ "$tool" == xcodebuild ]]; then binary="$developer/usr/bin/$tool"; fi
  test "$(/usr/bin/xcrun --find "$tool")" = "$binary"
  test -x "$binary"
  "$PYTHON_BIN" -I -B -c 'import pathlib,sys; p=pathlib.Path(sys.argv[1]); sys.exit(p.resolve(strict=True).parent != p.parent)' "$binary"
  /usr/bin/codesign -v -R='anchor apple' "$binary"
  printf '#!/bin/sh\nexec "%s" "$@"\n' "$binary" > "$root/bin/$tool"
done
mkdir "$root/sdk"
for sdk in macosx iphoneos iphonesimulator; do
  /usr/bin/xcrun --sdk "$sdk" --find clang++ > "$root/sdk/$sdk.compiler"
  test "$(cat "$root/sdk/$sdk.compiler")" = "$tools/clang++"
  /usr/bin/xcrun --sdk "$sdk" --show-sdk-path > "$root/sdk/$sdk.path"
  /usr/bin/xcrun --sdk "$sdk" --show-sdk-build-version > "$root/sdk/$sdk.build"
  sdk_path=$(cat "$root/sdk/$sdk.path")
  [[ "$sdk_path" == "$developer"/Platforms/*.platform/Developer/SDKs/*.sdk && -d "$sdk_path" ]] || exit 1
  grep -Eq '^[[:alnum:]]+$' "$root/sdk/$sdk.build"
  echo "$sdk build $(cat "$root/sdk/$sdk.build")"
done
cat > "$root/bin/xcrun" <<'LOOKUP'
#!/bin/bash
set -eu
# Bundle roles have separate HOME directories under the sandbox root.
tool_root=${0%/bin/xcrun}
case "$1" in
  lipo|vtool) tool=$1; shift; exec "$tool_root/bin/$tool" "$@" ;;
  --sdk)
    case "$2" in
      macosx|iphoneos|iphonesimulator)
        if [[ $# == 4 && $3 == --find && $4 == clang++ ]]; then
          exec cat "$tool_root/sdk/$2.compiler"
        fi
        if [[ $# == 3 && $3 == --show-sdk-path ]]; then exec cat "$tool_root/sdk/$2.path"; fi
        if [[ $# == 3 && $3 == --show-sdk-build-version ]]; then exec cat "$tool_root/sdk/$2.build"; fi
        ;;
    esac
    ;;
esac
exec /usr/bin/xcrun "$@"
LOOKUP
chmod 700 "$root/bin/"*

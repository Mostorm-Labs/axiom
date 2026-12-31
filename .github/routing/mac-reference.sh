# CI-03 public candidate only. Leave the sparse producer, its index and its
# build outputs alone. The job's existing cleanup owns a<run> on all exits.
set -euo pipefail
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_OBJECT_DIRECTORY GIT_ALTERNATE_OBJECT_DIRECTORIES GIT_COMMON_DIR
export LC_ALL=C GIT_TERMINAL_PROMPT=0 GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_NO_REPLACE_OBJECTS=1
bash "$AXIOM_MAC_ROUTING/mac-identity.sh"
test -d .git && test ! -L .git || exit 1
source_dir=$PWD
dest="$GITHUB_WORKSPACE/a$GITHUB_RUN_ID"
mkdir "$dest"
cd "$dest"
git init -q --template=
git remote add origin https://github.com/Mostorm-Labs/axiom.git
git config remote.origin.promisor true
git config remote.origin.partialclonefilter blob:none

# Keep the complete ancestry of this SHA, without fetching unrelated refs
# or the old versions of every binary. Retry only the public read.
fetch_objects() {
  git -c http.version=HTTP/1.1 fetch --quiet --no-tags --no-recurse-submodules \
    --no-write-fetch-head --filter=blob:none --stdin origin < "$1"
}
fetch_batch() {
  fetch_objects "$1" || { sleep 5; fetch_objects "$1"; }
}
echo "$GITHUB_SHA" > .git/want
fetch_batch .git/want
test "$(git rev-parse "$GITHUB_SHA^{tree}")" = "$AXIOM_NATIVE_TREE"
test "$(git rev-parse --is-shallow-repository)" = false
baseline=e7a0581706b4e4370fd397ccffef81aa84e48a27
git merge-base --is-ancestor "$baseline" "$GITHUB_SHA"
descriptor="$baseline:schema/axiom/v1/descriptor/descriptor.lock.pb"
manifest="$baseline:verification/corpus/semantic/v1/fixture-manifest.json"
{
  git ls-tree -r "$GITHUB_SHA" | awk '$2=="blob" {print $3}'
  git rev-parse "$descriptor" "$manifest"
} | sort -u > .git/want

# Export only wanted, locally available blobs. No shared alternates, hooks,
# producer refs, credentials or working files enter this independent repo.
git -C "$source_dir" cat-file --batch-all-objects --batch-check='%(objectname) %(objecttype)' |
  awk '$2=="blob" {print $1}' | sort -u > .git/local
comm -12 .git/want .git/local |
  git -C "$source_dir" pack-objects --quiet --window=0 --no-reuse-object --stdout |
  git index-pack --strict --stdin >/dev/null
comm -23 .git/want .git/local > .git/missing
if [[ -s .git/missing ]]; then fetch_batch .git/missing; fi
rm .git/want .git/local .git/missing

export GIT_NO_LAZY_FETCH=1
git checkout --quiet --detach "$GITHUB_SHA"
test "$(git rev-parse HEAD)" = "$GITHUB_SHA"
test "$(git show "$descriptor" | shasum -a 256 | cut -d' ' -f1)" = ca3d93f126d32f22d4972e8c019f16e7e6b41068a69db9cd09f9dbf2d5547239
git show "$manifest" | cmp - verification/corpus/semantic/v1/fixture-manifest.json
git diff --quiet HEAD --
git status --porcelain > .git/changes
test ! -s .git/changes
rm .git/changes

# Logical profiles only. Native adapter checks remain mandatory on main.
set -euo pipefail
export LC_ALL=C
SOURCE_COMMIT=$GITHUB_SHA
CADENCE=${CADENCE:?}
REPEAT_COUNT=1
# Refuse stale records from another run. CI always checks out into a fresh directory.
mkdir -p out
mkdir out/g0-15
cli=packages/platform-conformance-cli/dist/main.js
bash .github/routing/verification-install.sh
(cd verification && node "$cli" validate)
test "$(git rev-parse HEAD)" = "$SOURCE_COMMIT"
mkdir -p out/g0-15/roots/records
schema_sha=$(find verification/schemas verification/platform -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256 | shasum -a 256 | cut -d' ' -f1)
corpus_sha=$(find verification/platform/v1 -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256 | shasum -a 256 | cut -d' ' -f1)
node verification/packages/platform-conformance-cli/dist/main.js full-run-set \
  --cadence "$CADENCE" --source-commit "$SOURCE_COMMIT" --schema-sha256 "$schema_sha" --corpus-sha256 "$corpus_sha" \
  --runner-version "0.1.0" --runtime-version "0.1.0" --repeat "$REPEAT_COUNT" --seed 17 --output out/g0-15/roots/run-set.json
python3 verification/tools/write_full_evidence_record.py --subject schema --category PREREQUISITE --reality NOT_APPLICABLE --source-commit "$SOURCE_COMMIT" --corpus-sha256 "$corpus_sha" --runner-version 0.1.0 --runtime-version 0.1.0 --evidence verification/schemas --output out/g0-15/roots/records/schema.json
python3 verification/tools/write_full_evidence_record.py --subject protocol --category PREREQUISITE --reality NOT_APPLICABLE --source-commit "$SOURCE_COMMIT" --corpus-sha256 "$corpus_sha" --runner-version 0.1.0 --runtime-version 0.1.0 --evidence verification/platform/protocol --output out/g0-15/roots/records/protocol.json
python3 verification/tools/write_full_evidence_record.py --subject semantic --category PREREQUISITE --reality NOT_APPLICABLE --source-commit "$SOURCE_COMMIT" --corpus-sha256 "$corpus_sha" --runner-version 0.1.0 --runtime-version 0.1.0 --evidence verification --output out/g0-15/roots/records/semantic.json

records=out/g0-15/records/repeat-1
mkdir -p "$records"
cp out/g0-15/roots/records/*.json "$records/"
run_profile() {
  local adapter=$1
  dir="out/g0-15/platform/$adapter/repeat-1"
  mkdir -p "$dir"
  if [[ "$adapter" == windows ]]; then
    (cd verification && node "$cli" profile --adapter windows) > "$dir/profile.json"
  else
    (cd verification && node "$cli" run --suite platform-seed-v0.1 --adapter "$adapter" --output "../$dir")
  fi
  node verification/tools/check_hosted_profile.mjs "$adapter" "$dir"
  profile=$(node -p "require('./$dir/profile.json').profileId")
  family=$(node -p "require('./$dir/profile.json').platformFamily")
  python3 verification/tools/write_full_evidence_record.py --subject "$adapter" --category PROFILE \
    --reality HOSTED --platform-family "$family" --profile-id "$profile" --status PASS \
    --source-commit "$SOURCE_COMMIT" --corpus-sha256 "$corpus_sha" --runner-version 0.1.0 \
    --runtime-version 0.1.0 --evidence "$dir" --output "$records/$adapter.json"
}
# A failed adapter leaves a missing record. Collect the remaining platforms
# and preserve the first nonzero process exit even if aggregation succeeds.
rc=0
for adapter in web windows android ios ipados; do
  set +e
  (set -e; run_profile "$adapter")
  result=$?
  set -e
  if ((result != 0 && rc == 0)); then rc=$result; fi
done
(cd verification && node "$cli" aggregate-full --run-set ../out/g0-15/roots/run-set.json \
  --records "../$records" --output ../out/g0-15/platform-release-decision-1.json) || {
  result=$?
  if ((rc)); then exit "$rc"; fi
  exit "$result"
}
if ((rc)); then exit "$rc"; fi
ROOT_RESULT=success PLATFORM_RESULT=success REPEATS=1 SOURCE="$SOURCE_COMMIT" python3 tools/ci/check_full_decisions.py
cat out/g0-15/platform-release-decision-1.json

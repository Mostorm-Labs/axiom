set -euo pipefail

echo "::group::Record toolchain manifest"
mkdir -p evidence-ci/g1-semantic-codec
if [[ -f semantic-sdk.lock.json ]]; then
  cp "$AXIOM_SEMANTIC_HOST_ROOT/manifest.json" evidence-ci/g1-semantic-codec/semantic-host-manifest.json
  cp "$AXIOM_SEMANTIC_RUNTIME_ROOT/manifest.json" evidence-ci/g1-semantic-codec/semantic-runtime-manifest.json
else
  cp .deps/protobuf/.canvas-semantic-toolchain.json evidence-ci/g1-semantic-codec/toolchain.json
fi
cmake --version > evidence-ci/g1-semantic-codec/cmake.txt
c++ --version > evidence-ci/g1-semantic-codec/compiler.txt
"$AXIOM_PROTOC" --version > evidence-ci/g1-semantic-codec/protoc.txt
echo "::endgroup::"

echo "::group::Generate descriptor twice and compare"
mkdir -p evidence-ci/g1-semantic-codec/generated
SOURCES=()
while IFS= read -r source; do SOURCES+=("$source"); done < <(find schema/axiom/v1/proto -name '*.proto' -print | sed 's#^schema/axiom/v1/proto/##' | sort)
"$AXIOM_PROTOC" --proto_path=schema/axiom/v1/proto --include_imports --descriptor_set_out=evidence-ci/g1-semantic-codec/generated/descriptor-a.pb "${SOURCES[@]}"
"$AXIOM_PROTOC" --proto_path=schema/axiom/v1/proto --include_imports --descriptor_set_out=evidence-ci/g1-semantic-codec/generated/descriptor-b.pb "${SOURCES[@]}"
shasum -a 256 evidence-ci/g1-semantic-codec/generated/descriptor-*.pb | tee evidence-ci/g1-semantic-codec/descriptor-sha256.txt
cmp evidence-ci/g1-semantic-codec/generated/descriptor-a.pb evidence-ci/g1-semantic-codec/generated/descriptor-b.pb
cmp evidence-ci/g1-semantic-codec/generated/descriptor-a.pb schema/axiom/v1/descriptor/descriptor.current.pb
python3 verification/tools/validate_semantic_contract.py --root . --protoc "$AXIOM_PROTOC"
python3 -m unittest verification.tests.test_current_semantic_descriptor -v
echo "::endgroup::"

echo "::group::Generate C++ sources twice and compare"
SOURCES=()
while IFS= read -r source; do SOURCES+=("$source"); done < <(find schema/axiom/v1/proto -name '*.proto' -print | sed 's#^schema/axiom/v1/proto/##' | sort)
mkdir -p evidence-ci/g1-semantic-codec/generated/cpp-a evidence-ci/g1-semantic-codec/generated/cpp-b
"$AXIOM_PROTOC" --proto_path=schema/axiom/v1/proto --cpp_out=evidence-ci/g1-semantic-codec/generated/cpp-a "${SOURCES[@]}"
"$AXIOM_PROTOC" --proto_path=schema/axiom/v1/proto --cpp_out=evidence-ci/g1-semantic-codec/generated/cpp-b "${SOURCES[@]}"
diff -ru evidence-ci/g1-semantic-codec/generated/cpp-a evidence-ci/g1-semantic-codec/generated/cpp-b
(cd evidence-ci/g1-semantic-codec/generated/cpp-a && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256) > evidence-ci/g1-semantic-codec/generated-code-sha256-a.txt
(cd evidence-ci/g1-semantic-codec/generated/cpp-b && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 shasum -a 256) > evidence-ci/g1-semantic-codec/generated-code-sha256-b.txt
cmp evidence-ci/g1-semantic-codec/generated-code-sha256-a.txt evidence-ci/g1-semantic-codec/generated-code-sha256-b.txt
echo "::endgroup::"

echo "::group::Build semantic runtime and generated C++ code"
if [[ "${RUNNER_OS:-}" == Linux && "${TARGET_KEY:-}" == linux-x86_64 ]]; then
python3 - <<'PYTHON'
from tools.ci.linux_semantic import configure
configure()
PYTHON
else
cmake -S . -B out/g1-hosted -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCANVAS_BUILD_POC01=OFF -DCANVAS_BUILD_SEMANTIC=ON -DCANVAS_SEMANTIC_ENABLE_PROTOBUF=ON -DCMAKE_PREFIX_PATH="$AXIOM_SEMANTIC_RUNTIME_ROOT" -DAXIOM_PROTOC="$AXIOM_PROTOC"
fi
cmake --build out/g1-hosted --parallel
python3 -m unittest tools.ci.test_g1_tests tools.fc08.test_runtime_inputs
python3 -m tools.ci.g1_tests out/g1-hosted evidence-ci/g1-semantic-codec
find out/g1-hosted/runtime/semantic/generated -type f -print 2>/dev/null | sort > evidence-ci/g1-semantic-codec/generated-files.txt || true
echo "::endgroup::"

echo "::group::Regenerate and compare authority golden fixtures"
fixture_commit=$(python3 - <<'PY'
import json
from pathlib import Path
manifest = json.loads(Path("verification/corpus/semantic/v1/fixture-manifest.json").read_text())
first = manifest["cases"][0]["path"]
print(json.loads((Path("verification/corpus/semantic/v1") / first / "provenance.json").read_text())["fixtureCompiler"]["sourceCommit"])
PY
)
mkdir -p evidence-ci/g1-semantic-codec/fixture-a evidence-ci/g1-semantic-codec/fixture-b
python3 verification/fixture-author/compile_codec_golden.py --root . --verify-independence
python3 verification/fixture-author/compile_codec_golden.py --root . --source-commit "$fixture_commit" --output-root evidence-ci/g1-semantic-codec/fixture-a
python3 verification/fixture-author/compile_codec_golden.py --root . --source-commit "$fixture_commit" --output-root evidence-ci/g1-semantic-codec/fixture-b
diff -ru verification/corpus/semantic/v1/fixture-manifest.json evidence-ci/g1-semantic-codec/fixture-a/fixture-manifest.json
diff -ru verification/corpus/semantic/v1/wire/bg evidence-ci/g1-semantic-codec/fixture-a/wire/bg
diff -ru evidence-ci/g1-semantic-codec/fixture-a evidence-ci/g1-semantic-codec/fixture-b
echo "::endgroup::"

echo "::group::Regenerate and compare GT-G1-02R leaf fixtures"
fixture_commit=$(python3 - <<'PY'
import json
from pathlib import Path
manifest = json.loads(Path("verification/corpus/semantic/v1/g1-02r-fixture-manifest.json").read_text())
first = manifest["cases"][0]["path"]
print(json.loads((Path("verification/corpus/semantic/v1") / first / "provenance.json").read_text())["fixtureCompiler"]["sourceCommit"])
PY
)
mkdir -p evidence-ci/g1-semantic-codec/g1-02r-fixture-a evidence-ci/g1-semantic-codec/g1-02r-fixture-b
python3 verification/fixture-author/compile_g1_02r_leaf_golden.py --root . --verify-independence
python3 verification/fixture-author/compile_g1_02r_leaf_golden.py --root . --source-commit "$fixture_commit" --output-root evidence-ci/g1-semantic-codec/g1-02r-fixture-a
python3 verification/fixture-author/compile_g1_02r_leaf_golden.py --root . --source-commit "$fixture_commit" --output-root evidence-ci/g1-semantic-codec/g1-02r-fixture-b
diff -ru verification/corpus/semantic/v1/g1-02r-fixture-manifest.json evidence-ci/g1-semantic-codec/g1-02r-fixture-a/g1-02r-fixture-manifest.json
diff -ru verification/corpus/semantic/v1/wire/g1-02r evidence-ci/g1-semantic-codec/g1-02r-fixture-a/wire/g1-02r
diff -ru evidence-ci/g1-semantic-codec/g1-02r-fixture-a evidence-ci/g1-semantic-codec/g1-02r-fixture-b
echo "::endgroup::"

echo "::group::Generate GT-G1-02R descriptor review artifact"
if git cat-file -e e7a0581706b4e4370fd397ccffef81aa84e48a27:schema/axiom/v1/descriptor/descriptor.lock.pb 2>/dev/null; then
  git show e7a0581706b4e4370fd397ccffef81aa84e48a27:schema/axiom/v1/descriptor/descriptor.lock.pb > evidence-ci/g1-semantic-codec/descriptor-before-refreeze.pb
else
  curl -fsSL --retry 4 https://raw.githubusercontent.com/Mostorm-Labs/axiom/e7a0581706b4e4370fd397ccffef81aa84e48a27/schema/axiom/v1/descriptor/descriptor.lock.pb -o evidence-ci/g1-semantic-codec/descriptor-before-refreeze.pb
fi
echo 'ca3d93f126d32f22d4972e8c019f16e7e6b41068a69db9cd09f9dbf2d5547239  evidence-ci/g1-semantic-codec/descriptor-before-refreeze.pb' | shasum -a 256 -c -
python3 verification/tools/descriptor_refreeze_diff.py \
  --before evidence-ci/g1-semantic-codec/descriptor-before-refreeze.pb \
  --after schema/axiom/v1/descriptor/descriptor.lock.pb \
  --authority-baseline e7a0581706b4e4370fd397ccffef81aa84e48a27 \
  --output evidence-ci/g1-semantic-codec/descriptor-refreeze-diff.json
echo "::endgroup::"

echo "::group::Run semantic contract and production differential checks"
python3 verification/tools/validate_semantic_contract.py --root . --protoc "$AXIOM_PROTOC"
CANVAS_SEMANTIC_GOLDEN_PROBE=out/g1-hosted/runtime/semantic/tools/canvas_semantic_golden_probe \
  python3 -m unittest verification.tests.test_semantic_bootstrap verification.tests.test_semantic_contract verification.tests.test_g1_semantic_differential verification.tests.test_codec_fixture_author verification.tests.test_g1_01r_evidence verification.tests.test_g1_02_evidence verification.tests.test_g1_02r_evidence verification.tests.test_g1_03_evidence verification.tests.test_g1_02r_leaf_fixture_author verification.tests.test_g1_02r_semantic_differential verification.tests.test_semantic_public_boundary -v
python3 verification/tools/run_g1_semantic_differential.py --root . --probe out/g1-hosted/runtime/semantic/tools/canvas_semantic_golden_probe --output evidence-ci/g1-semantic-codec/differential.json
grep -q '"status": "PASS"' evidence-ci/g1-semantic-codec/differential.json
cp evidence-ci/g1-semantic-codec/differential.json evidence-ci/g1-semantic-codec/bg-differential.json
python3 verification/tools/run_g1_02r_semantic_differential.py --root . --probe out/g1-hosted/runtime/semantic/tools/canvas_semantic_golden_probe --corpus verification/corpus/semantic/v1 --output evidence-ci/g1-semantic-codec/g1-02r-differential.json
grep -q '"status": "PASS"' evidence-ci/g1-semantic-codec/g1-02r-differential.json
echo "::endgroup::"

echo "::group::Generate historical GT-G1-02 codec Evidence"
generated_hash=$(shasum -a 256 evidence-ci/g1-semantic-codec/generated-code-sha256-a.txt | cut -d' ' -f1)
mkdir -p evidence-ci/g1-semantic-codec/gt-g1-02
cp evidence-ci/g1-semantic-codec/differential.json evidence-ci/g1-semantic-codec/gt-g1-02/differential.json
python3 verification/tools/generate_g1_02_evidence.py \
  --source-commit "$GITHUB_SHA" \
  --output-root evidence-ci/g1-semantic-codec/gt-g1-02 \
  --hosted-url "$GITHUB_SERVER_URL/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID" \
  --runtime-status PASS \
  --generated-code-sha256 "$generated_hash"
grep -q '"status": "PASS"' evidence-ci/g1-semantic-codec/gt-g1-02/summary.json
echo "::endgroup::"

echo "::group::Generate GT-G1-02R commit-bound refreeze Evidence"
generated_hash=$(shasum -a 256 evidence-ci/g1-semantic-codec/generated-code-sha256-a.txt | cut -d' ' -f1)
cat > evidence-ci/g1-semantic-codec/local-verification.json <<'JSON'
{
  "descriptorReproducibility": "PASS",
  "generatedCodeReproducibility": "PASS",
  "semanticCTest": "PASS",
  "g1_01r": "PASS",
  "g1_03": "PASS",
  "publicBoundary": "PASS",
  "fixtureDoubleBuild": "PASS"
}
JSON
python3 verification/tools/generate_g1_02r_evidence.py \
  --source-commit "$SOURCE_SHA" \
  --output-root evidence-ci/g1-semantic-codec \
  --hosted-url "$GITHUB_SERVER_URL/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID" \
  --hosted-head-sha "$SOURCE_SHA" \
  --hosted-status PASS \
  --generated-code-sha256 "$generated_hash"
grep -q '"status": "PASS"' evidence-ci/g1-semantic-codec/summary.json
echo "::endgroup::"
git diff --check

set -euo pipefail
cmake -S . -B out/g0-13-apple -G Ninja \
  -DAXIOM_BUILD_VERIFICATION=ON -DBUILD_TESTING=ON \
  -DCANVAS_BUILD_POC01=OFF -DCANVAS_BUILD_POC02=OFF \
  -DCANVAS_BUILD_POC03=OFF -DCANVAS_BUILD_POC05=OFF \
  -DCANVAS_BUILD_POC06=OFF -DCANVAS_BUILD_RF01=OFF
cmake --build out/g0-13-apple --parallel
python3 tools/ci/checked_ctest.py out/g0-13-apple platform
node verification/tools/generate_apple_adapter_evidence.mjs
python3 verification/tools/validate_workspace.py
python3 tools/check_docs.py
git diff --check
cd verification
node --test tests/apple_evidence.test.mjs

import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { resolve } from "node:path";
import { fileURLToPath } from "node:url";
import test from "node:test";

const repositoryRoot = resolve(fileURLToPath(new URL("../..", import.meta.url)));

test("Android instrumentation build declares ELF and APK 16 KB gates", async () => {
  const cmake = await readFile(
    resolve(repositoryRoot, "verification/native/platform/android/CMakeLists.txt"),
    "utf8",
  );
  const nativeRuntimeCmake = await readFile(
    resolve(repositoryRoot, "sdk/native/CMakeLists.txt"),
    "utf8",
  );
  const androidHost = await readFile(
    resolve(repositoryRoot, "sdk/android/CMakeLists.txt"), "utf8",
  );
  const rnAdapter = await readFile(
    resolve(repositoryRoot, "sdk/react-native/android/build.gradle"), "utf8",
  );
  const gradle = await readFile(
    resolve(
      repositoryRoot,
      "verification/native/platform/android/instrumentation/app/build.gradle.kts",
    ),
    "utf8",
  );
  const workflow = await readFile(
    resolve(repositoryRoot, ".github/workflows/g0-platform-adapters.yml"),
    "utf8",
  );

  assert.match(cmake, /-z,max-page-size=16384/);
  assert.match(cmake, /-z,common-page-size=16384/);
  assert.match(nativeRuntimeCmake, /if\(ANDROID\)[\s\S]*target_link_options\(axiom_native[\s\S]*-z,max-page-size=16384/);
  assert.match(nativeRuntimeCmake, /if\(ANDROID\)[\s\S]*target_link_options\(axiom_native[\s\S]*-z,common-page-size=16384/);
  // The JNI library is linked independently of the runtime and installed in both hosts.
  const jniOptions = androidHost.match(/target_link_options\(axiom_android_jni\b[^)]*\)/)?.[0] ?? "";
  assert.match(jniOptions, /-z,max-page-size=16384/);
  assert.match(jniOptions, /-z,common-page-size=16384/);
  assert.match(rnAdapter, /apply from: new File\(axiomHostDir, 'host.gradle'\)/);
  assert.match(gradle, /useLegacyPackaging\s*=\s*false/);
  assert.match(workflow, /"\$ZIPALIGN"\s+-c\s+-P\s+16\s+-v\s+4/);
  assert.match(workflow, /app-debug\.apk/);
  assert.match(workflow, /app-debug-androidTest\.apk/);
  assert.match(workflow, /out\/g0-12-android-alignment/);
  assert.match(workflow, /sha256sum/);
  assert.match(workflow, /test\s+-e\s+\/dev\/kvm/);
  assert.match(workflow, /chmod\s+a\+rw\s+\/dev\/kvm/);
  assert.match(workflow, /test\s+-r\s+\/dev\/kvm/);
  assert.match(workflow, /test\s+-w\s+\/dev\/kvm/);
  const instrumentationScript = workflow.match(/script:\s*\|\n((?:\s{12}.*\n?)+)/)?.[1];
  assert.ok(instrumentationScript, "emulator action must define a script");
  const executableLines = instrumentationScript
    .split("\n")
    .map((line) => line.trim())
    .filter(Boolean);
  assert.equal(executableLines.length, 1, "emulator action script must not depend on sh multiline continuation");
  assert.ok(executableLines[0].startsWith(
    "if [ \"${{ github.event_name == 'pull_request' && contains(fromJSON(env.PR_TARGETS), 'jni') }}\" = true ]; " +
      'then python3 -m tools.ci.android_preview run "$RUNNER_TEMP/preview-$GITHUB_RUN_ID-$GITHUB_RUN_ATTEMPT" && ' +
      "python3 -m tools.ci.target_checks emulator; fi && python3 verification/tools/run_android_instrumentation.py ",
  ), "selected preview and JNI probes must succeed before instrumentation can run");
  assert.match(executableLines[0], /python3 verification\/tools\/run_android_instrumentation\.py --app-apk/);
  assert.match(executableLines[0], /&& env AXIOM_EVIDENCE_SOURCE_COMMIT=/);
  assert.equal(workflow.split("  apple-host:")[0].match(/npm run build\b/g)?.length, 1);
  assert.match(workflow, /node --test packages\/platform-harness-android\/test\/\*\.test\.mjs/);
});

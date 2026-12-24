// G0 wiring only. Native correctness runs independently in SDK and adapter jobs.
import assert from "node:assert/strict";
import {readFile, writeFile} from "node:fs/promises";
import {join} from "node:path";
import {validatePlatformSeed} from "./validate_platform_scenarios.mjs";

const [adapter, dir] = process.argv.slice(2);
const read = async name => JSON.parse(await readFile(join(dir, name), "utf8"));
const profile = await read("profile.json");
const corpus = await validatePlatformSeed({suiteFile: "verification/platform/v1/suites/platform-seed-v0.1.json"});
const scenarios = corpus.scenarios.filter(s => s.targets.some(t => t.platformFamily === profile.platformFamily));
assert.ok(scenarios.length > 0);
for (const capability of ["semantic.projection.capture", "surface.generation", "metrics.generation"]) {
  assert.ok(profile.capabilities.includes(capability), capability);
}
if (adapter === "windows") {
  assert.equal(profile.platformFamily, "WINDOWS");
  assert.equal(profile.realization.backend, "D3D12");
  assert.equal(profile.realization.surface, "DXGI_SWAPCHAIN");
  assert.equal(profile.realization.host, "WIN32_NATIVE");
} else {
  const summary = await read("summary.json");
  assert.equal(summary.adapter, adapter);
  assert.equal(summary.corpusDigest, corpus.digest);
  assert.equal(summary.applicableCount, scenarios.length);
  for (const scenario of scenarios) {
    const fact = await read("observations/" + scenario.id + ".json");
    assert.equal(fact.scenarioId, scenario.id);
    assert.equal(fact.profileId, profile.profileId);
    assert.equal(fact.platformFamily, profile.platformFamily);
    assert.equal(fact.terminal.state, "OBSERVED");
  }
}
await writeFile(join(dir, "wiring.json"), JSON.stringify({
  adapter, corpusDigest: corpus.digest, scenarios: scenarios.map(s => s.id),
  scope: adapter === "windows" ? "profile-contract" : "observation-wiring"
}));

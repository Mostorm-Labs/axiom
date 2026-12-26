import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const tempRoot = await fs.mkdtemp(path.join(os.tmpdir(), 'axiom-startup-unit-'));

const ARTIFACT_DECODED = 14_400_000;
const ARTIFACT_SHA256 = 'a'.repeat(64);
const UNKNOWN_TRANSFER = {source: 'unknown', loadedBytes: null, totalBytes: null};
const CACHE_TRANSFER = {source: 'cache', loadedBytes: 0, totalBytes: 0};

// Stage the real sdk/web/axiom.mjs alongside a minimal stub Emscripten loader so
// every test exercises the real createRuntime() startup observer path in Node.
async function stageTestSdk(dir) {
  await fs.mkdir(path.join(dir, 'internal'), {recursive: true});
  await fs.mkdir(path.join(dir, 'api/internal'), {recursive: true});

  await fs.cp(path.join(repoRoot, 'sdk/api'), path.join(dir, 'api'), {recursive: true});

  let webEntry = await fs.readFile(path.join(repoRoot, 'sdk/web/axiom.mjs'), 'utf8');
  webEntry = webEntry.replaceAll("'../api/", "'./api/");
  await fs.writeFile(path.join(dir, 'axiom.mjs'), webEntry, 'utf8');

  let anchor = await fs.readFile(path.join(repoRoot, 'sdk/web/internal/anchor-layer.mjs'), 'utf8');
  anchor = anchor.replaceAll("'../../api/", "'../api/");
  await fs.writeFile(path.join(dir, 'internal/anchor-layer.mjs'), anchor, 'utf8');
  await fs.copyFile(
    path.join(repoRoot, 'sdk/web/internal/cpu-worker-owner.mjs'),
    path.join(dir, 'internal/cpu-worker-owner.mjs'),
  );

  await fs.writeFile(path.join(dir, 'internal/axiom.mjs'), `
export const wasmArtifact = Object.freeze({
  decodedBytes: ${ARTIFACT_DECODED},
  sha256: '${ARTIFACT_SHA256}',
});

export default async function factory(moduleArg = {}) {
  const url = moduleArg.locateFile('axiom.wasm');
  const Module = moduleArg;
  ${await fs.readFile(path.join(repoRoot, 'sdk/web/internal/observe-fetch.js'), 'utf8')}
  const hooks = globalThis.__axiomStartupTestHooks;
  const attempt = async () => {
    const response = await fetch(url);
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const reader = response.body.getReader();
    while (true) {
      const {done} = await reader.read();
      if (done) break;
    }
  };
  try {
    await attempt();
  } catch (error) {
    if (hooks?.allowRetry) {
      await attempt();
    } else {
      throw error;
    }
  }
  if (hooks?.compileDelayMs) {
    await new Promise(resolve => setTimeout(resolve, hooks.compileDelayMs));
  }
  // Stop right after factory() settles by returning an incompatible module stub so
  // createRuntime() cleans up cleanly without needing WebGL2 or full engine bindings.
  return {};
}
`, 'utf8');
}

function installMinimalDom() {
  class FakeElement {
    constructor(tag = 'div') {
      this.tagName = tag.toUpperCase();
      this.children = [];
      this.style = {position: '', overflow: ''};
      this.id = '';
    }
    append(...nodes) {
      for (const node of nodes) {
        node._parent = this;
        this.children.push(node);
      }
    }
    remove() {
      if (!this._parent) return;
      const index = this._parent.children.indexOf(this);
      if (index >= 0) this._parent.children.splice(index, 1);
      this._parent = null;
    }
    removeEventListener() {}
  }
  globalThis.HTMLElement = FakeElement;
  globalThis.document = {createElement: tag => new FakeElement(tag)};
  globalThis.getComputedStyle = () => ({position: 'relative'});
  globalThis.cancelAnimationFrame = () => {};
  return () => new FakeElement('div');
}

function makeFakeResponse({chunks, status = 200, type = 'basic', headers = {}, failAfterChunks = null}) {
  const headerMap = new Headers(headers);
  let index = 0;
  const body = new ReadableStream({
    async pull(controller) {
      if (failAfterChunks !== null && index >= failAfterChunks) {
        controller.error(new TypeError('network stream truncated'));
        return;
      }
      if (index >= chunks.length) {
        controller.close();
        return;
      }
      const chunkSpec = chunks[index++];
      if (chunkSpec.delayMs) await new Promise(resolve => setTimeout(resolve, chunkSpec.delayMs));
      if (chunkSpec.beforeEnqueue) chunkSpec.beforeEnqueue();
      controller.enqueue(new Uint8Array(chunkSpec.bytes));
      if (chunkSpec.afterEnqueue) chunkSpec.afterEnqueue();
    },
  });
  return {
    ok: status >= 200 && status < 300,
    status,
    statusText: status === 200 ? 'OK' : 'ERR',
    type,
    headers: headerMap,
    body,
  };
}

class FakePerformanceHarness {
  constructor() {
    this.entries = [];
    this.observers = new Set();
    this.origPerformance = globalThis.performance;
    this.origObserver = globalThis.PerformanceObserver;
    const harness = this;
    globalThis.performance = {
      now: () => harness.origPerformance.now(),
      getEntriesByName: (name, type) => harness.entries.filter(
        entry => entry.name === name && (!type || entry.entryType === type),
      ),
    };
    globalThis.PerformanceObserver = class FakePerformanceObserver {
      constructor(callback) {
        this._callback = callback;
        this._active = false;
      }
      observe() {
        this._active = true;
        harness.observers.add(this);
      }
      disconnect() {
        this._active = false;
        harness.observers.delete(this);
      }
      _deliver(entry) {
        if (!this._active) return;
        this._callback({getEntries: () => [entry]});
      }
    };
  }
  pushEntry(entry) {
    const full = {entryType: 'resource', initiatorType: 'fetch', startTime: performance.now(), workerStart: 0, ...entry};
    this.entries.push(full);
    for (const observer of [...this.observers]) observer._deliver(full);
    return full;
  }
  restore() {
    globalThis.performance = this.origPerformance;
    globalThis.PerformanceObserver = this.origObserver;
  }
}

let createRuntime;
const origFetch = globalThis.fetch;
const makeMount = installMinimalDom();

try {
  await stageTestSdk(tempRoot);
  ({createRuntime} = await import(pathToFileURL(path.join(tempRoot, 'axiom.mjs')).href));

  async function runScenario({
    name,
    fetchHandler,
    allowRetry = false,
    compileDelayMs = 0,
    mutateEvents = false,
    disablePerformanceObserver = false,
  }) {
    const harness = new FakePerformanceHarness();
    if (disablePerformanceObserver) globalThis.PerformanceObserver = undefined;
    globalThis.__axiomStartupTestHooks = {allowRetry, compileDelayMs};
    const events = [];
    const errors = [];
    let settled = false;
    let eventsAfterSettlement = 0;
    const baseURL = `https://example.test/scenarios/${name}/`;
    const wasmURL = `${baseURL}axiom.wasm`;
    globalThis.fetch = url => fetchHandler(url, harness, wasmURL);
    const mount = makeMount();
    let rejection = null;
    try {
      await createRuntime({
        mount,
        assetBaseURL: baseURL,
        onError: error => errors.push(error.code),
        onStartupProgress(event) {
          if (settled) eventsAfterSettlement++;
          events.push(structuredClone(event));
          if (mutateEvents && event.phase === 'loading') {
            event.decoded.loadedBytes = -999;
            event.decoded.totalBytes = -999;
            event.transfer.source = 'cache';
            event.transfer.loadedBytes = 0;
            event.transfer.totalBytes = 0;
          }
        },
      });
    } catch (error) {
      rejection = error;
    } finally {
      settled = true;
      await new Promise(resolve => setTimeout(resolve, 60));
      harness.restore();
      globalThis.fetch = origFetch;
      delete globalThis.__axiomStartupTestHooks;
    }
    assert.equal(eventsAfterSettlement, 0, `${name}: no events may fire after createRuntime settles`);
    return {events, errors, rejection, wasmURL};
  }

  // 1. Cold network gzip with matched SHA-256: decoded vs transfer stay cleanly separated,
  //    mid-stream transfer is always unknown (never estimated), final transfer excludes HTTP headers.
  {
    const {events, rejection} = await runScenario({
      name: 'gzip-network',
      mutateEvents: true,
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {
          'Content-Type': 'application/wasm',
          'Content-Encoding': 'gzip',
          'Content-Length': '5500000',
          'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256,
        },
        chunks: [
          {bytes: 4_000_000},
          {bytes: 4_000_000, delayMs: 60},
          {
            bytes: 6_400_000,
            delayMs: 60,
            afterEnqueue: () => harness.pushEntry({
              name: url,
              transferSize: 5_500_300,
              encodedBodySize: 5_500_000,
              decodedBodySize: ARTIFACT_DECODED,
              deliveryType: '',
              responseStatus: 200,
            }),
          },
        ],
      })),
    });
    assert.equal(rejection?.code, 'INCOMPATIBLE_ENGINE');
    assert.equal(events.at(-1).phase, 'initializing');
    const loadings = events.slice(0, -1);
    assert.equal(loadings.length, 3);
    assert.deepEqual(loadings[0], {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: 4_000_000, totalBytes: ARTIFACT_DECODED},
      transfer: UNKNOWN_TRANSFER,
    });
    assert.deepEqual(loadings[1], {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: 8_000_000, totalBytes: ARTIFACT_DECODED},
      transfer: UNKNOWN_TRANSFER,
    });
    assert.deepEqual(loadings[2], {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: ARTIFACT_DECODED, totalBytes: ARTIFACT_DECODED},
      transfer: {source: 'network', loadedBytes: 5_500_000, totalBytes: 5_500_000},
    });
  }

  // 2. Cold network uncompressed (identity): still reports unknown mid-stream (cannot confirm
  //    network from Content-Length alone), then reports confirmed network bytes at completion.
  {
    const total = 100_000;
    const {events} = await runScenario({
      name: 'identity-network',
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'Content-Length': String(total)},
        chunks: [
          {bytes: 40_000},
          {
            bytes: 60_000,
            delayMs: 60,
            afterEnqueue: () => harness.pushEntry({
              name: url,
              transferSize: total + 300,
              encodedBodySize: total,
              decodedBodySize: total,
              deliveryType: '',
              responseStatus: 200,
            }),
          },
        ],
      })),
    });
    const loadings = events.slice(0, -1);
    assert.deepEqual(loadings[0].transfer, UNKNOWN_TRANSFER);
    assert.deepEqual(loadings.at(-1), {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: total, totalBytes: total},
      transfer: {source: 'network', loadedBytes: total, totalBytes: total},
    });
    assert.equal(events.at(-1).phase, 'initializing');
  }

  // 3. Unknown decoded total where last chunk already emitted loadedBytes === finalBytes:
  //    EOF MUST still publish the resolved transfer without dropping it, keeping decoded monotonic.
  {
    const decoded = 500_000;
    const {events} = await runScenario({
      name: 'unmatched-gzip-eof-transfer-update',
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'Content-Encoding': 'gzip', 'Content-Length': '120000'},
        chunks: [
          {bytes: 200_000},
          {
            bytes: 300_000,
            delayMs: 60, // ensures this chunk is NOT throttled, so it emits loadedBytes === 500_000 before EOF
            afterEnqueue: () => harness.pushEntry({
              name: url,
              transferSize: 120_300,
              encodedBodySize: 120_000,
              decodedBodySize: decoded,
              deliveryType: '',
              responseStatus: 200,
            }),
          },
        ],
      })),
    });
    const loadings = events.slice(0, -1);
    assert.equal(loadings.length, 3);
    assert.deepEqual(loadings[1], {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: decoded, totalBytes: null},
      transfer: UNKNOWN_TRANSFER,
    });
    assert.deepEqual(loadings[2], {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: decoded, totalBytes: null},
      transfer: {source: 'network', loadedBytes: 120_000, totalBytes: 120_000},
    });
  }

  // 4. Direct cache hit (modern deliveryType: 'cache' AND legacy without deliveryType).
  for (const [caseName, deliveryType] of [['cache-modern', 'cache'], ['cache-legacy', undefined]]) {
    const {events} = await runScenario({
      name: caseName,
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {
          'Content-Type': 'application/wasm',
          'Content-Encoding': 'gzip',
          'Content-Length': '5500000',
          'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256,
        },
        chunks: [{
          bytes: ARTIFACT_DECODED,
          afterEnqueue: () => harness.pushEntry({
            name: url,
            transferSize: 0,
            encodedBodySize: 5_500_000,
            decodedBodySize: ARTIFACT_DECODED,
            deliveryType,
            responseStatus: 200,
          }),
        }],
      })),
    });
    const finalLoading = events.at(-2);
    assert.deepEqual(finalLoading.decoded, {loadedBytes: ARTIFACT_DECODED, totalBytes: ARTIFACT_DECODED});
    assert.deepEqual(finalLoading.transfer, CACHE_TRANSFER, `${caseName}: must report 0-byte cache transfer`);
  }

  // 5. 304 Not Modified revalidation variants:
  //    (a) Chrome shape: deliveryType 'cache', transferSize 300, responseStatus 200
  //    (b) Legacy Safari shape: deliveryType undefined, transferSize 300 < encodedBodySize, responseStatus 200
  //    (c) Explicit responseStatus 304 even with tiny payload where transferSize >= encodedBodySize
  for (const [caseName, entryPatch, decoded] of [
    ['304-chrome', {deliveryType: 'cache', transferSize: 300, encodedBodySize: 5_500_000, responseStatus: 200}, ARTIFACT_DECODED],
    ['304-legacy', {deliveryType: undefined, transferSize: 300, encodedBodySize: 5_500_000, responseStatus: 200}, ARTIFACT_DECODED],
    ['304-status', {deliveryType: '', transferSize: 300, encodedBodySize: 128, responseStatus: 304}, 256],
  ]) {
    const {events} = await runScenario({
      name: caseName,
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'Content-Encoding': 'gzip', 'Content-Length': String(entryPatch.encodedBodySize)},
        chunks: [{
          bytes: decoded,
          afterEnqueue: () => harness.pushEntry({name: url, decodedBodySize: decoded, ...entryPatch}),
        }],
      })),
    });
    const finalLoading = events.at(-2);
    assert.equal(finalLoading.decoded.loadedBytes, decoded);
    assert.deepEqual(finalLoading.transfer, CACHE_TRANSFER, `${caseName}: 304 must report cache {0, 0}`);
  }

  // 6. Unknown source cases — MUST report {source: 'unknown', loadedBytes: null, totalBytes: null}, NEVER 0.
  for (const [caseName, responseType, entry] of [
    ['cors-no-tao', 'cors', {transferSize: 0, encodedBodySize: 0, decodedBodySize: 0, deliveryType: '', responseStatus: 200}],
    ['service-worker', 'basic', {workerStart: 12.5, transferSize: 0, encodedBodySize: 5_500_000, decodedBodySize: ARTIFACT_DECODED, deliveryType: '', responseStatus: 200}],
    ['prefetch-delivery', 'basic', {transferSize: 5_500_300, encodedBodySize: 5_500_000, decodedBodySize: ARTIFACT_DECODED, deliveryType: 'navigational-prefetch', responseStatus: 200}],
  ]) {
    const {events} = await runScenario({
      name: caseName,
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: responseType,
        headers: {
          'Content-Type': 'application/wasm',
          'Content-Encoding': 'gzip',
          'Content-Length': '5500000',
          'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256,
        },
        chunks: [{
          bytes: ARTIFACT_DECODED,
          afterEnqueue: () => harness.pushEntry({name: url, ...entry}),
        }],
      })),
    });
    const finalLoading = events.at(-2);
    assert.deepEqual(finalLoading.decoded, {loadedBytes: ARTIFACT_DECODED, totalBytes: ARTIFACT_DECODED});
    assert.deepEqual(finalLoading.transfer, UNKNOWN_TRANSFER, `${caseName}: must report unknown, never 0`);
  }

  // 7. Custom fetch / Node without any Resource Timing entry: flush() emits final loading + initializing
  //    before createRuntime() settles, with transfer: unknown and zero late events.
  {
    const {events} = await runScenario({
      name: 'no-resource-timing',
      fetchHandler: () => Promise.resolve(makeFakeResponse({
        type: 'default',
        headers: {'Content-Type': 'application/wasm', 'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256},
        chunks: [{bytes: 4_000_000}, {bytes: 10_400_000}],
      })),
    });
    assert.equal(events.at(-1).phase, 'initializing');
    assert.deepEqual(events.at(-2), {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: ARTIFACT_DECODED, totalBytes: ARTIFACT_DECODED},
      transfer: UNKNOWN_TRANSFER,
    });
  }

  // Resource Timing starts inside fetch. Returning the promise can take more
  // than the stale-entry tolerance on a busy machine, even for one request.
  {
    let calls = 0;
    const {events} = await runScenario({
      name: 'gzip-slow-fetch-return',
      fetchHandler: (url, harness) => {
        calls++;
        const startTime = performance.now();
        const now = performance.now;
        performance.now = () => now() + 12;
        return Promise.resolve(makeFakeResponse({
          type: 'basic',
          headers: {'Content-Type': 'application/wasm', 'Content-Encoding': 'gzip',
                    'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256},
          chunks: [{bytes: ARTIFACT_DECODED, afterEnqueue: () => harness.pushEntry({
            name: url, startTime, encodedBodySize: 4_200_000, transferSize: 4_200_300,
            decodedBodySize: ARTIFACT_DECODED, responseStatus: 200,
          })}],
        }));
      },
    });
    assert.equal(calls, 1);
    assert.deepEqual(events.at(-2).transfer, {source: 'network', loadedBytes: 4_200_000, totalBytes: 4_200_000});
  }

  // 8. Delayed PerformanceObserver delivery (entry arrives 10ms AFTER EOF while compiling).
  {
    const {events} = await runScenario({
      name: 'delayed-performance-observer',
      compileDelayMs: 0,
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {
          'Content-Type': 'application/wasm',
          'Content-Encoding': 'br',
          'Content-Length': '4200000',
          'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256,
        },
        chunks: [{
          bytes: ARTIFACT_DECODED,
          afterEnqueue: () => setTimeout(() => harness.pushEntry({
            name: url,
            transferSize: 4_200_300,
            encodedBodySize: 4_200_000,
            decodedBodySize: ARTIFACT_DECODED,
            deliveryType: '',
            responseStatus: 200,
          }), 10),
        }],
      })),
    });
    assert.equal(events.at(-1).phase, 'initializing');
    assert.deepEqual(events.at(-2).transfer, {source: 'network', loadedBytes: 4_200_000, totalBytes: 4_200_000});
  }

  // 9. Ambiguous concurrent Resource Timing entries (one network, one cache) -> unknown, never guess.
  {
    const {events} = await runScenario({
      name: 'ambiguous-entries',
      fetchHandler: (url, harness) => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'X-Axiom-Wasm-SHA256': ARTIFACT_SHA256},
        chunks: [{
          bytes: ARTIFACT_DECODED,
          afterEnqueue: () => {
            harness.pushEntry({
              name: url, transferSize: 5_500_300, encodedBodySize: 5_500_000,
              decodedBodySize: ARTIFACT_DECODED, deliveryType: '', responseStatus: 200,
            });
            harness.pushEntry({
              name: url, transferSize: 0, encodedBodySize: 5_500_000,
              decodedBodySize: ARTIFACT_DECODED, deliveryType: 'cache', responseStatus: 200,
            });
          },
        }],
      })),
    });
    assert.deepEqual(events.at(-2).transfer, UNKNOWN_TRANSFER);
  }

  // 10. Retry after truncated attempt 1: decoded remains monotonic, attempt 1's truncated entry is ignored.
  {
    let call = 0;
    const {events} = await runScenario({
      name: 'retry-monotonic',
      allowRetry: true,
      fetchHandler: (url, harness) => {
        ++call;
        if (call === 1) {
          return Promise.resolve(makeFakeResponse({
            type: 'basic',
            headers: {'Content-Type': 'application/wasm', 'Content-Length': '1000000'},
            chunks: [{
              bytes: 600_000,
              afterEnqueue: () => harness.pushEntry({
                name: url, transferSize: 600_300, encodedBodySize: 600_000,
                decodedBodySize: 600_000, deliveryType: '', responseStatus: 200,
              }),
            }],
            failAfterChunks: 1,
          }));
        }
        return Promise.resolve(makeFakeResponse({
          type: 'basic',
          headers: {'Content-Type': 'application/wasm', 'Content-Length': '1000000'},
          chunks: [
            {bytes: 300_000},
            {bytes: 400_000, delayMs: 60},
            {
              bytes: 300_000,
              delayMs: 60,
              afterEnqueue: () => harness.pushEntry({
                name: url, transferSize: 1_000_300, encodedBodySize: 1_000_000,
                decodedBodySize: 1_000_000, deliveryType: '', responseStatus: 200,
              }),
            },
          ],
        }));
      },
    });
    assert.equal(call, 2);
    const loadings = events.slice(0, -1);
    for (let i = 1; i < loadings.length; ++i) {
      assert.ok(loadings[i].decoded.loadedBytes >= loadings[i - 1].decoded.loadedBytes, 'retry decoded bytes stay monotonic');
    }
    assert.deepEqual(loadings.at(-1), {
      phase: 'loading', asset: 'axiom.wasm',
      decoded: {loadedBytes: 1_000_000, totalBytes: 1_000_000},
      transfer: {source: 'network', loadedBytes: 1_000_000, totalBytes: 1_000_000},
    });
    assert.equal(events.at(-1).phase, 'initializing');
  }

  // 11. Unrecovered stream error MUST NOT emit phase: 'initializing'.
  {
    const {events, rejection} = await runScenario({
      name: 'truncated-no-init',
      fetchHandler: () => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'Content-Length': '1000000'},
        chunks: [{bytes: 250_000}],
        failAfterChunks: 1,
      })),
    });
    assert.ok(rejection instanceof Error);
    assert.ok(events.some(event => event.phase === 'loading'));
    assert.ok(events.every(event => event.phase !== 'initializing'), 'failed read must never emit initializing');
    assert.ok(events.every(event => event.transfer.source === 'unknown' && event.transfer.loadedBytes === null));
  }

  // 12. Decoded bytes exceeding Content-Length degrades decoded.totalBytes to null.
  {
    const {events} = await runScenario({
      name: 'decoded-exceeds-header',
      disablePerformanceObserver: true,
      fetchHandler: () => Promise.resolve(makeFakeResponse({
        type: 'basic',
        headers: {'Content-Type': 'application/wasm', 'Content-Length': '1000'},
        chunks: [{bytes: 600}, {bytes: 800, delayMs: 60}],
      })),
    });
    const loadings = events.slice(0, -1);
    assert.equal(loadings[0].decoded.totalBytes, 1000);
    assert.equal(loadings.at(-1).decoded.loadedBytes, 1400);
    assert.equal(loadings.at(-1).decoded.totalBytes, null);
    assert.deepEqual(loadings.at(-1).transfer, UNKNOWN_TRANSFER);
  }

  console.log('Web SDK startup progress unit regression tests PASS (13 suites)');
} finally {
  await fs.rm(tempRoot, {recursive: true, force: true});
}

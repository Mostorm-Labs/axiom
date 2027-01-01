// node verification/runners/g5/web_staged_erase.mjs <baseline Web SDK> <candidate Web SDK>
// Pixel checks are deliberately separate from uninstrumented performance runs.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

const [baseline, candidate] = process.argv.slice(2);
assert.ok(baseline && candidate, 'supply baseline and candidate SDK directories');
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
async function pageFor(root) {
  const page = await browser.newPage({viewport: {width: 800, height: 480}, deviceScaleFactor: 1.5});
  const dir = path.resolve(root);
  await page.route('http://localhost/**', route => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/') return route.fulfill({contentType: 'text/html',
      body: '<body style="margin:0"><main style="width:100vw;height:100vh"></main>'});
    if (name === '/read.mjs') return route.fulfill({contentType: 'text/javascript',
      path: fileURLToPath(new URL('./webgl_target_readback.mjs', import.meta.url))});
    const file = path.resolve(dir, '.' + name);
    if (!file.startsWith(dir + path.sep) || name === '/favicon.ico') return route.abort();
    return route.fulfill({path: file, contentType: name.endsWith('.wasm') ? 'application/wasm' : 'text/javascript'});
  });
  await page.goto('http://localhost/');
  return page;
}

async function run(root, profile, restore, stage) {
  const page = await pageFor(root);
  try {
    return await page.evaluate(async ({profile, restore, stage}) => {
      const {createRuntime} = await import('/axiom.mjs');
      const {readWebGLTarget} = await import('/read.mjs');
      const errors = [], hashes = {}, observations = [];
      // A restored document can start with both generations at zero.
      // Require the first real presentation before reading those pixels.
      let presented = false;
      const sdk = await createRuntime({
        onFrame: frame => { if (frame.presented) presented = true; },
        documentId: 'e53743c597c44178b80fe33cd0bda187',
        mount: document.querySelector('main'), permission: 'localSingleUser',
        onError: error => errors.push(error.code),
        ...(profile ? {diagnostics: {cacheProfile: profile}} : {}),
        ...(restore ? {restore: {bytes: Uint8Array.from(atob(restore.data), c => c.charCodeAt(0)),
          metadata: restore.metadata}} : {})
      });
      const build = sdk.readBuildInfo();
      const gl = sdk.canvas.getContext('webgl2');
      const extension = gl.getExtension('WEBGL_debug_renderer_info');
      const backend = gl.getParameter(extension?.UNMASKED_RENDERER_WEBGL ?? gl.RENDERER);
      const frame = () => new Promise(requestAnimationFrame);
      const settle = async visit => {
        for (let i = 0; i < 1200; ++i) {
          await frame();
          const s = sdk.readState();
          visit?.(s);
          if (presented && !s.activeContacts && !s.pending.intents.length && s.lastCommit.presentedGeneration === s.generation)
            return s;
        }
        throw Error('Presentation did not catch up');
      };
      const pixels = () => {
        const {bytes, width, height, metadata} = readWebGLTarget(sdk.canvas, {role: 'canonical'});
        if (!bytes || width !== 1200 || height !== 720) throw Error(JSON.stringify(metadata));
        const point = (x, y) => {
          const start = 4 * (y * 1.5 * width + x * 1.5);
          return Array.from(bytes.slice(start, start + 4)).join(',');
        };
        return {bytes, paper: point(12, 12), far: point(640, 100), resumed: point(240, 360),
          cuts: [110, 190, 290, 390, 470].map(x => point(x, 100))};
      };
      const capture = async name => {
        await settle();
        const {bytes, ...probes} = pixels();
        if (!bytes[3]) throw Error('Missing opaque paper on the canonical target');
        hashes[name] = Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes)),
          n => n.toString(16).padStart(2, '0')).join('');
        return probes;
      };
      if (stage === 'restore') {
        await capture('restored');
        await sdk.close();
        return {hashes, errors};
      }
      const brushes = [['round-handdrawn', 7], ['highlighter-compact-v1', 1], ['fountain-pen-v1', 10],
        ['crayon-wax-v1', 8], ['chalk-compact-v1', 6], ['pencil-compact-v1', 4], ['watercolor-lite-v1', 4]];
      // Synthetic pen events have no OS pointer to capture. Dispatch the
      // complete gesture at the SDK canvas, including its actual Up event.
      sdk.canvas.setPointerCapture = sdk.canvas.releasePointerCapture = () => {};
      let time = 10000;
      const stroke = points => {
        for (const [i, [x, y]] of points.entries()) {
          const first = !i, last = i === points.length - 1;
          const event = new PointerEvent(first ? 'pointerdown' : last ? 'pointerup' : 'pointermove', {
            pointerId: 31, pointerType: 'pen', isPrimary: true, pressure: .5, clientX: x, clientY: y,
            button: first || last ? 0 : -1, buttons: last ? 0 : 1, bubbles: true, cancelable: true
          });
          Object.defineProperty(event, 'timeStamp', {value: time += 8});
          sdk.canvas.dispatchEvent(event);
        }
      };
      const row = (y, i = 0) => stroke(Array.from({length: 13}, (_, j) =>
        [40 + 56 * j, y + (i ? 10 * Math.sin(.5 * j + i) : 0)]));
      // A full-height sweep can exceed the low profile's CPU intent
      // capacity before the third Up. Keep four successful operations
      // in both profiles and verify their actual generation increments.
      const cut = x => Array.from({length: 10}, (_, i) => [x, 32 + i * (profile ? 18 : 32)]);
      const select = async k => {
        await sdk.selectTool('ink');
        await sdk.selectBrush(...brushes[k]);
        await sdk.setInk({size: 12, opacity: k === 6 ? .8 : .45, color: k % 2 ? [1,0,0,1] : [0,0,1,1]});
      };
      const snapshotNow = async () => {
        const checkpoint = {documentRevision: '1', recoveryFrontier: [8,1,16,1,24,1]};
        const saved = await sdk.captureSnapshot({...checkpoint, generation: sdk.readState().generation});
        let data = '';
        for (let i = 0; i < saved.bytes.length; i += 4096)
          data += String.fromCharCode(...saved.bytes.subarray(i, i + 4096));
        return {data: btoa(data), metadata: {...checkpoint, checkpointDigest: saved.checkpointDigest,
          resourceBinding: '1'}};
      };
      if (stage === 'seed') {
        // 540 V4 contours exceed the default 512-entry body budget.
        for (let i = 0; i < 1260; ++i) {
          const deadline = performance.now() + 30000;
          while (sdk.readState().pending.intents.length) {
            if (performance.now() >= deadline) throw Error('Ink did not commit');
            await frame();
          }
          await select(i % 7);
          row(140 + (i % 21) * 7, i % 7 < 3 ? 0 : i % 32);
          if (i % 4 === 3) await frame();
        }
        await settle();
        await sdk.createShape({kind: 'rectangle', bounds: {x: 540, y: 320, width: 100, height: 80}});
        await settle();
        await sdk.createTextObject({x: 500, y: 420, width: 180, content: 'Mixed board'});
        await settle();
        await select(0);
        row(100);
        await settle();
        const initial = await snapshotNow();
        await sdk.close();
        return {initial, errors};
      }
      const before = await capture('original');
      if (sdk.readState().objects !== 1263) throw Error('Incomplete mixed board');
      await sdk.selectTool('partialEraser');
      await sdk.setEraser({mode: 2, diameter: 28});
      stroke(cut(110));
      const first = await capture('first');
      const start = sdk.readState();
      const t0 = performance.now();
      for (const x of [190, 290, 390]) stroke(cut(x));
      await sdk.selectTool('ink');
      await sdk.selectBrush(...brushes[0]);
      row(360);
      const queued = sdk.readState().pending.intents.length;
      const end = await settle(s => {
        const {paper, cuts, resumed} = pixels();
        observations.push({at: performance.now() - t0,
          lag: Number(BigInt(s.generation) - BigInt(s.lastCommit.presentedGeneration)),
          pending: s.pending.intents.length, cuts: cuts.slice(1, 4).map(c => c === paper),
          resumed: resumed !== paper});
      });
      const resumed = await capture('resumed');
      await sdk.undo();
      const undone = await capture('undone');
      await sdk.redo();
      await capture('redone');
      await sdk.selectTool('partialEraser');
      stroke([...cut(470), ...cut(470).reverse(), ...cut(470)]);
      const held = await capture('held');
      await sdk.undo();
      await capture('undoHeld');
      await sdk.redo();
      await capture('redoHeld');
      const snapshot = await snapshotNow();
      await sdk.close();
      return {sha: build.sourceRevision, version: build.sdkVersion, backend, hashes, snapshot, errors,
        queued, observations, before, first, resumed, undone, held,
        commits: Number(BigInt(end.generation) - BigInt(start.generation))};
    }, {profile, restore, stage});
  } finally {
    await page.close();
  }
}
async function check(root, profile, initial) {
  const r = await run(root, profile, initial, 'exercise');
  const restored = await run(root, profile, r.snapshot, 'restore');
  delete r.snapshot;
  console.log(JSON.stringify({profile, ...r, restored}));
  assert.deepEqual(r.errors, []);
  assert.deepEqual(restored.errors, []);
  assert.equal(r.queued, 4);
  assert.equal(r.commits, 4);
  assert.ok(r.observations.some(v => v.pending === 0 && v.lag === 4));
  assert.ok(r.observations.some(v => v.cuts.every(Boolean) && v.resumed));
  const paper = r.before.paper;
  for (const color of r.before.cuts) assert.notEqual(color, paper);
  assert.equal(r.first.cuts[0], paper);
  assert.equal(r.first.resumed, paper);
  assert.deepEqual(r.first.cuts.slice(1), r.before.cuts.slice(1));
  for (const color of r.resumed.cuts.slice(0, 4)) assert.equal(color, paper);
  assert.notEqual(r.resumed.resumed, paper);
  assert.equal(r.undone.resumed, paper);
  assert.deepEqual(r.undone.cuts, r.resumed.cuts);
  assert.equal(r.held.cuts[4], paper);
  assert.notEqual(r.before.far, paper);
  assert.equal(r.held.far, r.before.far);
  assert.deepEqual(r.hashes.resumed, r.hashes.redone);
  assert.deepEqual(r.hashes.held, r.hashes.redoHeld);
  assert.deepEqual(r.hashes.resumed, r.hashes.undoHeld);
  assert.deepEqual(r.hashes.held, restored.hashes.restored);
  return r;
}
try {
  // Replay a single immutable board in both builds and both cache profiles.
  const {initial, errors} = await run(baseline, null, null, 'seed');
  assert.deepEqual(errors, []);
  for (const profile of [null, 'low']) {
    const a = await check(baseline, profile, initial);
    const b = await check(candidate, profile, initial);
    assert.equal(a.version, b.version);
    assert.deepEqual(b.hashes, a.hashes);
  }
} finally {
  await browser.close();
}

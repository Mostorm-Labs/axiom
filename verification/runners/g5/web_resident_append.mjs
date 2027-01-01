// node verification/runners/g5/web_resident_append.mjs <baseline SDK> <candidate SDK>
// Compare the full WebGL2 target outside the timing run.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

async function capture(browser, root, mixed) {
  const page = await browser.newPage({viewport: {width: 800, height: 480}, deviceScaleFactor: 1.5});
  await page.route('http://localhost/**', route => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/') return route.fulfill({contentType: 'text/html',
      body: '<body style="margin:0"><main style="width:100vw;height:100vh"></main></body>'});
    if (name === '/read.mjs') return route.fulfill({
      path: fileURLToPath(new URL('./webgl_target_readback.mjs', import.meta.url)), contentType: 'text/javascript'});
    const file = path.resolve(root, '.' + name);
    if (!file.startsWith(root + path.sep) || name === '/favicon.ico') return route.abort();
    return route.fulfill({path: file, contentType: name.endsWith('.wasm') ? 'application/wasm' : 'text/javascript'});
  });
  await page.goto('http://localhost/');
  const result = await page.evaluate(async mixed => {
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const errors = [], hashes = [];
    const sdk = await createRuntime({documentId: 'e53743c597c44178b80fe33cd0bda187', mount: document.querySelector('main'), permission: 'localSingleUser',
      onError: error => errors.push(error.code)});
    async function settle() {
      for (let i = 0; i < 600; ++i) {
        await new Promise(requestAnimationFrame);
        const s = sdk.readState();
        if (!s.activeContacts && !s.pending.intents.length && s.generation === s.lastCommit.presentedGeneration)
          return s.objects;
      }
      throw Error('Presentation did not catch up');
    }
    async function capture() {
      const objects = await settle();
      const {bytes, metadata} = readWebGLTarget(sdk.canvas, {role: 'canonical'});
      if (!bytes) throw Error(JSON.stringify(metadata));
      hashes.push([objects, Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes)))]);
    }
    let clock = 10000;
    function stroke(x, y, dx, dy) {
      for (let i = 0; i <= 12; ++i) {
        const phase = i === 0 ? 'down' : i === 12 ? 'up' : 'move';
        const event = new PointerEvent('pointer' + phase, {pointerType: 'mouse', pointerId: 1,
          clientX: x + dx * i / 12, clientY: y + dy * i / 12, bubbles: true, cancelable: true,
          buttons: i === 12 ? 0 : 1, button: phase === 'move' ? -1 : 0, pressure: i === 12 ? 0 : 0.5});
        Object.defineProperty(event, 'timeStamp', {value: clock += 8});
        sdk.canvas.dispatchEvent(event);
      }
    }
    await sdk.selectTool('ink');
    await sdk.selectBrush('round-handdrawn', 7);
    const brushes = [
      ['round-handdrawn', 7], ['highlighter-compact-v1', 1], ['fountain-pen-v1', 10],
      ['crayon-wax-v1', 8], ['chalk-compact-v1', 6], ['pencil-compact-v1', 4], ['watercolor-lite-v1', 4]
    ];
    async function write(i) {
      const brush = mixed ? i % brushes.length : 1 - i % 2;
      await sdk.selectBrush(...brushes[brush]);
      const opacity = mixed ? (brush === 6 ? 0.8 : 0.45) : 0.42;
      await sdk.setInk({color: i % 2 ? [1, 0, 0, 1] : [0, 0, 1, 1], opacity, size: 12});
      stroke(70 + i % 7, 40 + i * 29 % 360, 550 + i % 49, i % 2 ? 50 : -25);
      await settle();
    }
    for (let i = 0; i < (mixed ? 518 : 514); ++i) {
      await write(i);
      if (mixed ? (i >= 507 || (i >= 69 && i < 77)) : [15, 31, 63, 99, 255, 510, 511, 512, 513].includes(i))
        await capture();
    }
    await sdk.undo();
    await capture();
    await sdk.redo();
    await capture();
    if (mixed) {
      await sdk.undo();
      await settle();
      await write(517);
      await capture();
      await sdk.selectTool('partialEraser');
      stroke(240, 10, 0, 450);
      await capture();
      await sdk.undo();
      await capture();
      await sdk.redo();
      await capture();
    }
    await sdk.close();
    return {hashes, errors};
  }, mixed);
  await page.close();
  assert.deepEqual(result.errors, []);
  if (mixed) {
    const h = result.hashes;
    assert.deepEqual(h.map(([n]) => n), [70,71,72,73,74,75,76,77,508,509,510,511,512,513,514,515,516,517,518,517,518,518,518,518,518]);
    assert.deepEqual(h[17], h[19]);
    assert.deepEqual(h[18], h[20]);
    assert.notDeepEqual(h[21], h[22]);
    assert.deepEqual(h[21], h[23]);
    assert.deepEqual(h[22], h[24]);
    return h;
  }
  assert.deepEqual(result.hashes.map(([n]) => n), [16, 32, 64, 100, 256, 511, 512, 513, 514, 513, 514]);
  assert.notDeepEqual(result.hashes[7], result.hashes[8]);
  return result.hashes;
}

const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
try {
  const baseline = await capture(browser, path.resolve(process.argv[2]), false);
  const candidate = await capture(browser, path.resolve(process.argv[3]), false);
  assert.deepEqual(candidate, baseline);
  const mixed = await capture(browser, path.resolve(process.argv[2]), true);
  assert.deepEqual(await capture(browser, path.resolve(process.argv[3]), true), mixed);
  for (const hashes of [baseline, candidate]) {
    assert.deepEqual(hashes[7], hashes[9]);
    assert.deepEqual(hashes[8], hashes[10]);
  }
} finally {
  await browser.close();
}

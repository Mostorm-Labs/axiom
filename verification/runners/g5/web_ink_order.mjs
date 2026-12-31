// node verification/runners/g5/web_ink_order.mjs <baseline SDK> <candidate SDK>
// Compare the full WebGL2 target outside the timing run.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

async function capture(browser, root) {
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
  const result = await page.evaluate(async () => {
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const errors = [], hashes = [];
    const sdk = await createRuntime({mount: document.querySelector('main'), permission: 'localSingleUser',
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
    for (let i = 0; i < 135; ++i) {
      if (i === 67) {
        await sdk.createShape({kind: 'rectangle', bounds: {x: 300, y: 170, width: 150, height: 110}});
        await settle();
        await sdk.selectBrush('highlighter-compact-v1', 1);
      }
      await sdk.setInk({color: i % 2 ? [1, 0, 0, 1] : [0, 0, 1, 1], opacity: 0.42, size: 12});
      stroke(70 + i % 7, 40 + i * 29 % 360, 550 + i % 49, i % 2 ? 50 : -25);
      if ([62, 63, 64, 66, 134].includes(i)) await capture();
      else await settle();
    }
    await sdk.selectTool('partialEraser');
    stroke(240, 10, 0, 450);
    await capture();
    await sdk.undo();
    await capture();
    await sdk.redo();
    await capture();
    await sdk.close();
    return {hashes, errors};
  });
  await page.close();
  assert.deepEqual(result.errors, []);
  assert.deepEqual(result.hashes.map(([n]) => n), [63, 64, 65, 67, 136, 136, 136, 136]);
  assert.notDeepEqual(result.hashes[4], result.hashes[5]);
  return result.hashes;
}

const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
try {
  const baseline = await capture(browser, path.resolve(process.argv[2]));
  const candidate = await capture(browser, path.resolve(process.argv[3]));
  assert.deepEqual(candidate, baseline);
  console.log(JSON.stringify(candidate));
  // Report the stage comparison even when the baseline itself fails exact
  // history restoration. Both builds must still pass the restoration checks.
  for (const hashes of [baseline, candidate]) {
    assert.deepEqual(hashes[4], hashes[6], 'undo did not restore pre-erase pixels');
    assert.deepEqual(hashes[5], hashes[7], 'redo did not restore post-erase pixels');
  }
} finally {
  await browser.close();
}

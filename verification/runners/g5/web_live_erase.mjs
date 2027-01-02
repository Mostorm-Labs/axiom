// node verification/runners/g5/web_live_erase.mjs <built Web SDK>
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

const candidate = process.argv[2];
assert.ok(candidate, 'Supply a built Web SDK directory');
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
async function pageFor(root, large) {
  const page = await browser.newPage({viewport: large ? {width: 1707, height: 960} : {width: 800, height: 480}, deviceScaleFactor: 1.5});
  const dir = path.resolve(root);
  await page.route('http://localhost/**', route => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/') return route.fulfill({contentType: 'text/html',
      body: '<body style="margin:0"><main style="width:100vw;height:100vh"></main>'});
    if (name === '/drag.mjs') return route.fulfill({contentType: 'text/javascript',
      path: fileURLToPath(new URL('./web_mixed_erase_drag.mjs', import.meta.url))});
    if (name === '/read.mjs') return route.fulfill({contentType: 'text/javascript',
      path: fileURLToPath(new URL('./webgl_target_readback.mjs', import.meta.url))});
    const file = path.resolve(dir, '.' + name);
    if (!file.startsWith(dir + path.sep) || name === '/favicon.ico') return route.abort();
    return route.fulfill({path: file, contentType: name.endsWith('.wasm') ? 'application/wasm' : 'text/javascript'});
  });
  await page.goto('http://localhost/');
  return page;
}

async function run(root, stage) {
  const page = await pageFor(root, stage !== 'drag');
  try {
    return await page.evaluate(async stage => {
      const {createRuntime} = await import('/axiom.mjs');
      const {readWebGLTarget} = await import('/read.mjs');
      const errors = [];
      let presented = false;
      const sdk = await createRuntime({
        onFrame: frame => { if (frame.presented) presented = true; },
        documentId: 'e53743c597c44178b80fe33cd0bda187',
        mount: document.querySelector('main'), permission: 'localSingleUser',
        onError: error => errors.push(error.code),
      });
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
      if (stage === 'drag') {
        const {checkMixedDrag} = await import('/drag.mjs');
        const result = await checkMixedDrag(sdk, readWebGLTarget);
        await sdk.close();
        return {result, errors};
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
      const backdrop = stage === 'backdrop';
      const fold = stage === 'fold';
      const count = fold ? 2000 : backdrop ? 2100 : 5000;
      if (backdrop) {
        // The image imported below is the 65th non-ink entry. None
        // of these visible markers overlaps a sampled erase column.
        for (let i = 0; i < 64; ++i) {
          await sdk.createShape({kind: 'rectangle',
            bounds: {x: 16 + i % 16 * 17, y: 808 + Math.floor(i / 16) * 20, width: 12, height: 12},
            style: {fillEnabled: true, fill: [.14,.48,.35,1]}});
        }
        await sdk.selectTool('ink');
        if ((await settle()).objects !== 64) throw Error('Missing backdrop shapes');
      }
      for (let i = 0; i < count; ++i) {
        const deadline = performance.now() + 30000;
        while (sdk.readState().pending.intents.length) {
          if (performance.now() >= deadline) throw Error('Ink did not commit');
          await new Promise(resolve => setTimeout(resolve, 2));
        }
        await sdk.selectTool('ink');
        await sdk.selectBrush(...brushes[i % 7]);
        const rect = sdk.canvas.getBoundingClientRect();
        stroke(Array.from({length: 9}, (_, j) => [
          rect.left + (48 + j * 52) * rect.width / 512,
          rect.top + (fold && i === 999 ? 470 : 80 + i % 32 * 11 + 10 * Math.sin(.5 * j + i % 32)) * rect.height / 512
        ]));
        if (i % 4 === 3) await frame();
      }
      if (fold) {
        await settle();
        for (let i = 0; i < 47; ++i) {
          await sdk.createShape({kind: 'rectangle',
            bounds: {x: 12 + i % 8 * 22, y: 32 + Math.floor(i / 8) * 22, width: 16, height: 16},
            style: {fillEnabled: true, fill: [.15,.55,.35,1], stroke: [.15,.55,.35,1], strokeWidth: 2}});
        }
        await sdk.selectTool('ink');
        if ((await settle()).objects !== 2047) throw Error('Missing mixed board');
        const {checkFold} = await import('/drag.mjs');
        await checkFold(sdk, readWebGLTarget, settle, stroke);
        await sdk.close();
        return {errors};
      }
      await new Promise(resolve => setTimeout(resolve, 3000));
      // The last pen can leave the preview context current. Replacing
      // image resources must invalidate each cache on its own context.
      const icon = new OffscreenCanvas(16, 16);
      const draw = icon.getContext('2d');
      draw.fillStyle = '#118844';
      draw.fillRect(0, 0, 16, 16);
      const bytes = new Uint8Array(await (await icon.convertToBlob({type: 'image/png'})).arrayBuffer());
      await sdk.importImage(bytes, 'image/png');
      const imported = await settle();
      if (imported.objects !== count + 1 + (backdrop ? 64 : 0)) throw Error('Image did not commit');
      const preview = document.querySelector('canvas[id$="-preview"]');
      for (const [role, canvas] of [['canonical', sdk.canvas], ['preview', preview]]) {
        const sample = readWebGLTarget(canvas, {role, rect: {x: 0, y: 0, width: 1, height: 1}});
        if (!sample.bytes) throw Error(JSON.stringify(sample.metadata));
      }
      const {checkDenseDrag} = await import('/drag.mjs');
      await checkDenseDrag(sdk, readWebGLTarget, settle, stage === 'resources');
      await sdk.close();
      return {errors};
    }, stage);
  } finally {
    await page.close();
  }
}

try {
  for (const stage of ['drag', 'fold', 'backdrop', 'resources']) {
    const result = await run(candidate, stage);
    assert.deepEqual(result.errors, []);
    console.log(JSON.stringify({stage, ...result}));
  }
} finally {
  await browser.close();
}

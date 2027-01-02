// node verification/runners/g5/web_image_import.mjs <built Web SDK> [strokes=10000] [images=50]
// #419. Pixel readbacks and the follow-up stroke are outside the timed import loop.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {crc32, deflateSync} from 'node:zlib';
import {chromium} from 'playwright';

function gradient() {
  const u32 = value => {
    const bytes = Buffer.alloc(4);
    bytes.writeUInt32BE(value);
    return bytes;
  };
  const chunk = (tag, payload) => {
    const data = Buffer.concat([Buffer.from(tag), payload]);
    return Buffer.concat([u32(payload.length), data, u32(crc32(data))]);
  };
  const size = 2048;
  const raw = Buffer.alloc(size * (1 + 3 * size));
  let p = 0;
  for (let y = 0; y < size; ++y) {
    ++p;
    for (let x = 0; x < size; ++x) {
      raw[p++] = x;
      raw[p++] = y;
      raw[p++] = x + y;
    }
  }
  return Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'),
    chunk('IHDR', Buffer.concat([u32(size), u32(size), Buffer.from([8, 2, 0, 0, 0])])),
    chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

const root = path.resolve(process.argv[2]);
const strokes = Number(process.argv[3] ?? 10000), images = Number(process.argv[4] ?? 50);
assert(Number.isSafeInteger(strokes) && strokes >= 0 && Number.isSafeInteger(images) && images > 0);
const png = gradient();
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu', '--enable-precise-memory-info']});
try {
  const page = await browser.newPage({viewport: {width: 512, height: 512}, deviceScaleFactor: 2});
  const errors = [];
  page.on('pageerror', error => errors.push(String(error)));
  page.on('console', message => {
    const line = message.text();
    if (line.startsWith('strokes ') || line.startsWith('{') || message.type() === 'error' && !line.startsWith('[axiom]'))
      console.error(line);
  });
  await page.route('http://localhost/**', route => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/') return route.fulfill({contentType: 'text/html',
      body: '<body style="margin:0"><main style="width:100vw;height:100vh"></main>'});
    if (name === '/gradient.png') return route.fulfill({contentType: 'image/png', body: png});
    if (name === '/read.mjs') return route.fulfill({contentType: 'text/javascript',
      path: fileURLToPath(new URL('./webgl_target_readback.mjs', import.meta.url))});
    const file = path.resolve(root, '.' + name);
    if (!file.startsWith(root + path.sep) || name === '/favicon.ico') return route.abort();
    return route.fulfill({path: file, contentType: name.endsWith('.wasm') ? 'application/wasm' : 'text/javascript'});
  });
  await page.goto('http://localhost/');
  const result = await page.evaluate(async ({strokes, images}) => {
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const bytes = new Uint8Array(await (await fetch('/gradient.png')).arrayBuffer());
    const now = () => performance.now();
    const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
    const frame = () => new Promise(requestAnimationFrame);
    let sdk, generation, at, frames = 0, draws = 0;
    const errors = [], samples = [], pixels = [];
    sdk = await createRuntime({mount: document.querySelector('main'), permission: 'localSingleUser',
      documentId: 'e53743c597c44178b80fe33cd0bda187', onError: error => errors.push(error.code),
      onFrame() {
        if (!sdk) return;
        const g = sdk.readState().generation;
        if (generation !== g) at = now();
        generation = g;
        ++frames;
      }});
    const canvas = sdk.canvas, gl = canvas.getContext('webgl2');
    const debug = gl.getExtension('WEBGL_debug_renderer_info');
    const renderer = debug && gl.getParameter(debug.UNMASKED_RENDERER_WEBGL);
    const size = [canvas.width, canvas.height];
    const brushes = [['round-handdrawn', 7], ['highlighter-compact-v1', 1], ['fountain-pen-v1', 10],
      ['crayon-wax-v1', 8], ['chalk-compact-v1', 6], ['pencil-compact-v1', 4], ['watercolor-lite-v1', 4]];
    canvas.setPointerCapture = canvas.releasePointerCapture = () => {};
    let clock = 10000;
    function stroke(i) {
      const rect = canvas.getBoundingClientRect(), n = i % 32;
      for (let j = 0; j < 9; ++j) {
        const first = j === 0, last = j === 8;
        const event = new PointerEvent(first ? 'pointerdown' : last ? 'pointerup' : 'pointermove', {
          pointerId: 31, pointerType: 'pen', isPrimary: true, pressure: .5,
          clientX: rect.left + (48 + j * 52) * rect.width / 512,
          clientY: rect.top + (80 + n * 11 + 10 * Math.sin(.5 * j + n)) * rect.height / 512,
          button: first || last ? 0 : -1, buttons: last ? 0 : 1, bubbles: true, cancelable: true
        });
        Object.defineProperty(event, 'timeStamp', {value: clock += 8});
        canvas.dispatchEvent(event);
      }
    }
    for (let i = 0; i < strokes; ++i) {
      const deadline = now() + 30000;
      while (sdk.readState().pending.intents.length) {
        if (now() > deadline) throw Error('Ink did not commit');
        await sleep(2);
      }
      await sdk.selectTool('ink');
      await sdk.selectBrush(...brushes[i % brushes.length]);
      stroke(i);
      if (i % 4 === 3) await frame();
      if (i % 1000 === 999) console.log('strokes', i + 1, Math.round(now()));
    }
    await sleep(3000);
    const start = sdk.readState();
    if (start.objects !== strokes) throw Error('Incomplete brush fixture');
    // Count submitted WebGL draw calls, including offscreen passes, on both contexts.
    const proto = WebGL2RenderingContext.prototype;
    for (const name of ['drawArrays', 'drawElements', 'drawArraysInstanced', 'drawElementsInstanced']) {
      const original = proto[name];
      proto[name] = function (...args) { ++draws; return original.apply(this, args); };
    }
    const memory = () => performance.memory?.usedJSHeapSize;
    const initialHeap = memory(), initialCache = sdk.diagnostics.readCacheUsage();
    async function measure(action, count) {
      const prior = sdk.readState().generation, f = frames, d = draws;
      const t = now();
      let maxGap = 0, previous = t, drained, presented, confirmed, callback;
      const promise = action();
      const observe = () => {
        const s = sdk.readState(), elapsed = now() - t;
        maxGap = Math.max(maxGap, t + elapsed - previous);
        previous = t + elapsed;
        if (s.generation !== prior && s.objects === count) {
          if (!s.pending.intents.length) drained ??= elapsed;
          if (generation === s.generation) callback ??= at - t;
          if (s.generation === s.lastCommit.presentedGeneration) presented ??= elapsed;
          if (!s.pending.intents.length && generation === s.generation) confirmed ??= elapsed;
        }
        if (elapsed > 90000) throw Error(JSON.stringify({count, drained, presented, confirmed, errors}));
      };
      let returned;
      const done = Promise.resolve(promise).then(() => { returned = now() - t; });
      while (returned === undefined || presented === undefined || confirmed === undefined) {
        await Promise.race([sleep(2), ...(returned === undefined ? [done] : [])]);
        observe();
      }
      const row = {count, returned, drained, callback, confirmed, presented, maxGap,
        frames: frames - f, draws: draws - d, heap: memory(), cache: sdk.diagnostics.readCacheUsage()};
      console.log(JSON.stringify(row));
      return row;
    }
    async function capture() {
      const read = readWebGLTarget(canvas, {role: 'canonical'});
      if (read.metadata.status !== 'VALID') throw Error(JSON.stringify(read.metadata));
      const digest = await crypto.subtle.digest('SHA-256', read.bytes);
      pixels.push(Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, '0')).join(''));
    }
    for (let i = 1; i <= images; ++i)
      samples.push(await measure(() => sdk.importImage(bytes, 'image/png'), strokes + i));
    const after = sdk.readState(), d = draws, f = frames;
    await sleep(500);
    const tail = {draws: draws - d, frames: frames - f, pending: sdk.readState().pending.intents.length,
      cache: sdk.diagnostics.readCacheUsage()};
    await capture();
    const history = [], depth = Math.min(images, 4);
    for (let i = 1; i <= depth; ++i) history.push(await measure(() => sdk.undo(), strokes + images - i));
    await capture();
    for (let i = 1; i <= depth; ++i) history.push(await measure(() => sdk.redo(), strokes + images - depth + i));
    await capture();
    await sdk.selectTool('ink');
    await sdk.selectBrush(...brushes[0]);
    const next = await measure(() => stroke(strokes), strokes + images + 1);
    await capture();
    const build = sdk.readBuildInfo();
    await sdk.close();
    return {build, renderer, size, start: start.objects, initialHeap, initialCache, samples, tail, history, pixels, next,
      generation: after.generation, presentedGeneration: after.lastCommit.presentedGeneration, errors};
  }, {strokes, images});
  const median = key => {
    const sorted = result.samples.map(row => row[key]).sort((a, b) => a - b);
    return (sorted[Math.floor(images / 2)] + sorted[Math.floor((images - 1) / 2)]) / 2;
  };
  const medians = Object.fromEntries(['returned', 'drained', 'callback', 'confirmed', 'presented', 'draws'].map(k => [k, median(k)]));
  console.log(JSON.stringify({chrome: browser.version(), png: png.length, medians, ...result}));
  assert.deepEqual(errors, []);
  assert.deepEqual(result.errors, []);
  assert.equal(result.generation, result.presentedGeneration);
  assert.equal(result.tail.pending, 0);
  assert.equal(result.start, strokes);
  assert.equal(result.next.count, strokes + images + 1);
  assert.equal(result.history.length, 2 * Math.min(4, images));
  assert.notEqual(result.pixels[2], result.pixels[3]);
} finally {
  await browser.close();
}

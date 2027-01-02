// node verification/runners/g5/web_image_import.mjs <built Web SDK> [strokes=10000] [images=50] [rounds=2] [observe|late]
// #419. A fresh page per round. Use observe separately for GL, pixels and input probes.
// Print one JSON record per page, including calls that missed a deadline.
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
const rounds = Number(process.argv[5] ?? 2), observe = process.argv[6] === 'observe';
assert(Number.isSafeInteger(rounds) && rounds > 0);
const png = gradient();
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu', '--enable-precise-memory-info']});
// The manifest can arrive after a remote Insert. Test the actual GL plane
// separately from timing so readback cannot affect the next import.
async function verifyLateImage(page) {
  const result = await page.evaluate(async () => {
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const bytes = new Uint8Array(await (await fetch('/gradient.png')).arrayBuffer());
    const packets = [], errors = [];
    const create = () => createRuntime({mount: document.querySelector('main'),
      documentId: 'e53743c597c44178b80fe33cd0bda187', builtinFonts: false, permission: 'localSingleUser',
      onOperation: packet => packets.push(new Uint8Array(packet)), onError: error => errors.push(error.code)});
    async function sample(runtime, objects) {
      for (let i = 0; i < 500; ++i) {
        await new Promise(requestAnimationFrame);
        const state = runtime.readState();
        if (state.objects !== objects || state.generation !== state.lastCommit?.presentedGeneration ||
            state.pending.intents.length) continue;
        const read = readWebGLTarget(runtime.canvas, {role: 'canonical',
          rect: {x: 410, y: 390, width: 8, height: 8}});
        if (read.metadata.status !== 'VALID') throw Error(JSON.stringify(read.metadata));
        return Array.from(read.bytes);
      }
      throw Error('Late image did not present');
    }
    const source = await create();
    await source.importImage(bytes, 'image/png');
    const expected = await sample(source, 1);
    await source.close();
    if (packets.length !== 2) throw Error('Expected a manifest and an Insert');
    const receiver = await create();
    await receiver.applyRemoteOperation(packets[1]);
    const missing = await sample(receiver, 1);
    await receiver.importImage(bytes, 'image/png');
    const actual = await sample(receiver, 2);
    await receiver.close();
    return {expected, missing, actual, errors};
  });
  console.log(JSON.stringify(result));
  assert.deepEqual(result.errors, []);
  assert.notDeepEqual(result.missing, result.expected);
  assert.deepEqual(result.actual, result.expected);
}

async function run(round) {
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
  if (process.argv[6] === 'late') {
    await verifyLateImage(page);
    await page.close();
    assert.deepEqual(errors, []);
    return;
  }
  const limit = !observe && round === 1 ? 14000 : 90000;
  const result = await page.evaluate(async ({strokes, images, observe, limit}) => {
    const stop = performance.now() + 780000;
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const bytes = new Uint8Array(await (await fetch('/gradient.png')).arrayBuffer());
    const now = () => performance.now();
    const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
    const frame = () => new Promise(requestAnimationFrame);
    let sdk, generation, at, frames = 0, draws = 0;
    const pendingReports = new Map();
    function notePresentation(state) {
      const key = state.lastCommit?.presentedGeneration, row = pendingReports.get(key);
      if (row) {
        row.presented = now() - row.t;
        pendingReports.delete(key);
      }
    }
    const errors = [], samples = [], pixels = [];
    sdk = await createRuntime({mount: document.querySelector('main'), permission: 'localSingleUser',
      documentId: 'e53743c597c44178b80fe33cd0bda187', onError: error => errors.push(error.code),
      onFrame() {
        if (!sdk) return;
        const state = sdk.readState(), g = state.generation;
        notePresentation(state);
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
      if (now() >= stop) break;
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
    if (start.objects !== strokes && now() < stop) throw Error('Incomplete brush fixture');
    // Count submitted WebGL draw calls, including offscreen passes, on both contexts.
    const proto = WebGL2RenderingContext.prototype;
    if (observe) for (const name of ['drawArrays', 'drawElements', 'drawArraysInstanced', 'drawElementsInstanced']) {
      const original = proto[name];
      proto[name] = function (...args) { ++draws; return original.apply(this, args); };
    }
    const memory = () => performance.memory?.usedJSHeapSize;
    const initialHeap = memory(), initialCache = sdk.diagnostics.readCacheUsage();
    let previousRaf, frameGap = 0, rafId;
    const heartbeat = () => {
      const t = now();
      if (previousRaf !== undefined) frameGap = Math.max(frameGap, t - previousRaf);
      previousRaf = t;
      rafId = requestAnimationFrame(heartbeat);
    };
    if (observe) heartbeat();
    const history = [];
    let timeout = null, next, firstVisibleUpperBound, peakHeap = initialHeap;
    async function measure(action, count, group) {
      const prior = sdk.readState().generation, f = frames, d = draws;
      const row = {count, prior};
      group.push(row);
      const t = row.t = now();
      const completion = Promise.resolve(action()).then(() => { row.returned = now() - t; });
      let previous = t;
      // Do not poll the state before the Promise resolves in the timing run.
      if (!observe) {
        let timer;
        await Promise.race([completion, new Promise(resolve => {
          timer = setTimeout(resolve, Math.max(0, stop - now()));
        })]);
        clearTimeout(timer);
      }
      while (true) {
        await sleep(2);
        const state = sdk.readState(), elapsed = now() - t;
        row.maxGap = Math.max(row.maxGap ?? 0, t + elapsed - previous);
        previous = t + elapsed;
        if (state.generation !== prior) {
          if (!state.pending.intents.length) row.drained ??= elapsed;
          if (generation === state.generation) row.callback ??= at - t;
          if (state.generation === state.lastCommit.presentedGeneration) row.presented ??= elapsed;
        }
        notePresentation(state);
        if (now() >= stop || elapsed - row.returned > limit) {
          timeout = now() >= stop ? 'case' : 'image';
          row.timeout = timeout;
          return;
        }
        // The historical gate starts polling after the Promise returns.
        // Presentation and object count are checked independently.
        if (row.returned !== undefined && state.generation !== prior &&
            !state.pending.intents.length && generation === state.generation) {
          row.confirmed = elapsed;
          row.generation = state.generation;
          row.objects = state.objects;
          if (state.objects !== count) errors.push('object count mismatch');
          if (row.presented === undefined) pendingReports.set(state.generation, row);
          row.frames = frames - f;
          if (observe) {
            row.draws = draws - d;
            row.cache = sdk.diagnostics.readCacheUsage();
          }
          peakHeap = Math.max(peakHeap, memory());
          console.log(JSON.stringify(row));
          return;
        }
      }
    }
    // In the separate observation run keep just the existing readback
    // from before undo. A digest alone cannot locate a changed pixel.
    let beforeHistory, historyPixels;
    function difference(bytes) {
      let count = 0, maxChannel = 0, alpha = 0, left = size[0], top = size[1], right = -1, bottom = -1;
      for (let i = 0; i < bytes.length; i += 4) {
        let delta = 0;
        for (let c = 0; c < 4; ++c)
          delta = Math.max(delta, Math.abs(bytes[i + c] - beforeHistory[i + c]));
        if (!delta) continue;
        ++count;
        maxChannel = Math.max(maxChannel, delta);
        if (beforeHistory[i + 3] !== bytes[i + 3]) ++alpha;
        const x = (i / 4) % size[0], y = Math.floor(i / 4 / size[0]);
        left = Math.min(left, x);
        right = Math.max(right, x);
        top = Math.min(top, y);
        bottom = Math.max(bottom, y);
      }
      return {count, maxChannel, alpha, bounds: count ? [left, top, right, bottom] : null};
    }
    async function capture() {
      const read = readWebGLTarget(canvas, {role: 'canonical'});
      if (read.metadata.status !== 'VALID') throw Error(JSON.stringify(read.metadata));
      const digest = await crypto.subtle.digest('SHA-256', read.bytes);
      pixels.push(Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, '0')).join(''));
      return read.bytes;
    }
    const builtAt = now();
    if (observe && now() < stop) await capture();
    for (let i = 1; i <= images; ++i) {
      if (now() >= stop) { timeout = 'case'; break; }
      await measure(() => sdk.importImage(bytes, 'image/png'), strokes + i, samples);
      if (timeout) break;
      if (observe && i === 1) {
        await capture();
        if (pixels[0] !== pixels[1]) firstVisibleUpperBound = now() - samples[0].t;
      }
    }
    const after = sdk.readState();
    if (observe && !timeout) {
      // Initiate the next action immediately at the last confirmation.
      const response = [];
      await measure(async () => {
        await sdk.selectTool('ink');
        await sdk.selectBrush(...brushes[0]);
        stroke(strokes);
      }, strokes + images + 1, response);
      next = response[0];
      await capture();
      if (!timeout) await measure(() => sdk.undo(), strokes + images, response);
      beforeHistory = await capture();
      const depth = Math.min(images, 4);
      for (let i = 1; i <= depth && !timeout; ++i)
        await measure(() => sdk.undo(), strokes + images - i, history);
      await capture();
      for (let i = 1; i <= depth && !timeout; ++i)
        await measure(() => sdk.redo(), strokes + images - depth + i, history);
      const restored = await capture();
      if (!timeout) historyPixels = {atConfirmation: difference(restored)};
    }
    // Measure work after the last confirmation without gating subsequent imports.
    const d = draws, f = frames;
    await sleep(500);
    const final = sdk.readState();
    notePresentation(final);
    if (observe) cancelAnimationFrame(rafId);
    const tail = {draws: observe ? draws - d : undefined, frames: frames - f,
      pending: final.pending.intents.length, cache: sdk.diagnostics.readCacheUsage(),
      generation: final.generation, presentedGeneration: final.lastCommit?.presentedGeneration};
    if (historyPixels) {
      const read = readWebGLTarget(canvas, {role: 'canonical'});
      if (read.metadata.status !== 'VALID') throw Error(JSON.stringify(read.metadata));
      historyPixels.afterIdle = difference(read.bytes);
    }
    const build = sdk.readBuildInfo();
    if (!timeout) await sdk.close();
    return {build, renderer, size, builtAt, start: start.objects, initialHeap, initialCache,
      samples, tail, history, pixels, historyPixels, next, timeout, peakHeap, firstVisibleUpperBound,
      maxRafGap: observe ? frameGap : undefined, generation: after.generation,
      presentedGeneration: after.lastCommit?.presentedGeneration, errors};
  }, {strokes, images, observe, limit});
  const complete = result.samples.filter(row => row.confirmed !== undefined);
  const stats = key => {
    const a = complete.map(row => row[key]).filter(Number.isFinite).sort((a, b) => a - b);
    if (!a.length) return null;
    return {n: a.length, median: (a[Math.floor(a.length / 2)] + a[Math.floor((a.length - 1) / 2)]) / 2,
      p95: a[Math.ceil(a.length * .95) - 1], max: a.at(-1)};
  };
  const metrics = Object.fromEntries(['returned', 'drained', 'callback', 'confirmed', 'presented', 'maxGap', 'draws']
    .map(key => [key, stats(key)]));
  console.log(JSON.stringify({chrome: browser.version(), png: png.length, round, observe, limit, strokes, images,
    called: result.samples.length, completed: complete.length, metrics, ...result}));
  await page.close();
  assert.deepEqual(errors, []);
  assert.deepEqual(result.errors, []);
  if (result.timeout) {
    // Preserve this partial report and run the remaining independent pages.
    // A later complete page must not turn a deadline miss into a passing run.
    process.exitCode = 1;
    return;
  }
  assert.equal(complete.length, images);
  assert.equal(result.tail.pending, 0);
  assert.equal(result.start, strokes);
  assert.equal(result.tail.generation, result.tail.presentedGeneration);
  if (observe) {
    assert.equal(result.history.length, 2 * Math.min(4, images));
    assert.notEqual(result.pixels[0], result.pixels[1]);
  }
}
try {
  for (let round = 1; round <= rounds; ++round) await run(round);
} finally {
  await browser.close();
}

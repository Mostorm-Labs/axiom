// node verification/runners/g5/web_erase_resume.mjs <built Web SDK>
// Pixel regression only. Reading the framebuffer changes GPU timing.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

const root = path.resolve(process.argv[2]);
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
try {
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
    const errors = [];
    let published = 0;
    const documentId = 'e53743c597c44178b80fe33cd0bda187';
    let sdk = await createRuntime({documentId, onOperation: () => ++published, mount: document.querySelector('main'), permission: 'localSingleUser',
      onError: error => errors.push(error.code)});
    const frame = () => new Promise(requestAnimationFrame);
    const settle = async observe => {
      for (let i = 0; i < 600; ++i) {
        await frame();
        const s = sdk.readState();
        observe?.(s);
        if (!s.activeContacts && !s.pending.intents.length && s.generation === s.lastCommit.presentedGeneration)
          return s;
      }
      throw Error('Presentation did not catch up');
    };
    let clock = 10000;
    const line = (x, y, dx, dy) => {
      for (let i = 0; i <= 24; ++i) {
        const phase = i === 0 ? 'down' : i === 24 ? 'up' : 'move';
        const event = new PointerEvent('pointer' + phase, {pointerType: 'mouse', pointerId: 1,
          clientX: x + dx * i / 24, clientY: y + dy * i / 24, bubbles: true, cancelable: true,
          buttons: i === 24 ? 0 : 1, button: phase === 'move' ? -1 : 0, pressure: i === 24 ? 0 : 0.5});
        Object.defineProperty(event, 'timeStamp', {value: clock += 8});
        sdk.canvas.dispatchEvent(event);
      }
    };
    const pixels = async () => {
      const {bytes, width, metadata} = readWebGLTarget(sdk.canvas, {role: 'canonical'});
      if (!bytes) throw Error(JSON.stringify(metadata));
      const sample = (x, y) => Array.from(bytes.slice(4 * (y * width + x), 4 * (y * width + x) + 4));
      return {hash: Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes))),
        cuts: [120, 220, 320].map(x => sample(x * 1.5, 150)), resume: sample(330, 300),
        paper: sample(15, 15), far: sample(900, 150)};
    };
    await sdk.selectTool('ink');
    await sdk.selectBrush('round-handdrawn', 7);
    await sdk.setInk({size: 12});
    line(40, 100, 360, 0);
    await settle();
    await sdk.selectBrush('highlighter-compact-v1', 1);
    for (let y = 40; y < 440; y += 10) {
      line(510, y, 230, 0);
      await settle();
    }
    await sdk.createShape({kind: 'rectangle', bounds: {x: 550, y: 200, width: 80, height: 90}});
    await sdk.createTextObject({x: 530, y: 390, width: 125, content: 'paragraph'});
    const start = await settle();
    const before = await pixels();
    await sdk.selectBrush('round-handdrawn', 7);
    await sdk.selectTool('partialEraser');
    await sdk.setEraser({mode: 2, diameter: 32});
    for (const x of [120, 220, 320]) line(x, 40, 0, 320);
    await sdk.selectTool('ink');
    line(40, 200, 360, 0);
    const queued = sdk.readState().pending.intents.length;
    const samples = [];
    const end = await settle(state => {
      const {bytes, width} = readWebGLTarget(sdk.canvas, {role: 'canonical',
        rect: {x: 0, y: 150, width: 920, height: 151}});
      if (!bytes) throw Error('Missing feedback pixels');
      samples.push({pending: state.pending.intents.length,
        cuts: [180, 330, 480].map(x => bytes[4 * x] === before.paper[0]),
        resumed: bytes[4 * (150 * width + 330)] !== before.paper[0],
        far: bytes[4 * 900]});
    });
    const after = await pixels();
    await sdk.undo();
    await settle();
    const undone = await pixels();
    await sdk.redo();
    await settle();
    const redone = await pixels();
    const checkpoint = {documentRevision:'1', recoveryFrontier:[8,1,16,1,24,1]};
    const saved = await sdk.captureSnapshot({...checkpoint, generation:sdk.readState().generation});
    await sdk.close();
    sdk = await createRuntime({documentId, mount:document.querySelector('main'), permission:'localSingleUser',
      restore:{bytes:saved.bytes,metadata:{...checkpoint,checkpointDigest:saved.checkpointDigest,resourceBinding:'1'}},
      onError:error=>errors.push(error.code)});
    await settle();
    const restored = await pixels();
    await sdk.close();
    return {before, after, undone, redone, restored, published, errors, queued, samples,
      commits: Number(BigInt(end.generation) - BigInt(start.generation))};
  });
  const {before, after, undone, redone} = result;
  assert.deepEqual(result.errors, []);
  assert.equal(result.queued, 4);
  assert.equal(result.commits, 4);
  assert.notDeepEqual(before.far, before.paper);
  assert.deepEqual(after.far, before.far);
  for (const color of before.cuts) assert.notDeepEqual(color, before.paper);
  for (const color of after.cuts) assert.deepEqual(color, before.paper);
  assert.notDeepEqual(after.resume, before.paper);
  assert.deepEqual(undone.resume, before.paper);
  assert.deepEqual(undone.cuts, after.cuts);
  assert.ok(result.samples.some(s => s.pending > 0 && s.resumed && s.cuts.every(Boolean)));
  for (const [i, sample] of result.samples.entries()) {
    assert.equal(sample.far, before.far[0]);
    if (!i) continue;
    const previous = result.samples[i - 1];
    if (previous.resumed) assert.ok(sample.resumed);
    previous.cuts.forEach((cut, index) => { if (cut) assert.ok(sample.cuts[index]); });
  }
  assert.deepEqual(redone, after);
  assert.deepEqual(result.restored, result.after);
  assert.equal(result.published, 49);
  console.log(JSON.stringify(result));
} finally {
  await browser.close();
}

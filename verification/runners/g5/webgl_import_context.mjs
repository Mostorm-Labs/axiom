// node verification/runners/g5/webgl_import_context.mjs <built Web SDK>
// Exercise a resource refresh with independently owned canonical and preview GL objects.
import assert from 'node:assert/strict';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {chromium} from 'playwright';

assert.ok(process.argv[2], 'Supply a built Web SDK directory');
const root = path.resolve(process.argv[2]);
const browser = await chromium.launch({channel: 'chrome', args: ['--enable-gpu']});
try {
  const page = await browser.newPage({viewport: {width: 1707, height: 960}, deviceScaleFactor: 1.5});
  const pageErrors = [];
  page.on('pageerror', error => pageErrors.push(String(error)));
  await page.route('http://localhost/**', route => {
    const name = new URL(route.request().url()).pathname;
    if (name === '/') return route.fulfill({contentType: 'text/html',
      body: '<body style="margin:0"><main style="width:100vw;height:100vh"></main>'});
    if (name === '/read.mjs') return route.fulfill({contentType: 'text/javascript',
      path: fileURLToPath(new URL('./webgl_target_readback.mjs', import.meta.url))});
    const file = path.resolve(root, '.' + name);
    if (!file.startsWith(root + path.sep) || name === '/favicon.ico') return route.abort();
    return route.fulfill({path: file, contentType: name.endsWith('.wasm') ? 'application/wasm' : 'text/javascript'});
  });
  await page.goto('http://localhost/');
  const result = await page.evaluate(async () => {
    const owners = new WeakMap();
    const gl = WebGL2RenderingContext.prototype;
    const wrongOwner = {}, deleted = {}, glErrors = [], errors = [];
    let phase = 'startup';
    // Observe the actual calls. In particular do not issue an extra getError,
    // suppress an invalid delete or retry a failed read.
    const getError = gl.getError;
    gl.getError = function () {
      const code = getError.call(this);
      if (code !== this.NO_ERROR) glErrors.push([phase, this.canvas.id, code]);
      return code;
    };
    for (const type of ['Texture', 'Framebuffer', 'Renderbuffer', 'Buffer', 'VertexArray',
      'Program', 'Shader', 'Query', 'Sampler', 'Sync', 'TransformFeedback']) {
      const create = type === 'Sync' ? 'fenceSync' : 'create' + type;
      const remove = 'delete' + type;
      const allocate = gl[create], release = gl[remove];
      gl[create] = function (...args) {
        const object = allocate.apply(this, args);
        if (object) owners.set(object, this);
        return object;
      };
      gl[remove] = function (object) {
        if (object) {
          const key = phase + '/' + type;
          deleted[key] = (deleted[key] || 0) + 1;
          if (owners.get(object) !== this) wrongOwner[key] = (wrongOwner[key] || 0) + 1;
        }
        return release.call(this, object);
      };
    }
    const {createRuntime} = await import('/axiom.mjs');
    const {readWebGLTarget} = await import('/read.mjs');
    const sdk = await createRuntime({mount: document.querySelector('main'), permission: 'localSingleUser',
      documentId: 'e53743c597c44178b80fe33cd0bda187', onError: error => errors.push(error.code)});
    const build = sdk.readBuildInfo();
    const canvas = sdk.canvas;
    const frame = () => new Promise(requestAnimationFrame);
    const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
    const brushes = [['round-handdrawn', 7], ['highlighter-compact-v1', 1], ['fountain-pen-v1', 10],
      ['crayon-wax-v1', 8], ['chalk-compact-v1', 6], ['pencil-compact-v1', 4], ['watercolor-lite-v1', 4]];
    canvas.setPointerCapture = canvas.releasePointerCapture = () => {};
    let clock = 10000;
    phase = 'ink';
    for (let i = 0; i < 5000; ++i) {
      const deadline = performance.now() + 30000;
      while (sdk.readState().pending.intents.length) {
        if (performance.now() >= deadline) throw Error('Ink did not commit');
        await sleep(2);
      }
      await sdk.selectTool('ink');
      await sdk.selectBrush(...brushes[i % brushes.length]);
      const rect = canvas.getBoundingClientRect();
      for (let j = 0; j < 9; ++j) {
        const first = j === 0, last = j === 8;
        const event = new PointerEvent(first ? 'pointerdown' : last ? 'pointerup' : 'pointermove', {
          pointerId: 31, pointerType: 'pen', isPrimary: true, pressure: .5,
          clientX: rect.left + (48 + j * 52) * rect.width / 512,
          clientY: rect.top + (80 + i % 32 * 11 + 10 * Math.sin(.5 * j + i % 32)) * rect.height / 512,
          button: first || last ? 0 : -1, buttons: last ? 0 : 1, bubbles: true, cancelable: true
        });
        Object.defineProperty(event, 'timeStamp', {value: clock += 8});
        canvas.dispatchEvent(event);
      }
      if (i % 4 === 3) await frame();
    }
    await sleep(3000);
    const icon = new OffscreenCanvas(16, 16);
    const paint = icon.getContext('2d');
    paint.fillStyle = '#118844';
    paint.fillRect(0, 0, 16, 16);
    const png = new Uint8Array(await (await icon.convertToBlob({type: 'image/png'})).arrayBuffer());
    if (sdk.readState().objects !== 5000) throw Error('Incomplete brush fixture');
    phase = 'import';
    await sdk.importImage(png, 'image/png');
    const deadline = performance.now() + 80000;
    for (;;) {
      await frame();
      const state = sdk.readState();
      if (!state.activeContacts && !state.pending.intents.length &&
          state.generation === state.lastCommit.presentedGeneration && state.objects === 5001) break;
      if (performance.now() >= deadline) throw Error('Image was not presented');
    }
    const preview = document.querySelector('canvas[id$="-preview"]');
    const targets = [];
    for (const [role, target] of [['canonical', canvas], ['preview', preview]]) {
      phase = role;
      const {bytes, metadata} = readWebGLTarget(target, {role, rect: {x: 0, y: 0, width: 1, height: 1}});
      targets.push({role, size: bytes?.length, status: metadata.status, errors: metadata.errors,
        context: metadata.context?.identity, reason: metadata.reason});
    }
    phase = 'close';
    await sdk.close();
    return {sha: build.sourceRevision, version: build.sdkVersion, dirty: build.dirty,
      deleted, wrongOwner, glErrors, targets, errors};
  });
  console.log(JSON.stringify(result));
  assert.deepEqual(pageErrors, []);
  assert.deepEqual(result.errors, []);
  assert.ok(result.deleted['import/Texture'] && result.deleted['import/Framebuffer'], 'No retained GL cleanup');
  assert.deepEqual(result.wrongOwner, {});
  assert.deepEqual(result.glErrors, []);
  assert.notEqual(result.targets[0].context, result.targets[1].context);
  for (const target of result.targets) {
    assert.equal(target.status, 'VALID', target.reason);
    assert.equal(target.size, 4);
    for (const check of Object.values(target.errors)) assert.deepEqual(check, {codes: [], truncated: false});
  }
} finally {
  await browser.close();
}

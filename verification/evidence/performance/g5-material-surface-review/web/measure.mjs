import assert from 'node:assert/strict';
import {mkdir, writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
import {parseArgs} from 'node:util';
import {gzipSync} from 'node:zlib';

const {values: options} = parseArgs({options: {
  url: {type: 'string'}, chrome: {type: 'string'}, playwright: {type: 'string'},
  revision: {type: 'string'}, output: {type: 'string'}, angle: {type: 'string'},
  'allow-test-cert': {type: 'boolean'},
}});
for (const name of ['url', 'chrome', 'revision', 'output']) {
  assert(options[name], 'Missing --' + name);
}
const demo = new URL(options.url);
assert(demo.protocol === 'https:' && demo.pathname.endsWith('/example.html') && !demo.search);
const playwrightModule = options.playwright ? pathToFileURL(path.resolve(options.playwright)).href : 'playwright';
const {chromium} = await import(playwrightModule);
const flags = ['--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--no-proxy-server'];
if (options.angle) flags.unshift('--use-angle=' + options.angle);

const input = {
  width: 1000, height: 650, brushSize: 32, moves: 40,
  note: 'CDP mouse at 17 CSS pixel X increments, 24px sine amplitude. Per move waits two requestAnimationFrame callbacks. Instrumented frame call duration is synchronous browser-side wall time around the WASM call/response decode; neither GPU completion nor input-to-photon.',
};
const profiles = {
  round: ['round-handdrawn', 1], chalk: ['chalk-compact-v1', 3], crayon: ['crayon-wax-v1', 4],
};
const cases = [[2,'round'], [4,'crayon'], [2,'chalk'], [4,'round'], [2,'crayon'], [4,'chalk']];

// Observe the public Demo's Runtime and the existing synchronous call boundary.
// Requests, results, pointer handling and render scheduling stay on the normal paths.
async function observe(page) {
  await page.route(demo.href, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const anchor = 'const anchors = createAnchorLayer';
    assert(source.includes(anchor));
    await route.fulfill({response, body: source.replace(anchor, 'globalThis.probeSdk=sdk; ' + anchor)});
  });
  await page.route(new URL('axiom.mjs', demo).href, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const call = 'const result = JSON.parse(module.UTF8ToString(module._axiom_js_call(input, data, bytes?.length || 0)));';
    assert(source.includes(call));
    const record = `
      if (globalThis.probeCalls && (command === 'frame' || command === 'pointer')) {
        probeCalls.push({command, phase: args.phase, begin, end: performance.now(), presented: result.presented});
      }`;
    await route.fulfill({response, body: source.replace(call, 'const begin=performance.now();' + call + record)});
  });
}

async function setBrush(page, brush) {
  const [id, family] = profiles[brush];
  const info = await page.evaluate(async ({id, size}) => {
    const preset = probeSdk.brushPresets().filter(p => p.profileId === id).sort((a,b) => b.revision - a.revision)[0];
    await probeSdk.selectBrush(id, preset.revision);
    await probeSdk.selectTool('ink');
    await probeSdk.setBrushConfig({...probeSdk.readBrushConfig(), size});
    const gl = probeSdk.canvas.getContext('webgl2');
    const ext = gl.getExtension('WEBGL_debug_renderer_info');
    return {
      preset, cfg: probeSdk.readBrushConfig(), build: probeSdk.readBuildInfo(),
      gpu: ext && gl.getParameter(ext.UNMASKED_RENDERER_WEBGL),
      canvas: [gl.drawingBufferWidth, gl.drawingBufferHeight], camera: probeSdk.readState().camera,
    };
  }, {id, size: input.brushSize});
  assert.equal(info.cfg.size, input.brushSize);
  assert.equal(info.cfg.family, family);
  return info;
}

const twoRafs = page => page.evaluate(() => new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done))));

async function drawStroke(page, s) {
  const y = 214 + s * 48;
  assert(await page.evaluate(y => document.elementFromPoint(120,y) === probeSdk.canvas, y));
  await page.mouse.move(120, y);
  await page.evaluate(() => { globalThis.probeCalls = []; });
  await page.mouse.down();
  const samples = [];
  for (let i = 1; i <= input.moves; i++) {
    const start = performance.now();
    await page.mouse.move(120 + i * 17, y + 24 * Math.sin(i * 0.22));
    await twoRafs(page);
    samples.push(performance.now() - start);
  }
  const upStart = performance.now();
  await page.mouse.up();
  await twoRafs(page);
  const upTwoRafMs = performance.now() - upStart;
  await page.waitForFunction(expected => {
    const state = probeSdk.readState();
    return state.objects === expected && state.lastCommit.presentedGeneration === state.generation;
  }, s + 1, {timeout: 30000});
  const observed = await page.evaluate(() => {
    const calls = probeCalls;
    globalThis.probeCalls = null;
    const state = probeSdk.readState();
    return {calls, objects: state.objects, generation: state.generation, presentedGeneration: state.lastCommit.presentedGeneration};
  });
  assert.equal(observed.calls.filter(c => c.command === 'pointer' && c.phase === 1).length, input.moves);
  return {s, samples, upTwoRafMs, ...observed};
}

const browser = await chromium.launch({headless: true, executablePath: options.chrome, args: flags});
try {
  const raw = {head: options.revision, browser: browser.version(), input, runs: []};
  for (const [dpr, brush] of cases) {
    const context = await browser.newContext({
      viewport: {width: input.width, height: input.height},
      ignoreHTTPSErrors: options['allow-test-cert'] ?? false, deviceScaleFactor: dpr,
    });
    try {
      const page = await context.newPage();
      const errors = [];
      page.on('pageerror', error => errors.push(error.message));
      await observe(page);
      await page.goto(demo.href);
      await page.waitForFunction(() => document.querySelector('#tools')?.getAttribute('aria-busy') === 'false');
      const info = await setBrush(page, brush);
      await page.waitForTimeout(500);
      const strokes = [];
      for (let s = 0; s < 3; s++) strokes.push(await drawStroke(page, s));
      assert.deepEqual(errors, []);
      raw.runs.push({dpr, brush, info, strokes, errors});
      console.log('Captured', brush, 'DPR', dpr, info.gpu);
    } finally {
      await context.close();
    }
  }
  await mkdir(path.dirname(options.output), {recursive: true});
  await writeFile(options.output, gzipSync(JSON.stringify(raw) + '\n'));
} finally {
  await browser.close();
}

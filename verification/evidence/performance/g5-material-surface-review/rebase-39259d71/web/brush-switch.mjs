import assert from 'node:assert/strict';
import {writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [url, chrome, playwright, output] = process.argv.slice(2);
assert(url && chrome && playwright && output, 'Expected HTTPS example.html URL, Chrome binary, Playwright module, output JSON');
const {chromium} = await import(pathToFileURL(path.resolve(playwright)).href);
const cases = [
  ['round', 'chalk', 'crayon', 'chalk'],
  ['crayon', 'chalk', 'round', 'crayon'],
  ['chalk', 'crayon', 'round', 'chalk'],
];
const presets = {
  round: {id: 'round-handdrawn', revision: 4, family: 1},
  chalk: {id: 'chalk-compact-v1', revision: 3, family: 3},
  crayon: {id: 'crayon-wax-v1', revision: 3, family: 4},
};
const head = '39259d71d20b1048e0e4d86ccda1aa2a4b350abf';
const browser = await chromium.launch({executablePath: chrome, headless: true,
  args: ['--use-angle=metal', '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--no-proxy-server']});
const result = {head, browser: browser.version(), logical: [1000, 650], dpr: 4, size: 32, moves: 6, runs: []};
try {
  for (const order of cases) {
    const context = await browser.newContext({viewport: {width: 1000, height: 650}, deviceScaleFactor: 4, ignoreHTTPSErrors: true});
    const page = await context.newPage();
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await page.route(url, async route => {
      const response = await route.fetch(), source = await response.text();
      const anchor = 'const anchors = createAnchorLayer';
      assert(source.includes(anchor));
      await route.fulfill({response, body: source.replace(anchor, 'globalThis.probeSdk = sdk; ' + anchor)});
    });
    await page.route(new URL('axiom.mjs', url).href, async route => {
      const response = await route.fetch(), source = await response.text();
      const call = 'const result = JSON.parse(module.UTF8ToString(module._axiom_js_call(input, data, bytes?.length || 0)));';
      assert(source.includes(call));
      await route.fulfill({response, body: source.replace(call, `
        const begin = performance.now();
        ${call}
        if (globalThis.calls && (command === 'frame' || command === 'pointer')) {
          calls.push({command, phase: args.phase, x: args.x, y: args.y, begin, end: performance.now()});
        }`)});
    });
    await page.goto(url);
    await page.waitForFunction(() => document.querySelector('#tools')?.getAttribute('aria-busy') === 'false');
    const info = await page.evaluate(() => {
      const gl = probeSdk.canvas.getContext('webgl2'), ext = gl.getExtension('WEBGL_debug_renderer_info');
      return {build: probeSdk.readBuildInfo(), startObjects: probeSdk.readState().objects,
        gpu: ext && gl.getParameter(ext.UNMASKED_RENDERER_WEBGL), physical: [gl.drawingBufferWidth, gl.drawingBufferHeight]};
    });
    assert.equal(info.build.sourceRevision, head);
    assert.equal(info.build.dirty, false);
    assert.equal(info.startObjects, 0);
    assert.deepEqual(info.physical, [4000,2600]);
    const strokes = [];
    for (const [index, brush] of order.entries()) {
      const preset = presets[brush];
      const before = await page.evaluate(async ({id, revision}) => {
        await probeSdk.selectBrush(id, revision);
        await probeSdk.selectTool('ink');
        await probeSdk.setBrushConfig({...probeSdk.readBrushConfig(), size: 32});
        return {config: probeSdk.readBrushConfig(), objects: probeSdk.readState().objects};
      }, preset);
      assert.equal(before.objects, index);
      assert.equal(before.config.family, preset.family);
      assert.equal(before.config.size, 32);
      await page.waitForTimeout(500);
      const y = 214 + index * 36;
      assert(await page.evaluate(y => document.elementFromPoint(120,y) === probeSdk.canvas, y));
      await page.mouse.move(120, y);
      await page.evaluate(() => { globalThis.calls = []; });
      await page.mouse.down();
      const twoFrames = () => page.evaluate(() => new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done))));
      for (let i = 1; i <= result.moves; i++) {
        await page.mouse.move(120 + 17*i, y + 24*Math.sin(i * 0.22));
        await twoFrames();
      }
      await page.mouse.up();
      await twoFrames();
      await page.waitForFunction(n => {
        const s = probeSdk.readState();
        return s.objects === n && s.generation === s.lastCommit.presentedGeneration;
      }, index + 1);
      const data = await page.evaluate(() => {
        const captured = calls; globalThis.calls = null;
        const s = probeSdk.readState();
        return {captured, objects: s.objects, generation: s.generation, presented: s.lastCommit.presentedGeneration};
      });
      const pointers = data.captured.filter(c => c.command === 'pointer');
      assert.deepEqual(pointers.map(c => c.phase), [0,1,1,1,1,1,1,2]);
      const moveFrames = [];
      for (const move of pointers.slice(1,-1)) {
        const frame = data.captured[data.captured.indexOf(move) + 1];
        assert.equal(frame.command, 'frame');
        moveFrames.push({x: move.x, y: move.y, begin: frame.begin, end: frame.end});
      }
      strokes.push({brush, preset, family: before.config.family, size: before.config.size,
        objects: data.objects, generation: data.generation, presented: data.presented, moveFrames});
    }
    assert.deepEqual(errors, []);
    result.runs.push({info, order, strokes, errors});
    await context.close();
  }
  await writeFile(output, JSON.stringify(result, null, 2) + '\n');
} finally {
  await browser.close();
}

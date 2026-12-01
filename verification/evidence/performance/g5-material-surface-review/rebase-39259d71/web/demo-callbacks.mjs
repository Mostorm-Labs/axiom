import assert from 'node:assert/strict';
import {writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [url, chrome, playwright, output] = process.argv.slice(2);
assert(url && chrome && playwright && output, 'Expected HTTPS example.html URL, Chrome binary, Playwright module, output JSON');
const {chromium} = await import(pathToFileURL(path.resolve(playwright)).href);
const browser = await chromium.launch({
  executablePath: chrome, headless: true,
  args: ['--use-angle=metal', '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--no-proxy-server'],
});
try {
  const page = await browser.newPage({viewport: {width: 1000, height: 650}, deviceScaleFactor: 4, ignoreHTTPSErrors: true});
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route(url, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const anchor = 'const anchors = createAnchorLayer';
    const options = 'onChange: show,\n    onFrame: () => { scheduleShapeToolbar(); scheduleVideoToolbar(); }';
    assert(source.includes(anchor) && source.includes(options));
    const instrumented = source.replace(anchor, 'globalThis.probeSdk = sdk; ' + anchor).replace(options, `
      onChange: state => {
        const begin = performance.now();
        show(state);
        if (globalThis.callbackSamples) callbackSamples.push({name: 'onChange', begin, end: performance.now()});
      },
      onFrame: () => {
        const begin = performance.now();
        scheduleShapeToolbar(); scheduleVideoToolbar();
        if (globalThis.callbackSamples) callbackSamples.push({name: 'onFrame', begin, end: performance.now()});
      }`);
    await route.fulfill({response, body: instrumented});
  });
  await page.goto(url);
  await page.waitForFunction(() => document.querySelector('#tools')?.getAttribute('aria-busy') === 'false');
  const setup = await page.evaluate(async () => {
    await probeSdk.selectBrush('crayon-wax-v1', 3);
    await probeSdk.selectTool('ink');
    await probeSdk.setBrushConfig({...probeSdk.readBrushConfig(), size: 32});
    return {build: probeSdk.readBuildInfo(), brush: probeSdk.readBrushConfig(), dpr: devicePixelRatio};
  });
  await page.waitForTimeout(500);
  const strokes = [];
  const twoFrames = () => page.evaluate(() => new Promise(done => requestAnimationFrame(() => requestAnimationFrame(done))));
  for (let s = 0; s < 3; s++) {
    const y = 214 + s * 48;
    assert(await page.evaluate(y => document.elementFromPoint(120, y) === probeSdk.canvas, y));
    await page.mouse.move(120, y);
    await page.evaluate(() => { globalThis.callbackSamples = []; });
    await page.mouse.down();
    for (let i = 1; i <= 40; i++) {
      await page.mouse.move(120 + i * 17, y + 24 * Math.sin(i * 0.22));
      await twoFrames();
    }
    const writing = await page.evaluate(() => callbackSamples.splice(0));
    await page.mouse.up();
    await twoFrames();
    await page.waitForFunction(n => {
      const state = probeSdk.readState();
      return state.objects === n && state.generation === state.lastCommit.presentedGeneration;
    }, s + 1);
    const release = await page.evaluate(() => {
      const result = callbackSamples;
      globalThis.callbackSamples = null;
      return result;
    });
    strokes.push({writing, release});
  }
  assert.deepEqual(errors, []);
  await writeFile(output, JSON.stringify({browser: browser.version(), setup, strokes, errors}, null, 2) + '\n');
} finally {
  await browser.close();
}

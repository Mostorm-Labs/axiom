// Pen and two real DOM touch contacts on the installed Demo SDK. The screen
// samples come from Chrome's compositor, separate from Runtime submissions.
// G5_CHECK_PREVIEW_WARMUP=1 with G5_BRUSH=chalk-compact-v1 or crayon-wax-v1
// checks a settled brush switch. Leave it off for cold or zero-delay runs.
// For the restored board (5) run with G5_COLD_START_DELAY_MS=0 and
// G5_MAX_INK_PINCH_GAP_MS=300 to catch a freeze after the first stroke.
// G5_EXTRA_PATHS=32 crosses the old 128-object cutoff on board (5).
// G5_CACHE_PROFILE=extreme repeats the same gesture with a larger cache.
// G5_FIRST_STROKE_STEPS=18 starts the pinch after just 152 ms of ink. On
// board (5) pair it with zero delay and G5_MAX_INK_PINCH_GAP_MS=150.
// Separately, G5_CHECK_STATIONARY_HANDOFF=1 holds both contacts until the
// first stroke is presented. That run measures a delayed first move.
import assert from 'node:assert/strict';
import {mkdir, writeFile} from 'node:fs/promises';
import {createRequire} from 'node:module';
import path from 'node:path';
import {setTimeout as sleep} from 'node:timers/promises';
import {pathToFileURL} from 'node:url';
import {openColdBoard, waitForCameraFrame} from './cold_erase_navigation.mjs';

const [url, board, output] = process.argv.slice(2);
assert(output, 'usage: node ink_pinch_navigation.mjs <demo URL> <board.axiom-debug> <output dir>');
const moduleUrl = process.env.AXIOM_PLAYWRIGHT_MODULE
  ? pathToFileURL(path.resolve(process.env.AXIOM_PLAYWRIGHT_MODULE))
  : new URL('../../node_modules/playwright/index.mjs', import.meta.url);
const {chromium} = await import(moduleUrl);
const require = createRequire(moduleUrl);
const {PNG} = require(path.join(path.dirname(require.resolve('playwright-core/package.json')), 'lib/utilsBundle.js'));
const viewport = {width: 1194, height: 834};
const {width, height} = viewport;
const dpr = Number(process.env.G5_DPR ?? 2);
const brush = process.env.G5_BRUSH ?? 'round-handdrawn';
const checkWarmup = process.env.G5_CHECK_PREVIEW_WARMUP === '1';
const checkStationary = process.env.G5_CHECK_STATIONARY_HANDOFF === '1';
if (checkWarmup) assert(['chalk-compact-v1', 'crayon-wax-v1'].includes(brush), 'select a textured brush');
// Decrease this on narrow drawings to keep content in view after pinch-in.
const panPixels = Number(process.env.G5_PAN_PIXELS ?? 180);
const delay = Number(process.env.G5_COLD_START_DELAY_MS ?? 1300);
const maxGap = Number(process.env.G5_MAX_INK_PINCH_GAP_MS ?? Infinity);
const cacheProfile = process.env.G5_CACHE_PROFILE;
const firstStrokeSteps = Number(process.env.G5_FIRST_STROKE_STEPS ?? 100);
assert(Number.isSafeInteger(firstStrokeSteps) && firstStrokeSteps > 0, 'G5_FIRST_STROKE_STEPS must be positive');
const extraPaths = Number(process.env.G5_EXTRA_PATHS ?? 0);
assert(Number.isSafeInteger(extraPaths) && extraPaths >= 0, 'G5_EXTRA_PATHS must be a nonnegative integer');
assert(maxGap > 0, 'G5_MAX_INK_PINCH_GAP_MS must be positive');
assert(Number.isFinite(delay) && delay >= 0 && Number.isFinite(dpr) && dpr > 0);
assert(panPixels > 0 && panPixels < width / 2 - 105);
await mkdir(output, {recursive: true});

function stats(times, {start, end}) {
  const boundaries = [start, ...times, end];
  return {updates: times.length, firstMs: times.length ? Math.round(times[0] - start) : null,
    maxGapMs: Math.round(Math.max(...boundaries.slice(1).map((t, i) => t - boundaries[i])))};
}

function sample({at, data}, initial) {
  const image = PNG.sync.read(Buffer.from(data, 'base64'));
  let nonWhite = 0, red = 0, nearDown = 0;
  // Exclude the SDK's stationary focus border.
  for (let y = 2; y < image.height - 2; ++y) for (let x = 2; x < image.width - 2; ++x) {
    const i = (y * image.width + x) * 4;
    const r = image.data[i], g = image.data[i + 1], b = image.data[i + 2];
    if (Math.min(r, g, b) < 225) ++nonWhite;
    if (r > 120 && r > g + 45 && r > b + 45) ++red;
    // A focus outline alone can change the screen. The preview tint can
    // differ from the final paint, so detect a pixel change at the pen tip.
    if (initial && Math.abs(x / image.width - .20) < .025 && Math.abs(y / image.height - .49) < .05 &&
        Math.max(Math.abs(r - initial[i]), Math.abs(g - initial[i + 1]), Math.abs(b - initial[i + 2])) >= 24)
      ++nearDown;
  }
  return {at, nonWhite, red, nearDown};
}

const browser = await chromium.launch({executablePath: process.env.AXIOM_CHROME,
  args: process.platform === 'darwin' ? ['--use-angle=metal'] : []});
try {
  const options = {viewport, hasTouch: true, deviceScaleFactor: dpr, ignoreHTTPSErrors: true};
  let input = board;
  if (extraPaths) {
    // Generate the larger fixture with public commands in a separate browser
    // context. The measured restore gets fresh GPU contexts and a cold cache.
    const setup = await browser.newPage(options);
    await openColdBoard(setup, url, board, null, viewport, cacheProfile);
    const [file] = await Promise.all([setup.waitForEvent('download', {timeout: 90000}),
      setup.evaluate(async count => {
        const {captureBoardFile} = await import('./api/demo-board-file.mjs');
        await matrixRuntime.selectTool('select');
        const before = matrixRuntime.readState().objects;
        const commands = [{op: 'move', point: [0, 0]}, {op: 'line', point: [18, 0]},
          {op: 'line', point: [18, 12]}, {op: 'line', point: [0, 12]}, {op: 'close'}];
        for (let i = 0; i < count; ++i) {
          await matrixRuntime.createVectorPath({commands, x: 425 + 24 * (i % 8), y: 452 + 18 * Math.floor(i / 8)});
        }
        await matrixRuntime.selectTool('ink');
        if (matrixRuntime.readState().objects !== before + count) throw Error('missing extra paths');
        const blob = await captureBoardFile(matrixRuntime, matrixRuntime.diagnostics.readCacheProfile().profile);
        const a = document.createElement('a');
        a.href = URL.createObjectURL(blob);
        a.download = 'expanded.axiom-debug';
        a.click();
      }, extraPaths)]);
    input = path.join(output, 'expanded.axiom-debug');
    assert.notEqual(path.resolve(input), path.resolve(board), 'use a separate output directory');
    await file.saveAs(input);
    await setup.close();
  }
  const page = await browser.newPage(options);
  const errors = [], stages = [], images = [];
  page.on('pageerror', e => errors.push(e.message));
  await page.route(new URL('axiom.mjs', url).href, async route => {
    const response = await route.fetch({timeout: 60000});
    const source = await response.text(), hook = "const frame = call('frame');";
    assert(source.includes(hook), 'missing installed frame report');
    await route.fulfill({response, body: source.replace(hook, `
      const start = performance.now();
      ${hook}
      matrixTrace.frames.push({at: performance.timeOrigin + performance.now(), ms: performance.now() - start,
        viewport: frame.submittedViewport, count: Number(frame.presented), pending: frame.pending, retry: frame.retry});
    `)});
  });
  if (checkWarmup) await page.addInitScript(() => {
    // Observe only this page's preview context, independently of canonical
    // shaders compiled while the imported document is being painted.
    window.previewLinks = [];
    const link = WebGL2RenderingContext.prototype.linkProgram;
    WebGL2RenderingContext.prototype.linkProgram = function(program) {
      if (this.canvas.id?.endsWith('-preview')) previewLinks.push(performance.timeOrigin + performance.now());
      return link.call(this, program);
    };
  });
  const {target} = await openColdBoard(page, url, input, null, viewport, cacheProfile);
  // Start the optional check in ink mode so the normal selectTool below
  // repeats the current tool. Neither that nor a preset change needs to
  // present a second copy of the restored board.
  let settledCount;
  if (checkWarmup) {
    await page.evaluate(() => matrixRuntime.selectTool('ink'));
    const settled = await waitForCameraFrame(page, target, {settled: true});
    settledCount = settled.count;
  }
  const before = await page.evaluate(async profileId => {
    await matrixRuntime.selectTool('ink');
    const revisions = matrixRuntime.brushPresets().filter(p => p.profileId === profileId).map(p => p.revision);
    if (!revisions.length) throw Error('unavailable brush ' + profileId);
    const revision = Math.max(...revisions);
    await matrixRuntime.selectBrush(profileId, revision);
    await matrixRuntime.setBrushConfig({...matrixRuntime.readBrushConfig(), size: 7, color: [.9, .05, .05, 1]});
    for (const type of ['pointerdown', 'pointermove', 'pointerup', 'pointercancel']) {
      window.addEventListener(type, e => matrixTrace.events.push({at: performance.timeOrigin + performance.now(),
        type, tool: e.pointerType, id: e.pointerId}), true);
    }
    const {generation, objects} = matrixRuntime.readState();
    return {generation, objects, profileId, revision, build: matrixRuntime.readBuildInfo(),
      profile: matrixRuntime.diagnostics.readCacheProfile().profile};
  }, brush);
  if (cacheProfile) assert.equal(before.profile, cacheProfile);
  await waitForCameraFrame(page, target);
  const cdp = await page.context().newCDPSession(page);
  cdp.on('Page.screencastFrame', e => {
    void cdp.send('Page.screencastFrameAck', {sessionId: e.sessionId}).catch(() => {});
    if (e.data !== images.at(-1)?.data) images.push({at: e.metadata.timestamp * 1000, data: e.data});
  });
  await cdp.send('Page.startScreencast', {format: 'png', maxWidth: 480, maxHeight: 340, everyNthFrame: 1});
  await sleep(delay);
  if (checkWarmup) {
    const idle = await page.evaluate(() => {
      const {generation, objects} = matrixRuntime.readState();
      const overlay = document.querySelector('#board canvas[id$="-preview"]');
      return {generation, objects, hidden: getComputedStyle(overlay).visibility === 'hidden',
        count: matrixTrace.frames.at(-1).count};
    });
    assert.deepEqual(idle, {generation: before.generation, objects: before.objects, hidden: true, count: settledCount});
  }

  // Keep sending at the input cadence when the renderer is busy. Measure
  // through the scheduled release, without counting late frames as feedback.
  async function gesture(name, steps, interval, send) {
    const start = Date.now(), pending = [];
    for (let i = 0; i <= steps + 1; ++i) {
      const wait = start + i * interval - Date.now();
      if (wait > 0) await sleep(wait);
      pending.push(send(i === 0 ? 0 : i > steps ? 2 : 1, Math.min(i / steps, 1)));
      if (i === 0) await pending[0];
    }
    await Promise.all(pending);
    stages.push({name, start, end: start + (steps + 1) * interval, acknowledged: Date.now()});
  }
  const pen = (name, phase, steps) => gesture(name, steps, 8, (i, t) => cdp.send('Input.dispatchMouseEvent', {
    type: ['mousePressed', 'mouseMoved', 'mouseReleased'][i], pointerType: 'pen', force: i === 2 ? 0 : .56,
    button: 'left', buttons: i === 2 ? 0 : 1, clickCount: i === 1 ? 0 : 1,
    x: width * (.2 + .6 * t), y: height * (.49 + .17 * Math.sin(12 * t + phase)),
  }));
  const touch = (i, dx, dy, half) => cdp.send('Input.dispatchTouchEvent', {
    type: ['touchStart', 'touchMove', 'touchEnd'][i],
    touchPoints: i === 2 ? [] : [-1, 1].map((side, j) => ({
      id: 11 + j, x: width / 2 + dx + side * half, y: height / 2 + dy, radiusX: 8, radiusY: 8,
    })),
  });
  const pinch = (name, factor, started = false) => gesture(name, 44, 17, (i, t) =>
    started && i === 0 ? Promise.resolve() : touch(i, 0, 0, width * .36 / Math.max(1, factor) * factor ** t));
  const pan = (name, sign) => gesture(name, 27, 17, (i, t) =>
    touch(i, sign * t * panPixels, sign * t * panPixels / 3, 105));
  await pen('draw', 0, firstStrokeSteps);
  let stationaryHandoffMs;
  if (checkStationary) {
    const down = Date.now();
    await touch(0, 0, 0, width * .36);
    // Holding still must eventually retire the preview without waiting
    // for a camera change or lifting either finger.
    await page.waitForFunction(({generation, objects}) => {
      const state = matrixRuntime.readState();
      const preview = document.querySelector('#board canvas[id$="-preview"]');
      return state.activeContacts === 2 && state.objects === objects + 1 &&
        state.generation !== generation && state.lastCommit.presentedGeneration === state.generation &&
        getComputedStyle(preview).visibility === 'hidden';
    }, before, {timeout: 10000});
    stationaryHandoffMs = Date.now() - down;
    assert.equal(await page.evaluate(() => matrixRuntime.readState().camera.scale), target.scale);
  }
  await pinch('out', .121, checkStationary);
  await pan('pan', 1);
  await pinch('in', 7.8);
  await pan('pan-back', -1);
  await pen('draw-again', 3, 80);
  await pinch('out-again', .22);
  await pan('pan-final', -1);
  await cdp.send('Page.stopScreencast');
  const finalCamera = await page.evaluate(() => matrixRuntime.readState().camera);
  await waitForCameraFrame(page, finalCamera, {settled: true, generationBeforeEdit: before.generation});
  const {trace, after, previewLinks} = await page.evaluate(() => {
    const {generation, objects, activeContacts, lastCommit} = matrixRuntime.readState();
    return {trace: matrixTrace, previewLinks: window.previewLinks,
      after: {generation, objects, activeContacts, shown: lastCommit.presentedGeneration}};
  });
  images.sort((a, b) => a.at - b.at);
  const initial = images.findLast(image => image.at < stages[0].start);
  const paper = initial && PNG.sync.read(Buffer.from(initial.data, 'base64')).data;
  const pixels = images.map(image => sample(image, image.at >= stages[0].start && image.at <= stages[0].end ? paper : null));
  const firstInk = pixels.find(p => p.nearDown >= 4);
  const firstInkMs = firstInk ? Math.round(firstInk.at - stages[0].start) : null;
  console.log({brush, firstInkMs});
  const rows = stages.map(stage => {
    const during = x => x.at >= stage.start && x.at <= stage.end;
    const changed = trace.frames.filter((f, i) => {
      const a = trace.frames[i - 1]?.viewport, b = f.viewport;
      if (!during(f) || !a || !b) return false;
      if (stage.name.startsWith('pan')) {
        const sign = stage.name === 'pan' ? 1 : -1;
        return Math.abs(b[0] - a[0]) < .0001 && sign * (b[4] - a[4]) > .1;
      }
      return stage.name === 'in' ? b[0] > a[0] : b[0] < a[0];
    });
    const screen = pixels.filter(during);
    return {...stage, screen: stats(screen.map(p => p.at), stage),
      submits: stage.name.startsWith('draw') ? null : stats(changed.map(f => f.at), stage),
      emptyFrames: screen.filter(p => !p.nonWhite).length};
  });
  console.table(rows.map(r => ({name: r.name, ...r.screen, submits: r.submits?.updates ?? '-', empty: r.emptyFrames})));
  await writeFile(path.join(output, 'pinch.json'), JSON.stringify({before, after, finalCamera, viewport, dpr,
    delay, panPixels, firstStrokeSteps, extraPaths, rows, pixels, trace, errors, previewLinks, firstInkMs,
    stationaryHandoffMs}, null, 2));
  await page.screenshot({path: path.join(output, 'final.png')});
  assert.deepEqual([...errors, ...trace.errors], []);
  assert.equal(after.activeContacts, 0);
  assert.equal(after.objects, before.objects + 2);
  assert.equal(after.generation, after.shown);
  if (checkWarmup) {
    const firstDown = trace.events.find(e => e.type === 'pointerdown' && e.tool === 'pen').at;
    assert.ok(previewLinks.some(at => at < firstDown), 'no preview program linked during idle frames');
    assert.equal(previewLinks.filter(at => at >= firstDown && at <= stages[0].end).length, 0,
      'the first stroke linked preview programs');
    assert.ok(firstInk, 'no visible ink at the initial pen position');
  }
  assert.equal(trace.events.filter(e => e.type === 'pointerdown' && e.tool === 'touch').length, 12);
  assert.equal(trace.events.filter(e => e.type === 'pointerdown' && e.tool === 'pen').length, 2);
  assert.ok(Math.abs(finalCamera.scale - 3 * .121 * 7.8 * .22) < .01, 'pinch did not reach its target');
  for (const row of rows) {
    assert.ok(!row.emptyFrames, row.name + ' showed blank paper, check the gesture path and G5_PAN_PIXELS');
    assert.ok(row.screen.maxGapMs <= maxGap, row.name + ' screen gap ' + row.screen.maxGapMs + ' ms');
    if (row.submits) assert.ok(row.submits.maxGapMs <= maxGap,
      row.name + ' camera submission gap ' + row.submits.maxGapMs + ' ms');
    assert.ok(row.screen.updates >= 2, row.name + ' missing visible feedback');
    if (row.submits) assert.ok(row.submits.updates >= 2, row.name + ' missing intermediate camera submissions');
  }
} finally {
  await browser.close();
}

import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import { createRequire } from 'node:module';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { setTimeout as sleep } from 'node:timers/promises';
import { checkEraseCut, coldNavigation, openColdBoard, visiblePan, waitForCameraFrame } from './cold_erase_navigation.mjs';
import { beginEraseAudit, finishEraseAudit, observeEraseImport, observeEraseInput, validateCandidateAudit } from './erase_commit_audit.mjs';

const [url, board, gesture, output, selector = '.*'] = process.argv.slice(2);
if (!output) {
  throw Error('usage: node erase_navigation_matrix.mjs <demo URL> <board.axiom-debug> <gesture.json> <output dir> [case regex]');
}
// G5_MATRIX_SCENARIO=cold-zoom-out uses a fresh 300% restore per case. In
// this mode '-' selects a viewport-relative sweep. A gesture file may supply
// {camera:{x,y,scale:3}, points:[[worldX,worldY],...], diameter}.
const scenario = process.env.G5_MATRIX_SCENARIO ?? 'matrix';
assert(['matrix', 'cold-zoom-out'].includes(scenario), 'unknown G5_MATRIX_SCENARIO');
const cold = scenario === 'cold-zoom-out';
// G5_ERASE_COMMIT_AUDIT=1 records canonical results. Set G5_ERASE_REFERENCE
// to the original matrix.json to require equivalent results and pthread work.
const referencePath = process.env.G5_ERASE_REFERENCE;
const audit = Boolean(referencePath) || process.env.G5_ERASE_COMMIT_AUDIT === '1';
const reference = referencePath ? JSON.parse(await fs.readFile(referencePath, 'utf8')) : null;
if (audit) assert(!cold, 'commit audit requires the imported-board navigation matrix');
const coldStartDelayMs = Number(process.env.G5_COLD_START_DELAY_MS ?? 1200);
if (cold) assert(Number.isSafeInteger(coldStartDelayMs) && coldStartDelayMs >= 0,
  'G5_COLD_START_DELAY_MS must be a nonnegative integer');
const { points, diameter, camera } = cold && gesture === '-' ? {diameter: 18} : JSON.parse(await fs.readFile(gesture, 'utf8'));
assert(cold && gesture === '-' || points.length > 1 && points.every(p => p.length === 2 && p.every(Number.isFinite)));
assert(Number.isFinite(diameter) && diameter > 0);
if (cold && camera) assert(camera.scale === 3 && Number.isFinite(camera.x) && Number.isFinite(camera.y));
const playwrightUrl = process.env.AXIOM_PLAYWRIGHT_MODULE
  ? pathToFileURL(path.resolve(process.env.AXIOM_PLAYWRIGHT_MODULE))
  : new URL('../../node_modules/playwright/index.mjs', import.meta.url);
const { chromium } = await import(playwrightUrl);
const require = createRequire(playwrightUrl);
const core = path.dirname(require.resolve('playwright-core/package.json'));
const { PNG } = require(path.join(core, 'lib/utilsBundle.js'));
const browser = await chromium.launch({
  executablePath: process.env.AXIOM_CHROME,
  args: process.platform === 'darwin' ? ['--use-angle=metal'] : [],
});
const deviceScaleFactor = Number(process.env.G5_DPR ?? 2);
const eraseInput = process.env.G5_ERASE_INPUT ?? 'touch';
assert(['touch', 'mouse'].includes(eraseInput));
const erasePacing = process.env.G5_ERASE_PACING ?? (eraseInput === 'mouse' ? 'fixed' : 'acknowledged');
assert(['fixed', 'acknowledged'].includes(erasePacing));
const viewport = { width: cold ? 711 : 1408, height: 901 };
const cases = [];
for (const initial of ['fresh-erase', 'settled-erase', 'no-new-erase']) {
  for (const first of ['out', 'in']) {
    for (const gap of ['immediate', 'pause', 'exact']) {
      for (const pan of ['wheel', 'flick']) cases.push({ initial, first, gap, pan });
    }
  }
}
for (const first of ['out', 'in']) {
  for (const gap of ['immediate', 'exact']) cases.push({ initial: 'fresh-erase', first, gap, pan: 'hand' });
}
const matches = new RegExp(selector);
const candidates = cold ? ['no-new-erase', 'fresh-erase', 'settled-erase'].map(initial =>
  ({initial, first: 'out', gap: 'immediate', pan: 'two-finger'})) : cases;
const expected = new Map(reference?.results.map(row => [row.id,
  !row.failure && !row.errors?.length && row.eraseAudit]));
const chosen = candidates.map(c => ({ ...c, id: [c.initial, c.first, c.gap, c.pan].join('/') }))
  .filter(c => matches.test(c.id) && (!audit || c.initial !== 'no-new-erase') &&
    (!reference || selector !== '.*' || expected.has(c.id)));
assert(chosen.length, 'no matrix case matched');
if (reference) assert(chosen.every(c => expected.has(c.id) && expected.get(c.id)), 'missing reference audit');
await fs.mkdir(output, { recursive: true });
const results = [];
let coldControl;
const now = Date.now;
const equivalent = (m, c) => m && Math.abs(m[0] - c.scale) < .002 &&
  Math.abs(m[4] - c.x) < .2 && Math.abs(m[5] - c.y) < .2;

function sampleImage(data) {
  const { width, height, data: pixels } = PNG.sync.read(Buffer.from(data, 'base64'));
  const samples = [];
  for (let y = Math.round(height * .17); y < height * .83; y += 3) {
    for (let x = Math.round(width * .12); x < width * .88; x += 3) {
      const i = (y * width + x) * 4;
      samples.push((pixels[i] + pixels[i + 1] + pixels[i + 2]) / 3);
    }
  }
  return samples;
}

function summarize(stage, trace, pixels) {
  const end = stage.inputEnd + 35;
  const inWindow = trace.frames.filter(f => f.at >= stage.start && f.at <= end);
  const submits = [];
  let lastPose = [stage.from.scale, 0, 0, stage.from.scale, stage.from.x, stage.from.y];
  for (const frame of inWindow) {
    const m = frame.viewport;
    const expectedScale = stage.name.startsWith('pan') ? Math.abs(m?.[0] - stage.from.scale) < .002 :
      stage.name.startsWith('zoom-in') ? m?.[0] > stage.from.scale :
      stage.name.startsWith('zoom-out') && m?.[0] < stage.from.scale;
    if (expectedScale && m.some((v, i) => Math.abs(v - lastPose[i]) > .05)) {
      submits.push(frame.at);
      lastPose = m;
    }
  }
  const before = pixels.findLast(f => f.at < stage.start);
  let previous = before?.samples;
  const changed = [];
  for (const image of pixels.filter(f => f.at >= stage.start && f.at <= end)) {
    if (previous && previous.length === image.samples.length) {
      const delta = image.samples.reduce((n, v, i) => n + Number(Math.abs(v - previous[i]) > 24), 0);
      if (delta >= Math.max(6, previous.length * .003)) {
        changed.push(image.at);
        previous = image.samples;
      }
    } else previous = image.samples;
  }
  const moved = submits.length || stage.from.x !== stage.to.x ||
    stage.from.y !== stage.to.y || stage.from.scale !== stage.to.scale;
  const response = moved ? submits[0] ?? trace.frames.find(f => f.at >= end && equivalent(f.viewport, stage.to))?.at : undefined;
  const overlaps = trace.long.filter(({ at, duration }) => at + duration >= stage.start && at <= end);
  return {
    firstCameraSubmitMs: response === undefined ? null : Math.round(response - stage.start),
    cameraSubmissionsInWindow: submits.length,
    firstScreenChangeMs: changed.length ? Math.round(changed[0] - stage.start) : null,
    screenChangesInWindow: changed.length,
    maxInputAckMs: Math.max(0, ...stage.inputs.map(p => p.ack - p.at)),
    longTasks: overlaps.map(({ at, duration }) => [Math.round(at - stage.start), duration]),
  };
}

async function run(selected) {
  const page = await browser.newPage({ viewport, deviceScaleFactor, hasTouch: true, ignoreHTTPSErrors: true });
  const errors = [];
  const images = [];
  const record = { ...selected, stages: [], errors };
  const seenWasm = new Set();
  page.on('pageerror', e => errors.push(e.message));
  page.on('response', response => {
    if (response.url().endsWith('/axiom.wasm') && response.ok()) seenWasm.add(response.url());
  });
  try {
    // Observe the matching Demo SDK and its private frame report in the test page.
    // Input still traverses real DOM events and the ordinary Runtime owner.
    const instrument = (asset, rewrite) => page.route(new URL(asset, url).href, async route => {
      try {
        const response = await route.fetch({ maxRetries: 2 });
        const source = await response.text();
        await route.fulfill({ response, body: rewrite(source) });
      } catch (error) {
        errors.push(String(error));
        await route.abort('failed').catch(() => {});
      }
    });
    if (!cold) {
      await instrument('diagnostics/demo-runtime.mjs', source => {
        assert(source.includes('return runtime;'), 'missing Demo runtime hook');
        return source.replace('return runtime;', 'globalThis.matrixRuntime=runtime;return runtime;');
      });
      await instrument('demo-diagnostics.mjs', source => {
        const ready = '    return runtime;\n  } catch (error)';
        assert(source.includes(ready), 'missing Demo board import completion');
        if (audit) source = observeEraseImport(source);
        return source.replace(ready, '    globalThis.matrixRuntime=runtime;\n' + ready);
      });
    }
    await instrument('axiom.mjs', source => {
      const frameCall = "const frame = call('frame');";
      assert(source.includes(frameCall), 'missing frame report hook');
      if (audit) source = observeEraseInput(source);
      return source.replace(frameCall, `
        const at = performance.timeOrigin + performance.now();
        ${frameCall}
        ${cold ? "if (mount.id === 'board')" : ''} globalThis.matrixTrace?.frames.push({at, duration: performance.timeOrigin + performance.now() - at,
          viewport:frame.submittedViewport,count:Number(frame.presented),pending:frame.pending,retry:frame.retry});
      `);
    });
    let frame;
    if (cold) {
      record.restore = await openColdBoard(page, url, board, camera, viewport);
      frame = page.mainFrame();
    } else {
      await page.goto(url);
      const newHost = await page.locator('#demo-board-root').count();
      if (newHost) {
        await page.waitForFunction(() => {
          const error = document.querySelector('#status[data-error="true"]');
          if (error) throw Error(error.textContent);
          return document.querySelector('#tools[aria-busy="false"]');
        }, undefined, {timeout: 65000, polling: 30});
        await page.locator('#debug-file').setInputFiles(board);
        const active = 'iframe.axiom-demo-board-frame:not([data-loading]):not([inert])';
        await page.waitForFunction(selector => {
          const error = document.querySelector('#diagnostic-status[data-error="true"]');
          if (error) throw Error(error.textContent);
          return document.querySelector(selector)?.contentDocument?.querySelector('#diagnostic-status')
            ?.textContent.includes('从诊断文件恢复');
        }, active, {timeout: 65000, polling: 30});
        frame = await (await page.locator(active).elementHandle()).contentFrame();
        const diagnosticClose = frame.locator('#diagnostic-close');
        if (await diagnosticClose.isVisible()) await diagnosticClose.click();
      } else {
        const status = phrase => page.waitForFunction(text => {
          const label = document.querySelector('#diagnostic-status');
          if (label?.dataset.error === 'true') throw Error(label.textContent);
          return label?.textContent.includes(text);
        }, phrase, { timeout: 30000, polling: 30 });
        await status('已就绪');
        await page.locator('#debug-file').setInputFiles(board);
        await status('从诊断文件恢复');
        frame = page.frames().find(f => f.url().includes('/diagnostic-board.html'));
      }
    }
    assert(frame, 'missing Demo board');
    const canvas = await frame.locator('canvas').first().boundingBox();
    assert(canvas?.width > 500, 'missing board canvas');
    if (cold) assert(canvas.x === 0 && canvas.y === 0 && canvas.width === viewport.width && canvas.height === viewport.height,
      'cold screencast registration requires the full-screen board');
    const runtime = (fn, arg) => frame.evaluate(fn, arg);
    const read = () => runtime(() => {
      const s = matrixRuntime.readState();
      return { camera: s.camera, objects: s.objects, generation: s.generation, activeContacts: s.activeContacts,
        presented: s.lastCommit.presentedGeneration, intents: s.pending?.intents?.length ?? 0,
        pendingRevision: s.pending?.revision, intentPhases: s.pending?.intents?.map(i => i.phase),
        count: matrixTrace.frames.at(-1)?.count ?? 0 };
    });
    record.build = await runtime(() => matrixRuntime.readBuildInfo());
    record.wasm = [...seenWasm];
    await runtime(async ({size, cold}) => {
      if (!cold) window.matrixTrace = { frames: [], long: [], events: [] };
      const stamp = () => performance.timeOrigin + performance.now();
      new PerformanceObserver(data => {
        for (const e of data.getEntries()) matrixTrace.long.push({ at: performance.timeOrigin + e.startTime, duration: e.duration });
      }).observe({ type: 'longtask' });
      for (const type of ['pointerdown', 'pointermove', 'pointerup', 'wheel']) {
        matrixRuntime.canvas.addEventListener(type, e => {
          matrixTrace.events.push([stamp(), type, e.clientX, e.clientY, e.deltaX, e.deltaY, e.ctrlKey, e.buttons,
            type === 'pointerdown' || type === 'pointerup' ? matrixRuntime.readState().activeContacts : null,
            ...(cold ? [e.pointerType, e.pointerId, type === 'wheel' ? matrixRuntime.readState().pending?.intents?.length ?? 0 : null] : [])]);
        }, true);
      }
      await matrixRuntime.setEraser({ mode: 2, diameter: size });
      await matrixRuntime.selectTool('partialEraser');
    }, {size: diameter, cold});
    const cdp = await page.context().newCDPSession(page);
    cdp.on('Page.screencastFrame', e => {
      void cdp.send('Page.screencastFrameAck', { sessionId: e.sessionId }).catch(() => {});
      images.push({ at: e.metadata.timestamp * 1000, data: e.data });
    });
    await cdp.send('Page.startScreencast', { format: 'png', maxWidth: cold ? 410 : 342, maxHeight: cold ? 520 : 238, everyNthFrame: 1 });
    const center = { x: canvas.x + canvas.width * (cold ? .5 : .52), y: canvas.y + canvas.height * (cold ? .5 : .54) };
    const mouse = (type, x, y, args = {}) => cdp.send('Input.dispatchMouseEvent', { type, x, y, ...args });
    const wheel = (deltaX, deltaY, ctrl = false) => mouse('mouseWheel', center.x, center.y,
      { deltaX, deltaY, modifiers: ctrl ? 2 : 0 });
    const exact = async (stage, requireEdit = false, timeout = 8000) => {
      try {
        const handle = await frame.waitForFunction(({ before, camera, priorGeneration, started }) => {
          const s = matrixRuntime.readState();
          const f = matrixTrace.frames.findLast((r, i, all) => r.at >= started &&
            r.count > Math.max(before, all[i - 1]?.count ?? 0) && r.viewport &&
            Math.abs(r.viewport[0] - camera.scale) < .002 && Math.abs(r.viewport[4] - camera.x) < .2 &&
            Math.abs(r.viewport[5] - camera.y) < .2);
          if (!f || (priorGeneration !== undefined &&
              (s.generation === priorGeneration || s.generation !== s.lastCommit.presentedGeneration ||
              s.pending?.intents?.length))) return false;
          return f;
        }, { before: stage.count, camera: stage.to, priorGeneration: requireEdit ? record.initialState?.generation : undefined,
          started: stage.start }, { timeout, polling: 25 });
        stage.canonical = await handle.jsonValue();
      } catch (err) {
        if (err.name !== 'TimeoutError') throw err;
        stage.exactTimedOut = true;
      }
    };
    const sequence = async (name, schedule, gap, knownBefore) => {
      const before = knownBefore ?? await read();
      const stage = { name, gap, from: before.camera, before, count: before.count, start: now(), inputs: [] };
      record.stages.push(stage);
      const t = performance.now();
      const send = async ([offset, action], i) => {
        await sleep(Math.max(0, t + offset - performance.now()));
        const at = now();
        await action();
        stage.inputs[i] = { at, ack: now() };
      };
      if (name === 'erase' && erasePacing === 'fixed') {
        // Establish capture, then simulate the input clock independently of
        // any delay with which the browser acknowledges each move.
        await send(schedule[0], 0);
        await Promise.all(schedule.slice(1).map((event, i) => send(event, i + 1)));
      } else {
        for (const [i, event] of schedule.entries()) await send(event, i);
      }
      stage.inputEnd = now();
      const end = await read();
      stage.to = end.camera;
      stage.after = end;
      if (gap === 'exact') await exact(stage, name === 'erase', name === 'erase' ? 20000 : 8000);
      if (gap === 'pause') await sleep(145);
      return stage;
    };
    if (!cold) await sequence('fit', [[0, () => runtime(() => matrixRuntime.fitContent())]], 'exact');
    const initial = await read();
    record.initialState = initial;
    const before = audit ? await beginEraseAudit(frame) : null;
    let eraseWorldPath;
    if (cold) {
      assert(initial.camera.scale === 3, 'import did not restore 300%');
      const first = await waitForCameraFrame(frame, record.restore.target);
      const firstHighFrameAt = first.at + first.duration;
      record.startup = {firstHighFrameAt, requestedDelayMs: coldStartDelayMs, firstHighFrame: first};
      const firstReceipt = await runtime(() => matrixTrace.frames.find(f => f.count > 0));
      assert.equal(firstReceipt.at, first.at, 'a different camera was presented before the saved view');
      await sleep(Math.max(0, firstHighFrameAt + coldStartDelayMs - now()));
    }
    if (selected.initial !== 'no-new-erase') {
      const screen = points ? points.map(([x, y]) => [canvas.x + initial.camera.x + x * initial.camera.scale,
        canvas.y + initial.camera.y + y * initial.camera.scale]) : Array.from({length: 61}, (_, i) =>
        [canvas.x + canvas.width * (.095 + .0134*i), canvas.y + canvas.height * (.371 + .00436*i + .0966*Math.sin(i*.27))]);
      assert(screen.every(([x,y]) => x > canvas.x + 5 && x < canvas.x + canvas.width - 5 &&
        y > canvas.y + 5 && y < canvas.y + canvas.height - 5), 'erase path outside camera');
      if (cold) eraseWorldPath = screen.map(([x,y]) => [(x-canvas.x-initial.camera.x)/initial.camera.scale,
        (y-canvas.y-initial.camera.y)/initial.camera.scale]);
      const [lastX, lastY] = screen.at(-1);
      const touch = (type, x, y) => cdp.send('Input.dispatchTouchEvent', { type,
        touchPoints: type === 'touchEnd' ? [] : [{ id: 41, x, y, force: .65, radiusX: 3, radiusY: 3 }] });
      const erase = screen.map(([x,y], i) => [i * 12, () => eraseInput === 'touch'
        ? touch(i ? 'touchMove' : 'touchStart', x, y)
        : mouse(i ? 'mouseMoved' : 'mousePressed', x, y, { button: 'left', buttons: 1, clickCount: i ? 0 : 1 })]);
      erase.push([screen.length * 12, () => eraseInput === 'touch' ? touch('touchEnd')
        : mouse('mouseReleased', lastX, lastY, { button: 'left', buttons: 0, clickCount: 1 })]);
      const eraseStage = await sequence('erase', erase, !cold && selected.initial === 'settled-erase' ? 'exact' : 'immediate',
        cold ? initial : undefined);
      if (cold && selected.initial === 'settled-erase') await waitForCameraFrame(frame, initial.camera,
        {since: eraseStage.start, settled: true, generationBeforeEdit: initial.generation});
    }
    const pan = async (direction, suffix) => {
      const fling = selected.pan === 'flick';
      const deltas = fling ? [64,50,38,28,18,10,6,2] : Array(8).fill(17);
      const moves = [];
      if (selected.pan === 'hand') {
        await runtime(() => matrixRuntime.selectTool('hand'));
        moves.push([0, () => mouse('mousePressed', center.x, center.y, { button: 'left', buttons: 1, clickCount: 1 })]);
        let displacement = 0;
        for (const [i, d] of deltas.entries()) {
          displacement += direction * d;
          const dx = displacement;
          moves.push([(i+1)*23, () => mouse('mouseMoved', center.x + dx, center.y - dx*.20,
            { button: 'left', buttons: 1, clickCount: 0 })]);
        }
        moves.push([9*23, () => mouse('mouseReleased', center.x + displacement, center.y - displacement*.20,
          { button: 'left', buttons: 0, clickCount: 1 })]);
      } else for (const [i, d] of deltas.entries()) {
        moves.push([i * (fling ? 16 : 26), () => wheel(-direction * d, direction * d * .20)]);
      }
      return sequence('pan-' + suffix, moves, suffix === 'first' ? selected.gap : 'immediate');
    };
    const zoom = async (direction, suffix) => {
      const start = (await read()).camera.scale;
      const target = direction === 'in' ? 3 : .32;
      // CDP dispatch coordinates use the device scale for scroll deltas.
      const delta = -Math.log(target / start) / .01 / 6 * deviceScaleFactor;
      return sequence('zoom-' + direction + '-' + suffix,
        Array.from({ length: 6 }, (_, i) => [i * 29, () => wheel(0, delta, true)]), selected.gap);
    };
    if (cold) {
      record.gesture = await coldNavigation({cdp, wheel, center, high: initial.camera, dpr: deviceScaleFactor,
        trace: () => runtime(() => matrixTrace.events), state: read, sleep});
      const {firstInputAt, firstInputType, firstWheelAt} = record.gesture;
      const afterFirstFrame = at => at === undefined ? null : Math.round(at - record.startup.firstHighFrameAt);
      Object.assign(record.startup, {firstInputType, firstInputReceivedMs: afterFirstFrame(firstInputAt),
        firstInputSentMs: afterFirstFrame(record.stages[0]?.inputs[0]?.at ?? record.gesture.requested[0]),
        firstWheelReceivedMs: afterFirstFrame(firstWheelAt)});
      assert(!await runtime(start => matrixTrace.frames.some(f => f.at < start && f.viewport && f.viewport[0] <= .322),
        record.gesture.requested[0]), 'restore already showed a low-zoom frame');
      record.finalReceipt = await waitForCameraFrame(frame, record.gesture.after.camera, {
        since: record.gesture.moves.at(-1), settled: true,
        generationBeforeEdit: selected.initial === 'no-new-erase' ? undefined : initial.generation});
    } else {
      await pan(1, 'first');
      await zoom(selected.first, 'first');
      await pan(-1, 'middle');
      await zoom(selected.first === 'out' ? 'in' : 'out', 'reverse');
      const last = await pan(1, 'last');
      await exact(last, selected.initial !== 'no-new-erase' && (await read()).intents > 0, 12000);
    }
    await sleep(120);
    record.final = await read();
    record.objectsPreserved = record.final.objects === initial.objects;
    record.eraseCommitted = selected.initial === 'no-new-erase' || record.final.generation !== initial.generation;
    record.eraseOutcome = selected.initial === 'no-new-erase' ? 'not-requested' :
      record.eraseCommitted ? 'committed' : record.final.intents ? 'pending-at-end' : 'ended-without-commit';
    await cdp.send('Page.stopScreencast');
    const trace = await runtime(() => matrixTrace);
    if (audit) {
      record.eraseAudit = await finishEraseAudit(frame, before);
      if (reference) validateCandidateAudit(record.eraseAudit, expected.get(record.id));
    }
    if (cold) {
      errors.push(...trace.errors);
      record.finalImage = selected.id.replaceAll('/', '-') + '-final.png';
      const final = {image: PNG.sync.read(await page.screenshot({path: path.join(output, record.finalImage)})),
        initial: initial.camera, camera: record.final.camera};
      const decode = data => PNG.sync.read(Buffer.from(data, 'base64'));
      record.visual = visiblePan(images, final.image, viewport, record.gesture.moves, decode,
        {frames: trace.frames, origin: record.gesture.origin});
      const firstWheel = trace.events.find(e => e[1] === 'wheel' && e[6]);
      record.pendingAtFirstWheel = firstWheel?.[11];
      record.motionAccepted = record.gesture.contactsOK && record.gesture.cameraOK && record.gesture.wheelCount === 6 &&
        record.visual.visibleIntermediateStepsDuringInput >= 1 && record.visual.matchedFinal &&
        (selected.initial === 'fresh-erase' ? record.pendingAtFirstWheel > 0 : record.pendingAtFirstWheel === 0);
      if (selected.initial === 'no-new-erase') {
        if (record.gesture.cameraOK && !record.final.intents && record.final.generation === initial.generation &&
            record.objectsPreserved && !errors.length) coldControl = final;
        record.visual.eraseCut = {status: 'not-applicable'};
        record.accepted = record.motionAccepted;
      } else {
        record.cutRequired = chosen.some(c => c.initial === 'no-new-erase');
        record.visual.eraseCut = record.eraseCommitted && !record.final.intents && record.final.generation === record.final.presented
          ? checkEraseCut(coldControl, final, eraseWorldPath, diameter, viewport, record.visual, images, decode)
          : {status: 'not-checked', reason: 'edited image lacks a committed final frame'};
        record.accepted = record.cutRequired ? record.motionAccepted && record.visual.eraseCut.status === 'passed' : null;
      }
    }
    const pixels = images.sort((a,b) => a.at-b.at).map(f => ({ at: f.at, samples: sampleImage(f.data) }));
    for (const stage of record.stages) stage.metrics = summarize(stage, trace, pixels);
    const detailed = path.join(output, selected.id.replaceAll('/', '-') + '.json');
    await fs.writeFile(detailed, JSON.stringify({ ...record, trace }, null, 2));
  } catch (error) {
    record.failure = String(error.stack ?? error);
  } finally {
    await page.close();
  }
  return record;
}

try {
  for (const selected of chosen) {
    let result = await run(selected);
    if (result.failure && result.stages.length === 0) {
      const firstStartupError = result.failure;
      result = await run(selected);
      result.firstStartupError = firstStartupError;
    }
    results.push(result);
    console.log(JSON.stringify({
      id: result.id, error: result.failure, errors: result.errors,
      ...(cold ? {accepted: result.accepted, visual: result.visual, startup: result.startup, pendingAtFirstWheel: result.pendingAtFirstWheel} : {}),
      stages: result.stages.map(({ name, metrics, exactTimedOut }) => [name, metrics?.firstCameraSubmitMs,
        metrics?.cameraSubmissionsInWindow, metrics?.screenChangesInWindow, metrics?.maxInputAckMs, exactTimedOut]),
    }));
    await fs.writeFile(path.join(output, 'matrix.json'),
      JSON.stringify({ viewport, deviceScaleFactor, eraseInput, erasePacing, casesPlanned: chosen.length, results }, null, 2));
  }
} finally {
  await browser.close();
}
if (results.some(r => r.failure || r.errors.length || !r.objectsPreserved || !(r.eraseCommitted || r.eraseAudit) ||
    cold && (!r.motionAccepted || r.cutRequired && !r.accepted))) process.exitCode = 1;

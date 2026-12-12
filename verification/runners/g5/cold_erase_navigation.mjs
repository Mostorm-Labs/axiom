// Open the same SDK and board decoder as the Demo, in an empty full-screen
// mount so toolbar pixels cannot be confused with board motion.
export async function openColdBoard(page, url, board, camera, viewport, profile) {
  const host = new URL('g5-cold-board.html', url).href;
  await page.route(host, route => route.fulfill({contentType: 'text/html', body:
    '<!doctype html><meta name="viewport" content="width=device-width,initial-scale=1"><div id="board" style="position:fixed;inset:0"></div><input id="file" type="file" hidden>'}));
  await page.goto(host);
  await page.locator('#file').setInputFiles(board);
  return page.evaluate(async ({camera, viewport, profile}) => {
    const {openDemoRuntime} = await import('./demo-diagnostics.mjs');
    const {createAnchorLayer} = await import('./axiom.mjs');
    const {readBoardFile} = await import('./api/demo-board-file.mjs');
    const board = await readBoardFile(document.querySelector('#file').files[0]);
    const saved = board.header.camera;
    const surface = board.header.surface ?? viewport;
    const target = camera ?? (saved.scale === 3 ? saved : {scale: 3,
      x: viewport.width / 2 - (surface.width / 2 - saved.x) * 3 / saved.scale,
      y: viewport.height / 2 - (surface.height / 2 - saved.y) * 3 / saved.scale});
    // The restore path accepts float coordinates. Match its exact-value check.
    board.header.camera = {scale: 3, x: Math.fround(target.x), y: Math.fround(target.y)};
    window.matrixTrace = {frames: [], long: [], events: [], errors: []};
    window.matrixRuntime = await openDemoRuntime({mount: document.querySelector('#board'), permission: 'localSingleUser',
      onError: e => matrixTrace.errors.push([e.code, e.message])}, {board, profile: profile ?? board.header.cacheProfile});
    createAnchorLayer({runtime: matrixRuntime});
    return {saved, target: board.header.camera};
  }, {camera, viewport, profile});
}

export async function waitForCameraFrame(frame, camera, {since = 0, settled = false, generationBeforeEdit} = {}) {
  const handle = await frame.waitForFunction(({camera, since, settled, generationBeforeEdit}) => {
    const matches = f => f?.viewport && Math.abs(f.viewport[0] - camera.scale) < .002 &&
      Math.abs(f.viewport[4] - camera.x) < .2 && Math.abs(f.viewport[5] - camera.y) < .2;
    const frames = matrixTrace.frames;
    if (settled) {
      const last = frames.at(-1);
      if (!matches(last) || last.retry || last.pending) return false;
      const state = matrixRuntime.readState();
      if (generationBeforeEdit !== undefined && (state.generation === generationBeforeEdit ||
          state.lastCommit.presentedGeneration !== state.generation || state.pending?.intents?.length)) return false;
    }
    // The presenter count advances when a canonical frame is delivered. Its
    // total alone can still refer to the previous camera.
    const first = frames.find((f, i) => f.at >= since && matches(f) && f.count > (frames[i-1]?.count ?? 0));
    return first && (settled ? frames.at(-1) : first);
  }, {camera, since, settled, generationBeforeEdit}, {timeout: 50000, polling: 15});
  return handle.jsonValue();
}

const dx = -16, dy = 5, steps = 12, scale = .32;

export async function coldNavigation({cdp, wheel, center, high, dpr, trace, state, sleep}) {
  const requested = [];
  const wheelStart = Date.now(), began = performance.now();
  const delta = -Math.log(scale / high.scale) / .01 / 6 * dpr;
  await Promise.all(Array.from({length: 6}, async (_, i) => {
    await sleep(Math.max(0, began + i * 27 - performance.now()));
    requested[i] = Date.now();
    await wheel(0, delta, true);
  }));
  const touch = (type, i) => cdp.send('Input.dispatchTouchEvent', {type,
    touchPoints: type === 'touchEnd' ? [] : [-54, 54].map((offset, j) =>
      ({id: 13 + j, x: center.x + offset + dx*i, y: center.y + dy*i, force: .65, radiusX: 3, radiusY: 3}))});
  await touch('touchStart', 0);
  const started = performance.now(), moves = [];
  for (let i = 1; i <= steps; ++i) {
    await sleep(Math.max(0, started + (i-1) * 26 - performance.now()));
    moves.push(Date.now());
    await touch('touchMove', i);
  }
  await touch('touchEnd', steps);
  const after = await state();
  const origin = {scale, x: center.x + (high.x - center.x) * scale/high.scale,
    y: center.y + (high.y - center.y) * scale/high.scale};
  const events = await trace();
  const wheels = events.filter(e => e[0] >= wheelStart && e[1] === 'wheel' && e[6]);
  const touchEvents = events.filter(e => e[0] >= wheelStart && e[9] === 'touch');
  const ids = touchEvents.filter(e => e[1] === 'pointerdown').sort((a,b) => a[2]-b[2]).map(e => e[10]);
  const receivedMoves = ids.map((id, j) => moves.map((_, i) => touchEvents.some(e => e[1] === 'pointermove' &&
    e[10] === id && Math.abs(e[2] - (center.x + (j === 0 ? -54 : 54) + dx*(i+1))) < 1 &&
    Math.abs(e[3] - (center.y + dy*(i+1))) < 1)));
  const contactsOK = ids.length === 2 && ids[0] !== ids[1] && receivedMoves.every(a => a.every(Boolean)) &&
    ids.every(id => touchEvents.some(e => e[10] === id && e[1] === 'pointerup')) && after.activeContacts === 0;
  const cameraOK = Math.abs(after.camera.scale - scale) < .002 &&
    Math.abs(after.camera.x - origin.x - steps*dx) < 2 && Math.abs(after.camera.y - origin.y - steps*dy) < 2;
  const firstReceivedMove = touchEvents.find(e => e[1] === 'pointermove');
  const firstInput = events.find(e => e[1] === 'pointerdown' || e[1] === 'wheel');
  return {origin, after, requested, moves, wheelCount: wheels.length, ids, receivedMoves, contactsOK, cameraOK,
    firstInputAt: firstInput?.[0], firstInputType: firstInput?.[1], firstWheelAt: wheels[0]?.[0],
    lastWheelToFirstTouchMoveMs: wheels.length && firstReceivedMove ?
      Math.round(firstReceivedMove[0] - wheels.at(-1)[0]) : null};
}

// Register screencast images against the independently captured final board at
// the 13 possible translations. A zoom tail or a white frame must not count.
// Use textured points where the reference actually changes over a pan step.
export function visiblePan(images, final, viewport, moves, decode, {frames, origin}) {
  const gray = (image, x, y) => {
    const i = (Math.floor(y) * image.width + Math.floor(x)) * 4;
    return (image.data[i] + image.data[i+1] + image.data[i+2]) / 3;
  };
  const anchors = [];
  const factorX = final.width / viewport.width, factorY = final.height / viewport.height;
  for (let y = 100; y < viewport.height - 100; y += 5) {
    for (let x = 30; x < viewport.width + steps*dx - 30; x += 5) {
      const v = gray(final, x*factorX, y*factorY);
      if (Math.abs(v-gray(final, (x-dx)*factorX, (y-dy)*factorY)) > 80) anchors.push([x, y, v]);
    }
  }
  const poses = [], registeredFrames = [], start = moves[0], end = moves.at(-1);
  const submitted = Array.from({length: steps+1}, (_, i) => frames.find(f => {
    const m = f.viewport;
    return i > 0 && m && f.at + f.duration >= moves[i-1] - 2 && Math.abs(m[0] - origin.scale) < .002 &&
      Math.abs(m[4] - origin.x - i*dx) < .5 && Math.abs(m[5] - origin.y - i*dy) < .5;
  }));
  for (const frame of images) {
    if (frame.at < start || anchors.length < 20) continue;
    const shot = decode(frame.data);
    const sx = shot.width / viewport.width, sy = shot.height / viewport.height;
    const scores = Array.from({length: steps+1}, (_, i) => {
      const xOff = (i-steps)*dx, yOff = (i-steps)*dy;
      const sum = anchors.reduce((total, [x,y,v]) => total +
        Math.abs(v - gray(shot, (x+xOff)*sx, (y+yOff)*sy)), 0);
      return {step: i, error: sum / anchors.length};
    }).sort((a,b) => a.error-b.error);
    const [best, second] = scores;
    const receipt = submitted[best.step];
    if (best.error > 55 || second.error - best.error < 12 || !receipt ||
        frame.at + 2 < receipt.at + receipt.duration || frame.at + 1 < moves[best.step-1]) continue;
    registeredFrames.push({step: best.step, at: frame.at});
    if (best.step <= (poses.at(-1)?.step ?? 0)) continue;
    poses.push({step: best.step, at: frame.at, error: best.error, margin: second.error-best.error});
  }
  const delays = poses.map((pose, i) => Math.round(pose.at - (i ? poses[i-1].at : start)));
  return {anchors: anchors.length, firstVisiblePanMs: delays[0] ?? null,
    longestVisiblePanGapMs: delays.length ? Math.max(...delays) : null,
    visibleIntermediateStepsDuringInput: poses.filter(p => p.step < steps && p.at <= end).length,
    matchedFinal: poses.at(-1)?.step === steps, poses, registeredFrames};
}

const rgb = (im, x, y) => {
  const i = (Math.floor(y)*im.width + Math.floor(x))*4;
  return [im.data[i], im.data[i+1], im.data[i+2]];
};
const distance = (a, b) => (Math.abs(a[0]-b[0]) + Math.abs(a[1]-b[1]) + Math.abs(a[2]-b[2])) / 3;
const sameCamera = (a,b) => Math.abs(a.scale-b.scale) < .0001 && Math.abs(a.x-b.x) < .25 && Math.abs(a.y-b.y) < .25;

export function checkEraseCut(control, edited, worldPath, diameter, viewport, visual, images, decode) {
  const unscored = (reason, detail = {}) => ({status: 'not-checked', reason, ...detail});
  if (!control) return unscored('no matching no-new-erase final image');
  const after = edited.image, before = control.image;
  if (before.width !== after.width || before.height !== after.height ||
      !sameCamera(edited.initial, control.initial) || !sameCamera(edited.camera, control.camera))
    return unscored('control and edited final images differ in size or camera');
  if (!visual.registeredFrames.length) return unscored('no camera- and pixel-matched pan frame');
  const shots = new Map(images.map(f => [f.at, f.data]));
  const first = decode(shots.get(visual.registeredFrames[0].at));
  const sx = first.width / viewport.width, sy = first.height / viewport.height;
  const fx = after.width / viewport.width, fy = after.height / viewport.height;
  // Work in CSS pixels. Final screenshots use device pixels and the CDP
  // screencast is downsampled independently. Limit pairs to the input sweep.
  const camera = edited.camera;
  const path = worldPath.map(([x,y]) => [camera.x + camera.scale*x, camera.y + camera.scale*y]);
  const radius = diameter * .5 * Math.max(camera.scale, camera.scale / edited.initial.scale) + 2 / Math.min(sx,sy);
  const region = new Set();
  for (let i = 1; i < path.length; ++i) {
    const [[x0,y0],[x1,y1]] = [path[i-1],path[i]], vx = x1-x0, vy = y1-y0;
    const left = Math.max(2, Math.floor((Math.min(x0,x1)-radius)*sx));
    const right = Math.min(first.width-3, Math.ceil((Math.max(x0,x1)+radius)*sx));
    const top = Math.max(2, Math.floor((Math.min(y0,y1)-radius)*sy));
    const bottom = Math.min(first.height-3, Math.ceil((Math.max(y0,y1)+radius)*sy));
    for (let j = top; j <= bottom; ++j) for (let k = left; k <= right; ++k) {
      const x = (k+.5)/sx-x0, y = (j+.5)/sy-y0;
      const t = Math.max(0, Math.min(1, (x*vx+y*vy)/(vx*vx+vy*vy || 1)));
      if (Math.hypot(x-t*vx, y-t*vy) <= radius) region.add(j*first.width+k);
    }
  }
  const core = [];
  for (const index of region) {
    const x = (index%first.width + .5)/sx, y = (Math.floor(index/first.width) + .5)/sy;
    const a = rgb(before, x*fx, y*fy), b = rgb(after, x*fx, y*fy);
    if (distance(a,b) < 80) continue;
    // Reject antialiased boundaries. Each state must keep its own color
    // within the sampling footprint, including a half-pixel phase shift.
    if (![-.5,0,.5].every(j => [-.5,0,.5].every(i =>
      distance(a, rgb(before, (x+i/sx)*fx, (y+j/sy)*fy)) <= 24 &&
      distance(b, rgb(after, (x+i/sx)*fx, (y+j/sy)*fy)) <= 24))) continue;
    core.push({x,y,a,b});
  }
  const minCore = 8, minimumFraction = .98;
  if (core.length < minCore) return unscored('too few high-contrast cut interior points', {corePoints: core.length, minCore});
  const checked = [];
  for (const pose of visual.registeredFrames) {
    const shot = decode(shots.get(pose.at));
    if (shot.width !== first.width || shot.height !== first.height) return unscored('screencast dimensions changed');
    let visible = 0, sampled = 0;
    for (const {x,y,a,b} of core) {
      const k = Math.floor((x+(pose.step-steps)*dx)*sx), j = Math.floor((y+(pose.step-steps)*dy)*sy);
      if (k < 1 || j < 1 || k >= shot.width-1 || j >= shot.height-1) continue;
      const value = rgb(shot,k,j);
      // Require the composed pixel to approach the erased color. The
      // threshold is relative to the independently observed before/after pair.
      if (distance(value,b) <= distance(a,b)*.45) ++visible;
      ++sampled;
    }
    checked.push({...pose, visible, sampled, fraction: sampled ? visible/sampled : null});
  }
  const detail = {corePoints: core.length, minCore, minimumFraction, frames: checked};
  if (checked.some(f => f.sampled >= minCore && f.fraction < minimumFraction)) return {status: 'failed', ...detail};
  if (checked.some(f => f.sampled < minCore)) return unscored('insufficient visible cut interior at a matched pose', detail);
  if (!visual.visibleIntermediateStepsDuringInput) return unscored('no intermediate pan pose during input', detail);
  return {status: 'passed', ...detail};
}

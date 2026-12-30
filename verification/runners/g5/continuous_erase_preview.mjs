// Pixel regression, not a timing benchmark. Call on a fresh, full-window,
// opaque SDK board with built-in fonts off and no host overlays.
// The test owns the mount for its entire lifetime. Never use a live document.
const brushes = [
  ['round-handdrawn', 7], ['highlighter-compact-v1', 1], ['fountain-pen-v1', 10],
  ['pencil-compact-v1', 4], ['chalk-compact-v1', 6], ['crayon-wax-v1', 8],
  ['watercolor-lite-v1', 4],
];
const check = (ok, why) => { if (!ok) throw new Error(why); };
const frame = () => new Promise(requestAnimationFrame);
const now = () => performance.now();
const point = j => {
  const x = 65 + 13 * j;
  return [x, 80 + 10 * Math.sin(.5 * (x - 48) / 52)];
};

// Preserve the compositing order of both drawing surfaces. Reading only
// the main canvas misses a suffix that is still visible on the upper one.
function makeReader(mount, canvas) {
  const {width, height} = canvas;
  const strip = document.createElement('canvas');
  strip.width = width;
  strip.height = 180;
  const ctx = strip.getContext('2d', {willReadFrequently: true});
  return () => {
    ctx.clearRect(0, 0, width, strip.height);
    for (const layer of mount.querySelectorAll('canvas')) {
      const s = getComputedStyle(layer);
      if (s.display === 'none' || s.visibility !== 'visible') continue;
      check(layer.width === width && layer.height === height, 'unexpected layer grid');
      ctx.globalAlpha = Number(s.opacity);
      ctx.drawImage(layer, 0, 160, width, strip.height, 0, 0, width, strip.height);
    }
    return ctx.getImageData(0, 0, width, strip.height).data;
  };
}

function changes(a, b, width, left, top, right, bottom, tolerance = 16) {
  let changed = 0;
  for (let y = top; y < bottom; ++y) for (let x = left; x < right; ++x) {
    const i = (y * width + x) * 4;
    if (Math.max(Math.abs(a[i] - b[i]), Math.abs(a[i+1] - b[i+1]), Math.abs(a[i+2] - b[i+2])) > tolerance)
      ++changed;
  }
  return changed;
}

// A correct final image alone cannot pass. Reject early cuts, rebounds
// and a frozen display that catches up only after the last input.
export function checkEraseProgress(downs, observations) {
  check(downs.length === 30 && observations.length, 'incomplete replay');
  const first = Array(30).fill(null);
  for (const [time, counts] of observations) {
    check(counts.length === first.length, 'missing cut samples');
    counts.forEach((n, i) => {
      if (n < 10) check(first[i] === null, 'cut restored during replay ' + (i+1));
      else {
        check(time >= downs[i], 'changed before input ' + (i+1));
        first[i] ??= time;
      }
    });
  }
  check(first.every(t => t !== null), 'missing cut');
  for (const j of [1, 2, 10, 19, 28])
    check(first[j] < downs[j+1], 'stale preview at cut ' + (j+1));
  return first;
}

// Check pixels well inside the cut against the actual paper and objects.
// A solid white stroke could otherwise pass a change-only test on dots.
export function checkCutInteriors(downs, observations) {
  check(downs.length === 30 && observations.length, 'missing interior samples');
  const exposed = Array(30).fill(false);
  for (const [t, errors] of observations) {
    check(errors.length === downs.length, 'wrong interior count');
    errors.forEach((changed, i) => {
      if (t < downs[i]) return;
      if (changed === 0) exposed[i] = true;
      else check(!exposed[i] && (i === 29 || t < downs[i+1]), 'wrong backdrop at cut ' + (i+1));
    });
  }
  check(exposed.every(Boolean), 'missing final cut interior');
}

// Real editable objects exercise the canonical and transient text adapters,
// including the rich-text child collapsed into a sticky on the paint list.
export async function runMixedObjectErasePreview(sdk, mount, mode = 'dots', trace = {}) {
  return runContinuousErasePreview(sdk, mount, 500, trace, async board => {
    const settle = async request => {
      const result = await request;
      const start = now();
      do {
        check(document.hasFocus() && now() - start < 10000, 'object setup interrupted');
        await frame();
        const s = board.readState();
        if (s.generation === s.lastCommit.presentedGeneration && !s.pending?.intents.length) return result;
      } while (true);
    };
    await settle(board.setBackground({mode, color: [1, 1, 1, 1], patternColor: [.46, .6, .76, .55]}));
    await settle(board.createShape({kind: 'rectangle', bounds: {x: 170, y: 90, width: 245, height: 150},
      style: {fillEnabled: true, fill: [.2, .6, .85, .67], stroke: [0, .1, .25, 1], strokeWidth: 4}}));
    const note = await settle(board.createSticky({size: 185, x: 570, y: 105}));
    const table = await settle(board.table.create({rows: 3, columns: 4, x: 930, y: 112}));
    await settle(board.selectTool('ink'));
    await settle(board.updateStickyText({objectId: note.objectId, content: 'Note 12',
      generation: board.readState().generation}));
    const grid = board.table.read(table.objectId);
    const rowId = grid.rows[0].id, columnId = grid.columns[0].id;
    await settle(board.table.setRowHeight({objectId: table.objectId, rowId, size: 84}));
    await settle(board.updateTableCell({objectId: table.objectId, rowId, columnId, content: 'A1',
      generation: board.readState().generation}));
    check(board.readState().objects === 4, 'missing editable backdrop or sticky label');
  });
}

export async function runContinuousErasePreview(sdk, mount, n = 500, trace = {}, setup) {
  const canvas = sdk.canvas;
  const gl = canvas.getContext('webgl2');
  const rect = canvas.getBoundingClientRect();
  check([500, 2000].includes(n) && !sdk.readState().objects, 'requires empty test board');
  check(canvas.width === 2561 && canvas.height === 1440 && devicePixelRatio === 1.5 &&
    gl?.getContextAttributes().preserveDrawingBuffer, 'requires 2561x1440 preserved WebGL2 target at DPR 1.5');
  const state = () => {
    const s = sdk.readState();
    return [s.objects, s.generation, s.lastCommit.presentedGeneration, s.activeContacts, s.pending?.intents.length ?? 0];
  };
  let sequence = 0, interrupted = false, synthetic = false, raf = 0;
  const stop = e => { if (e.isTrusted) interrupted = true; };
  const capture = canvas.setPointerCapture;
  const has = canvas.hasPointerCapture;
  // Synthetic pointer IDs cannot be captured by the browser.
  canvas.setPointerCapture = id => { if (!synthetic) capture.call(canvas, id); };
  canvas.hasPointerCapture = id => !synthetic && has.call(canvas, id);
  canvas.addEventListener('pointerdown', stop, true);
  window.addEventListener('blur', stop);
  const active = () => check(!interrupted && document.hasFocus(), 'interrupted');
  function input(i, x, y, t) {
    active();
    const event = new PointerEvent(i === 0 ? 'pointerdown' : i === 8 ? 'pointerup' : 'pointermove', {
      pointerId: 31, pointerType: 'pen', buttons: i === 8 ? 0 : 1, pressure: .5, bubbles: true, cancelable: true,
      clientX: rect.left + x * rect.width / 512, clientY: rect.top + y * rect.height / 512,
    });
    Object.defineProperty(event, 'timeStamp', {value: t});
    synthetic = true;
    try { canvas.dispatchEvent(event); } finally { synthetic = false; }
  }
  const stroke = row => {
    for (let i = 0; i <= 8; ++i) {
      if (trace.lift && !i) trace.nextDown = now();
      input(i, 48 + 52*i, 80 + 11*row + 10*Math.sin(.5*i + row), sequence += 8);
      if (trace.lift && !i) trace.nextActive = state();
    }
  };
  try {
    trace.rows = [];
    trace.stage = 'write';
    await sdk.selectBrush(...brushes[0]);
    await sdk.setBrushConfig({...sdk.readBrushConfig(), size: 4});
    // Optional fixture installs a pattern and editable objects below ink.
    // Finish it before writing. There is no settle between ink and erasure.
    if (setup) await setup(sdk);
    await sdk.selectTool('ink');
    const start = now();
    do {
      active();
      await frame();
      const [, gen, presented, , pending] = state();
      if (!pending && gen === presented) break;
      check(now()-start < 10000, 'unsettled backdrop');
    } while (true);
    const expected = state()[0] + n;
    const read = makeReader(mount, canvas);
    const paper = read();
    for (let j = 0; j < n; ++j) {
      await sdk.selectBrush(...brushes[j % 7]);
      stroke(j % 32);
      await frame();
      trace.rows.push(state());
    }
    await sdk.selectTool('partialEraser');
    trace.diameter = sdk.readState().eraserDiameter;
    check(trace.diameter === 18, 'unexpected eraser diameter');
    const original = read();
    const centres = Array.from({length: 30}, (_, j) => {
      const [x, y] = point(j);
      return [Math.round(x*canvas.width/512), Math.round(y*canvas.height/512) - 160];
    });
    let prior = original, readError;
    trace.strips = [];
    trace.interiors = [];
    trace.nextPixels = [];
    trace.samples = [];
    trace.ticks = [];
    trace.initialCut = state();
    check(trace.initialCut[0] === expected, 'incomplete board');
    trace.stage = 'cut';
    trace.cutStart = now();
    function sample() {
      try {
        active();
        const t = now(), pixels = read();
        const counts = centres.map(([x, y]) =>
          changes(original, pixels, canvas.width, x-6, y-10, x+7, y+11));
        trace.interiors.push([t-trace.cutStart, centres.map(([x, y]) =>
          changes(paper, pixels, canvas.width, x-5, y-6, x+6, y+7, 0))]);
        if (!trace.sent) prior = pixels;
        else {
          const changed = changes(prior, pixels, canvas.width, 237, 116, 304, 160);
          trace.nextPixels.push([t-trace.lift, now()-trace.lift, changed]);
        }
        const elapsed = t - trace.cutStart;
        const s = state();
        trace.strips.push([elapsed, now()-t, trace.samples.at(-1)?.slice(0, 2), s, counts]);
        trace.ticks.push([elapsed, s]);
        raf = requestAnimationFrame(sample);
      } catch (e) { readError = e; }
    }
    raf = requestAnimationFrame(sample);
    const base = sequence + 30, downs = [];
    for (let j = 0; j < 30; ++j) {
      const [x, y] = point(j);
      for (let i = 0; i <= 8; ++i) {
        const ideal = j*180 + i*16;
        const wait = trace.cutStart + ideal - now();
        if (wait > 0) await new Promise(resolve => setTimeout(resolve, wait));
        const t = now() - trace.cutStart;
        if (!i) downs.push(t);
        input(i, x, y-4+i, sequence = base + ideal);
        trace.samples.push([j+1, i, ideal, t, now()-trace.cutStart, state()]);
      }
    }
    trace.lift = now();
    trace.beforeSwitch = state();
    await sdk.selectBrush(...brushes[0]);
    check(sdk.readBrushConfig()?.size === 4, 'tray read after queued erase');
    await sdk.selectTool('ink');
    trace.switched = now();
    stroke(2);
    trace.sent = now();
    trace.stage = 'drain';
    let quiet = 0;
    while (quiet < 8 && now()-trace.lift < 60000) {
      await frame();
      active();
      const [, generation, presented, contacts, pending] = state();
      quiet = !contacts && !pending && generation === presented ? quiet+1 : 0;
    }
    if (readError) throw readError;
    trace.end = state();
    trace.drain = [now(), trace.end];
    check(quiet === 8 && trace.end[0] === expected+1 && trace.nextActive[3] > 0 &&
      BigInt(trace.end[1]) === BigInt(trace.initialCut[1])+31n, 'lost edit or continuation');
    check(trace.nextPixels.some(row => row[2] > 16), 'continuation never appeared');
    checkCutInteriors(downs, trace.interiors);
    return checkEraseProgress(downs, trace.strips.map(row => [row[0], row[4]]));
  } finally {
    cancelAnimationFrame(raf);
    canvas.removeEventListener('pointerdown', stop, true);
    window.removeEventListener('blur', stop);
    canvas.setPointerCapture = capture;
    canvas.hasPointerCapture = has;
  }
}

// The first row crosses the disc. The second row's bounds also cross it,
// but its contour does not. Check identities as well as the count, both
// below and above the old front-to-back hit-test limit. Use a new board.
export async function runWholeStrokeContour(sdk, copies = 65, active = () => {}, profile = 'round-handdrawn') {
  const brush = brushes.find(([key]) => key === profile);
  const texture = brushes.slice(3).includes(brush);
  check(brush && (texture || brush === brushes[0]), 'unsupported fixture profile');
  const c = sdk.canvas;
  const rect = c.getBoundingClientRect();
  check([1, 65].includes(copies) && !sdk.readState().objects, 'expected empty board');
  // CSS canvas dimensions can be fractional at DPR 1.5.
  check(devicePixelRatio === 1.5 && c.width === 2561 && c.height === 1440 &&
    Math.round(rect.width*devicePixelRatio) === c.width &&
    Math.round(rect.height*devicePixelRatio) === c.height, 'unexpected drawing surface');
  let seq = 0, synthetic = false;
  const capture = c.setPointerCapture, has = c.hasPointerCapture;
  const ids = () => sdk.queryObjects().objects.map(o => o.objectId);
  const send = (i, x, y) => {
    active();
    check(document.hasFocus() && document.visibilityState === 'visible', 'inactive board');
    const e = new PointerEvent(i === 0 ? 'pointerdown' : i === 8 ? 'pointerup' : 'pointermove', {
      pointerId: 31, pointerType: 'pen', pressure: .5, buttons: i === 8 ? 0 : 1,
      clientX: rect.left + x*rect.width/512, clientY: rect.top + y*rect.height/512,
      bubbles: true, cancelable: true,
    });
    Object.defineProperty(e, 'timeStamp', {value: seq += 8});
    synthetic = true;
    try { c.dispatchEvent(e); } finally { synthetic = false; }
  };
  const settle = async expected => {
    const start = now();
    for (;;) {
      await frame();
      active();
      const s = sdk.readState();
      if (s.objects === expected && !s.activeContacts && !s.pending?.intents.length &&
          s.lastCommit.presentedGeneration === s.generation) return;
      check(now()-start < 10000, 'incorrect or unpresented object count ' + s.objects);
    }
  };
  c.setPointerCapture = id => { if (!synthetic) capture.call(c, id); };
  c.hasPointerCapture = id => !synthetic && has.call(c, id);
  try {
    active();
    await sdk.selectBrush(...brush);
    active();
    if (!texture) await sdk.setBrushConfig({...sdk.readBrushConfig(), size: 4});
    active();
    await sdk.selectTool('ink');
    for (let n = 0; n <= copies; n++) {
      const row = Number(n === copies);
      // A slanted neighbour includes the eraser in its bounds, but leaves
      // no material at that position. Keep the preset's own texture and size.
      for (let i = 0; i <= 8; i++) {
        if (texture) send(i, (120 + 100*i)*512/1707, (row ? 400 - 50*i : 150)*512/960);
        else send(i, 48+52*i, 80+11*row+10*Math.sin(.5*i+row));
      }
      await settle(n+1);
    }
    const original = ids();
    check(new Set(original).size === copies+1, 'missing input strokes');
    await sdk.selectTool('objectEraser');
    active();
    check(sdk.readState().eraserDiameter === 18, 'expected 18 px eraser');
    const [x, y] = point(0);
    for (let i = 0; i <= 8; i++) send(i, x, y-4+i);
    await settle(1);
    const neighbour = original.at(-1);
    check(ids()[0] === neighbour, 'deleted adjacent ink');
    await sdk.undo();
    await settle(copies+1);
    check(ids().every((id, i) => id === original[i]), 'stroke identity or order changed');
    await sdk.redo();
    await settle(1);
    check(ids()[0] === neighbour, 'redo changed neighbour');
    return {removed: copies, remaining: 1};
  } finally {
    c.setPointerCapture = capture;
    c.hasPointerCapture = has;
  }
}

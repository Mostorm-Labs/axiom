import assert from 'node:assert/strict';
import {getEventListeners} from 'node:events';
import {test} from 'node:test';
import {installPointerInput} from '../../sdk/web/pointer_input.mjs';

const DOWN = 0, MOVE = 1, UP = 2, CANCEL = 3;

function fixture(t, moves = {}) {
  t.mock.timers.enable({apis: ['setTimeout']});
  const lifecycle = new EventTarget(), page = new EventTarget(), canvas = new EventTarget();
  const rect = {left: 20, top: 40, width: 200, height: 100};
  const captures = new Set(), facts = [];
  lifecycle.document = page;
  canvas.ownerDocument = page;
  page.defaultView = lifecycle;
  page.visibilityState = 'visible';
  canvas.getBoundingClientRect = () => rect;
  canvas.setPointerCapture = id => captures.add(id);
  canvas.hasPointerCapture = id => captures.has(id);
  canvas.releasePointerCapture = id => captures.delete(id);
  const dispose = installPointerInput({canvas, ...moves, logicalSize: () => [400, 300], submit: fact => {
    facts.push(fact);
    return moves.submitMoves ? {batchMoves:true} : true;
  }});
  t.after(dispose);

  function emit(type, timeStamp, {target = canvas, ...props} = {}) {
    const event = new Event(type, {bubbles: true, cancelable: true});
    const fields = {pointerType: 'mouse', pointerId: 1, isPrimary: true, timeStamp,
      clientX: 60, clientY: 80, buttons: type === 'pointerup' || type === 'pointercancel' ? 0 : 1,
      button: 0, pressure: 0.5, width: 1, height: 1, ...props};
    for (const [key, value] of Object.entries(fields)) Object.defineProperty(event, key, {value});
    target.dispatchEvent(event);
    return event;
  }

  function lose(timeStamp, props = {}) {
    canvas.releasePointerCapture(props.pointerId ?? 1);
    emit('lostpointercapture', timeStamp, props);
  }

  return {lifecycle, page, canvas, rect, captures, facts, emit, lose, dispose,
    tick: ms => t.mock.timers.tick(ms), phases: () => facts.map(fact => fact.phase)};
}

test('one synchronous 16-point pen Move preserves ties, flags and the last confirmed event', t => {
  const batches = [];
  const f = fixture(t, {submitMoves(header, bytes) {
    batches.push([header, new DataView(bytes.slice().buffer)]);
    return true;
  }});
  const pen = {pointerType:'pen', width:3, height:4, pressure:.75, shiftKey:true};
  f.emit('pointerdown', 100, pen);
  const history = Array.from({length:15}, (_,i) =>
    ({...pen, timeStamp:102, clientX:30+i, clientY:60}));
  f.emit('pointermove', 102, {...pen, clientX:45, clientY:60, getCoalescedEvents:()=>history});
  assert.equal(batches.length, 1);
  const [[header, view]] = batches;
  assert.deepEqual(header, {source:2,pointer:1,phase:MOVE,moveCount:16});
  assert.equal(view.byteLength, 16*32);
  for (let i=0; i<16; ++i) {
    const offset=i*32;
    assert.equal(view.getFloat64(offset,true), 102000000+i);
    assert.deepEqual([8,12,16,20,24].map(n=>view.getFloat32(offset+n,true)), [20+i*2,60,.75,3,4]);
    assert.equal(view.getUint32(offset+28,true), i<15 ? 15 : 11);
  }
  f.emit('pointermove', 102, {...pen, clientX:45, clientY:60});
  assert.equal(batches.length, 1);
  f.emit('pointerup', 102, pen);
  assert.deepEqual(f.phases(), [DOWN,UP]);
  assert.equal(f.facts.at(-1).timestampNs,102000016);
});

test('rejected Move chunk cancels from the accepted prefix without replay', t => {
  const chunks = [];
  const f = fixture(t, {submitMoves({moveCount}) { chunks.push(moveCount); return chunks.length === 1; }});
  f.emit('pointerdown', 100);
  const history = Array.from({length:66}, (_,i) =>
    ({timeStamp:101+i,clientX:20+i,clientY:50,pressure:.5,width:1,height:1}));
  f.emit('pointermove', 167, {getCoalescedEvents:()=>history});
  f.emit('pointerup', 168);
  assert.deepEqual(chunks,[64,3]);
  assert.deepEqual(f.phases(),[DOWN,CANCEL]);
  assert.equal(f.facts.at(-1).x,126);
  assert.equal(f.facts.at(-1).timestampNs,167000001);
  assert.equal(f.captures.size, 0);
});

test('text editing retains the per-sample path even for a batch-capable contact', t => {
  const f = fixture(t, {canBatchMoves:()=>false, submitMoves:()=>assert.fail('unexpected batch')});
  f.emit('pointerdown',100);
  f.emit('pointermove',103,{getCoalescedEvents:()=>[{clientX:70,clientY:80,timeStamp:102}]});
  f.emit('pointerup',104);
  assert.deepEqual(f.phases(),[DOWN,MOVE,MOVE,UP]);
});

test('ordinary pointerup commits once, including a captured release outside the canvas', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.emit('pointermove', 115);
  f.emit('pointerup', 116, {target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, MOVE]);
  const up = f.emit('pointerup', 117, {clientX: 225, clientY: 150});
  assert.ok(up.defaultPrevented);
  assert.deepEqual([f.facts.at(-1).x, f.facts.at(-1).y], [410, 330]);
  assert.equal(f.captures.size, 0);
  f.lose(117, {buttons: 0});
  f.emit('pointerup', 118);
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, MOVE, UP]);
});

for (const [length, gap, x, y, onWindow] of [
  [9, 0, 100, 90, false], [50, 1, 100, 90, true],
  [217, 12, 12, 90, true], [467, 35, 228, 21, true],
]) {
  test(`capture loss before release on a ${length} ms gesture with a ${gap} ms gap`, t => {
    const f = fixture(t);
    f.emit('pointerdown', 100);
    f.emit('pointermove', 100 + length - 2);
    f.lose(100 + length, {buttons: length === 50 ? 1 : 0});
    f.tick(gap);
    assert.deepEqual(f.phases(), [DOWN, MOVE]);
    const up = f.emit('pointerup', 100 + length + gap, {
      clientX: x, clientY: y, target: onWindow ? f.lifecycle : f.canvas,
    });
    f.emit('pointerup', 101 + length + gap);
    f.tick(100);
    assert.deepEqual(f.phases(), [DOWN, MOVE, UP]);
    assert.deepEqual([f.facts.at(-1).x, f.facts.at(-1).y], [(x - 20) * 2, (y - 40) * 3]);
    assert.equal(up.defaultPrevented, !onWindow);
    assert.equal(f.captures.size, 0);
  });
}

test('lostpointercapture while this canvas still holds capture has no effect', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.emit('lostpointercapture', 110);
  f.tick(100);
  f.emit('pointermove', 220);
  f.emit('pointerup', 230);
  assert.deepEqual(f.phases(), [DOWN, MOVE, UP]);
});

test('recovered release keeps coalesced samples in monotonic Runtime order', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  const last = {timeStamp: 110, clientX: 70, clientY: 80, pressure: 0.5, width: 1, height: 1};
  f.emit('pointermove', 110, {...last, getCoalescedEvents: () => [{...last, clientX: 65}, last]});
  f.lose(111);
  f.emit('pointerup', 110, {clientX: 71, target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, MOVE, MOVE, UP]);
  assert.deepEqual(f.facts.map(fact => fact.timestampNs), [100_000_000, 110_000_000, 110_000_001, 110_000_002]);
  assert.deepEqual(f.facts.map(fact => fact.historical), [false, true, true, false]);
});

for (const pending of [false, true]) {
  test(`pointercancel takes priority over pointerup, with capture loss ${pending ? 'pending' : 'absent'}`, t => {
    const f = fixture(t);
    f.emit('pointerdown', 100);
    f.emit('pointermove', 115);
    if (pending) f.lose(120);
    f.rect.width = 0;
    f.emit('pointercancel', 122, {target: pending ? f.lifecycle : f.canvas});
    f.emit('pointerup', 123);
    f.tick(100);
    assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
    assert.equal(f.captures.size, 0);
  });
}

test('orphaned capture loss ignores moves and mismatched or still-pressed releases', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.emit('pointermove', 110);
  f.lose(120);
  f.emit('pointermove', 121);
  f.emit('pointerup', 109);
  f.emit('pointerup', 122, {pointerId: 2});
  f.emit('pointerup', 123, {pointerType: 'pen', target: f.lifecycle});
  f.emit('pointerup', 124, {buttons: 2, target: f.lifecycle});
  f.tick(49);
  f.lose(169);
  assert.deepEqual(f.phases(), [DOWN, MOVE]);
  f.tick(1);
  f.emit('pointerup', 171);
  assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
  assert.deepEqual(f.facts.at(-1), {...f.facts[1], phase: CANCEL, timestampNs: f.facts[1].timestampNs + 1});
  assert.equal(f.captures.size, 0);
});

test('an expired release cannot win when its DOM task runs before the cancellation timer', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.lose(110);
  f.emit('pointerup', 170, {target: f.lifecycle});
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
});

test('capture transferred to another element cancels before its release', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.emit('pointermove', 105);
  f.lose(110);
  f.emit('gotpointercapture', 111, {target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
  f.emit('pointerup', 111, {target: f.lifecycle});
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
});

test('a release cannot commit after canvas geometry disappears', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.lose(110);
  f.rect.height = 0;
  f.emit('pointerup', 111, {target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
});

const interruptions = {
  blur: f => f.lifecycle.dispatchEvent(new Event('blur')),
  pagehide: f => f.lifecycle.dispatchEvent(new Event('pagehide')),
  visibilitychange: f => {
    f.page.visibilityState = 'hidden';
    f.page.dispatchEvent(new Event('visibilitychange'));
  },
  Escape: f => f.emit('keydown', 125, {target: f.lifecycle, key: 'Escape'}),
  cancelAll: f => f.dispose.cancelAll(),
  dispose: f => f.dispose(),
};
for (const [name, interrupt] of Object.entries(interruptions)) {
  for (const pending of [false, true]) {
    test(`${name} retires ${pending ? 'pending capture loss' : 'an active contact'}`, t => {
      const f = fixture(t);
      f.emit('pointerdown', 100);
      f.emit('pointermove', 115);
      if (pending) f.lose(121);
      f.page.dispatchEvent(new Event('visibilitychange'));
      assert.deepEqual(f.phases(), [DOWN, MOVE]);
      interrupt(f);
      assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
      f.emit('pointerup', 128, {target: f.lifecycle});
      f.emit('pointerup', 128);
      f.tick(100);
      assert.deepEqual(f.phases(), [DOWN, MOVE, CANCEL]);
      assert.equal(f.captures.size, 0);
    });
  }
}

test('dispose unregisters the canvas, window, and document listeners', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.lose(110);
  f.dispose();
  for (const target of [f.canvas, f.lifecycle, f.page]) {
    for (const type of ['pointerdown', 'pointermove', 'pointerup', 'pointercancel', 'lostpointercapture', 'gotpointercapture',
      'blur', 'pagehide', 'visibilitychange', 'keydown']) {
      assert.equal(getEventListeners(target, type).length, 0, type);
    }
  }
  f.emit('pointerdown', 120);
  f.emit('pointermove', 125);
  f.emit('pointerup', 130);
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
});

for (const firstUp of [true, false]) {
  test(`reused mouse ID after ${firstUp ? 'recovered release' : 'orphaned loss'} is isolated from the old stroke`, t => {
    const f = fixture(t);
    f.emit('pointerdown', 100);
    f.emit('pointermove', 110);
    f.lose(120);
    if (firstUp) f.emit('pointerup', 121, {target: f.lifecycle});
    f.emit('pointerdown', 122);
    f.lose(120);
    f.emit('pointerup', 121);
    f.emit('pointercancel', 121, {target: f.lifecycle});
    f.tick(100);
    f.emit('pointermove', 230);
    f.emit('pointerup', 240);
    assert.deepEqual(f.phases(), [DOWN, MOVE, firstUp ? UP : CANCEL, DOWN, MOVE, UP]);
  });
}

test('a new press outside the canvas invalidates the pending gesture with the same ID', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100);
  f.lose(110);
  f.emit('pointerdown', 112, {target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
  f.emit('pointerup', 115, {target: f.lifecycle});
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, CANCEL]);
});

test('pen and two touch contacts keep independent termination and input capabilities', t => {
  const f = fixture(t);
  const pen = {pointerType: 'pen', pointerId: 3, pressure: 0.7};
  const touch = {pointerType: 'touch', pointerId: 4, width: 8, height: 6};
  const second = {...touch, pointerId: 5, isPrimary: false};
  f.emit('pointerdown', 100, pen);
  f.emit('pointerdown', 101, touch);
  f.emit('pointerdown', 102, second);
  f.emit('pointermove', 111, pen);
  f.lose(112, pen);
  f.lose(114, touch);
  f.emit('pointerup', 115, {...pen, target: f.lifecycle});
  f.emit('pointercancel', 116, {...touch, target: f.lifecycle});
  f.emit('pointermove', 118, second);
  f.emit('pointerup', 120, second);
  f.tick(100);
  assert.deepEqual(f.facts.map(({source, pointer, phase}) => [source, pointer, phase]), [
    [2, 3, DOWN], [3, 4, DOWN], [3, 5, DOWN], [2, 3, MOVE], [2, 3, UP], [3, 4, CANCEL],
    [3, 5, MOVE], [3, 5, UP],
  ]);
  assert.ok(f.facts[0].pressureAvailable);
  assert.equal(f.facts[0].pressure, 0.7);
  assert.ok(f.facts[2].geometryAvailable);
  assert.equal(f.captures.size, 0);
});

test('contact geometry preserves small measurements but rejects default or invalid dimensions', t => {
  const f = fixture(t);
  const cases = [
    [2, 0.667, true], [0.5, 2, true], [1, 1, false], [1, 3, false], [3, 1, false],
    [0, 2, false], [2, -1, false], [NaN, 2, false], [2, Infinity, false],
  ];
  for (const [index, [width, height, available]] of cases.entries()) {
    f.emit('pointerdown', 100 + index, {pointerType: 'touch', pointerId: index + 1, width, height});
    const fact = f.facts.at(-1);
    assert.equal(fact.geometryAvailable, available);
    assert.ok(Number.isFinite(fact.width) && Number.isFinite(fact.height));
  }
});

test('secondary and chorded mouse releases follow the existing DOM contact lifetime', t => {
  const f = fixture(t);
  f.emit('pointerdown', 100, {button: 2, buttons: 2});
  f.emit('pointerup', 110, {button: 2});
  f.emit('pointerdown', 120);
  f.lose(121, {buttons: 2});
  f.emit('pointerup', 122, {buttons: 2, target: f.lifecycle});
  assert.deepEqual(f.phases(), [DOWN, UP, DOWN]);
  f.emit('pointerup', 123, {button: 2, target: f.lifecycle});
  f.tick(100);
  assert.deepEqual(f.phases(), [DOWN, UP, DOWN, UP]);
});

test('nested contacts, duplicate terminal events and reused IDs stay isolated across mounts', t => {
  const f = fixture(t);
  const pen = {pointerType:'pen', pointerId:31};
  const mouse = {pointerType:'mouse', pointerId:31};
  f.canvas.addEventListener('pointerdown', () => {
    // Another listener dispatches an independent source inside the probe's Down.
    f.emit('pointerdown', 2, mouse);
    f.emit('pointerup', 3, mouse);
    f.emit('pointerup', 4, mouse);
  }, {once:true});
  f.emit('pointerdown', 1, pen);
  f.emit('pointerup', 5, pen);
  f.emit('pointerup', 6, pen);
  assert.deepEqual(f.facts.map(({source,phase}) => [source,phase]),
    [[2,DOWN],[1,DOWN],[1,UP],[2,UP]]);
  f.emit('pointerdown', 7, pen);
  f.lose(8, pen);
  f.dispose();
  assert.deepEqual(f.phases(), [DOWN,DOWN,UP,UP,DOWN,CANCEL]);
  const next = [];
  const close = installPointerInput({canvas:f.canvas, logicalSize:()=>[400,300],
    submit:fact=>{next.push(fact.phase);return true;}});
  t.after(close);
  f.emit('pointerdown', 9, pen);
  f.tick(100);
  f.emit('pointerup', 10, pen);
  assert.deepEqual(next, [DOWN,UP]);
  assert.equal(f.facts.length, 6);
});

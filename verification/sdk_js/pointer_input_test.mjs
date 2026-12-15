import assert from 'node:assert/strict';
import {getEventListeners} from 'node:events';
import {test} from 'node:test';
import {installPointerInput} from '../../sdk/web/pointer_input.mjs';

const DOWN = 0, MOVE = 1, UP = 2, CANCEL = 3;

function fixture(t) {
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
  const dispose = installPointerInput({canvas, logicalSize: () => [400, 300], submit: fact => {
    facts.push(fact);
    return true;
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

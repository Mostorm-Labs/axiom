import test from 'node:test';
import assert from 'node:assert/strict';
import {createDemoBoardHost} from '../../../demos/web/demo-boards.mjs';

test('switching away revokes the prior board grant before hiding it', () => {
  const original = globalThis.requestAnimationFrame;
  globalThis.requestAnimationFrame = () => {};
  try {
    const events = [];
    const view = name => ({style:{}, set inert(value) { if (value) events.push(`hide:${name}`); }, setAttribute() {}});
    const first = {view:view('first'), assertIdle() {}, stopLive() {events.push('stop:first');}};
    const host = createDemoBoardHost({container:{},source:'demo'});
    host.initialize(first);
    const second = {view:view('second'), assertIdle() {}, stopLive() {events.push('stop:second');}};
    host.initialize(second);
    assert.deepEqual(events,['stop:first','hide:first']);
    host.switchTo(first);
    assert.deepEqual(events.slice(-2),['stop:second','hide:second']);
  } finally { globalThis.requestAnimationFrame = original; }
});

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const root=fs.readFileSync(new URL('../../sdk/web/axiom.mjs',import.meta.url),'utf8');
const source=root.slice(root.indexOf('  const schedule = () => {'),root.indexOf('  const terminalWaiters='));

test('pending receipt can advance when animation frames do not run',()=>{
  let raf, timer, cancelled=0, renders=0;
  const c={openingRestore:false,closed:false,closing:false,scheduled:0,pendingReceiptTimer:0,
    terminalWaiters:new Map([['one',{}]]),
    requestAnimationFrame(fn){raf=fn;return 13;},cancelAnimationFrame(id){assert.equal(id,13);++cancelled;},
    setTimeout(fn){timer=fn;return 29;},render(){++renders;c.terminalWaiters.clear();}};
  vm.createContext(c);vm.runInContext(source+';globalThis.schedule=schedule;',c);
  c.schedule();assert.equal(typeof raf,'function');assert.equal(typeof timer,'function');timer();
  assert.equal(cancelled,1);assert.equal(renders,1);assert.equal(c.scheduled,0);assert.equal(c.pendingReceiptTimer,0);
});

test('ordinary presentation does not arm the pending receipt timer',()=>{
  let timers=0;const c={openingRestore:false,closed:false,closing:false,scheduled:0,pendingReceiptTimer:0,
    terminalWaiters:new Map(),requestAnimationFrame(){return 1;},cancelAnimationFrame(){},setTimeout(){++timers;},render(){}};
  vm.createContext(c);vm.runInContext(source+';globalThis.schedule=schedule;',c);c.schedule();c.schedule();assert.equal(timers,0);
});

test('sealed erase uses one owner turn per frame even across repeated Up events', () => {
  const queue = [], calls = [];
  const c = {
    pendingTask: null, pendingRestart: null, closeBarrier: false,
    closed: false, closing: false, openingRestore: false,
    setTimeout(fn, delay) { assert.equal(delay, 0); queue.push(fn); return 1; },
    call(command, args) { calls.push([command, args.action, args.serial]); return {workerPoll: true}; },
    pumpPending() { calls.push('worker'); },
    emitError(error) { throw error; }
  };
  vm.createContext(c);
  const start = root.indexOf('  let eraseTurn =');
  const end = root.indexOf('  let checkPointerEditor', start);
  vm.runInContext(root.slice(start, end) + ';globalThis.defer=deferErase;', c);
  c.defer('9007199254740993');
  c.defer('9007199254740994');
  assert.equal(queue.length, 1);
  queue.shift()();
  c.defer('9007199254740995');
  assert.equal(queue.length, 0);
  assert.deepEqual(calls, [['cpuPending', 'eraseTurn', '9007199254740993'], 'worker']);
  vm.runInContext('eraseServiced=false', c);
  c.defer('9007199254740996');
  c.closing = true;
  queue.shift()();
  assert.equal(calls.length, 2);
});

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

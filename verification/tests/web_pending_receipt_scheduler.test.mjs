import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const root=fs.readFileSync(new URL('../../sdk/web/axiom.mjs',import.meta.url),'utf8');
const idle=root.slice(root.indexOf('  let eraseIdle ='),root.indexOf('  let checkPointerEditor ='));
const source=idle+root.slice(root.indexOf('  const schedule = () => {'),root.indexOf('  const terminalWaiters='));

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

function eraseScheduler(){
  const callbacks=new Map(),cancelled=[];
  const c={openingRestore:false,closed:false,closing:false,scheduled:0,pendingReceiptTimer:0,
    pendingResize:false,closeBarrier:false,pendingTask:null,pendingRestart:null,terminalWaiters:new Map(),
    requestAnimationFrame(){return 13;},cancelAnimationFrame(id){cancelled.push(id);},
    requestIdleCallback(fn){const id=callbacks.size;callbacks.set(id,fn);return id;},
    cancelIdleCallback(id){cancelled.push('idle-'+id);},
    render(){c.scheduled=0;++c.renders;},renders:0};
  vm.createContext(c);
  vm.runInContext(source+';Object.assign(globalThis,{schedule,offerEraseIdle,cancelEraseIdle});',c);
  c.schedule();
  return {c,callbacks,cancelled};
}

test('erase replay can use one full idle opportunity while preserving the frame fallback',()=>{
  const {c,callbacks,cancelled}=eraseScheduler();
  assert.equal(callbacks.size,0);
  c.offerEraseIdle();c.offerEraseIdle();
  assert.equal(callbacks.size,1);
  callbacks.get(0)({timeRemaining:()=>7.9});
  assert.equal(c.scheduled,13);assert.equal(c.renders,0);
  c.offerEraseIdle();
  callbacks.get(1)({timeRemaining:()=>8});
  callbacks.get(1)({timeRemaining:()=>8});
  assert.equal(c.renders,1);assert.deepEqual(cancelled,[13]);
});

test('new demand, closure or missing browser idle support leave erase retries on the regular frame',()=>{
  const {c,callbacks,cancelled}=eraseScheduler();
  c.offerEraseIdle();c.schedule();
  assert.deepEqual(cancelled,['idle-0']);
  callbacks.get(0)({timeRemaining:()=>12});
  for(const key of ['closed','closing','openingRestore','closeBarrier','pendingTask','pendingRestart','pendingResize']){
    c.offerEraseIdle();c[key]=true;
    callbacks.get(callbacks.size-1)({timeRemaining:()=>12});
    c[key]=false;
  }
  delete c.requestIdleCallback;
  c.offerEraseIdle();
  assert.equal(c.renders,0);assert.equal(c.scheduled,13);
});

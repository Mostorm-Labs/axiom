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

// Run the actual Web frame pump and pointer submit hooks. Only the browser
// queues and private transport are simulated, including the GPU fence.
function replayPump({idleAvailable=true}={}) {
  let next=0,clock=0;
  const frames=new Map(),idles=new Map(),events=[],reports=[];
  const context={
    performance:{now:()=>clock},scheduled:0,pendingReceiptTimer:0,pendingTask:null,pendingRestart:null,pendingReplacement:null,
    pendingWorker:null,pendingFailed:'0',retainedActive:false,pendingResize:false,openingRestore:false,
    closed:false,closing:false,closeBarrier:false,lastPresented:'0',terminalWaiters:new Map(),
    canonical:{},boundWidth:100,boundHeight:100,text:{idle:true,snapshot(){},sync(){}},document:{},
    requestAnimationFrame(fn){frames.set(++next,fn);return next;},
    cancelAnimationFrame(id){frames.delete(id);},clearTimeout(){},
    installPointerInput(options){context.input=options;},
    call(op,fact){
      if(op==='pointer'){events.push(fact.kind);return {};}
      assert.equal(op,'frame');
      const result=reports.shift();
      assert.ok(result,'unexpected extra render');
      clock+=result.cost??1;
      events.push(result.presented??'retry');
      return result;
    },
    emitError(error){throw error;},resolveTerminals(){},dispatch(){},deferErase(){},
    updateAnchorViewport(){},queueMicrotask(fn){fn();},onFrame(info){events.push('show-'+info.presented);}
  };
  if(idleAvailable){
    context.requestIdleCallback=fn=>{idles.set(++next,fn);return next;};
    context.cancelIdleCallback=id=>idles.delete(id);
  }
  const pump=root.slice(root.indexOf('  let eraseIdle ='),root.indexOf('  const terminalWaiters='));
  const input=root.slice(root.indexOf('    disposeInput=installPointerInput('),root.indexOf('    const listen=(name,fn,options)'));
  const changed=root.match(/  const changed=.*?;/)[0];
  vm.createContext(context);
  vm.runInContext([pump,changed,input,'schedule();'].join('\n'),context);
  return {context,events,frames,idles,reports,warm(){
    for(let i=0;i<3;i++){
      this.step({eraseReplay:true,retry:true});
      assert.equal(idles.size,0);
    }
    events.length=0;
  },step(result){
    reports.push(result);
    assert.equal(frames.size,1);
    const [[id,fn]]=frames;frames.delete(id);fn();
  }};
}

for(const kind of ['ink','partialEraser']){
  test('queued erase replay yields to a new '+kind+' contact and ignores stale idle work',()=>{
    const pump=replayPump();
    const {context,events,frames,idles,step}=pump;
    pump.warm();
    step({eraseReplay:true,retry:true});
    const [old]=idles.values();
    context.input.submit({phase:0,kind});
    assert.equal(idles.size,0);
    old({timeRemaining:()=>12});
    step({pending:true});
    assert.equal(idles.size,0);
    assert.deepEqual(events,['retry',kind,'retry']);
    pump.warm();
    step({retry:true,eraseReplay:true});
    old({timeRemaining:()=>12});
    assert.equal(idles.size,1);
    step({presented:'3'});
    assert.deepEqual(events,['retry','3','show-3']);
    assert.equal(frames.size+idles.size,0);
  });
}

for(const idleAvailable of [true,false]){
  test('regular frames finish through insufficient idle time and GPU wait, idle support '+idleAvailable,()=>{
    const pump=replayPump({idleAvailable});
    const {events,frames,idles,step}=pump;
    pump.warm();
    step({eraseReplay:true,retry:true});
    if(idleAvailable){
      const [[id,fn]]=idles;idles.delete(id);fn({timeRemaining:()=>2});
    }
    step({pending:true});
    assert.equal(idles.size,0);
    step({presented:'4'});
    assert.deepEqual(events,['retry','retry','4','show-4']);
    assert.equal(frames.size+idles.size,0);
  });
}

test('idle progress goes through the same frame pump and retains the completion fence',()=>{
  const pump=replayPump();
  const {events,frames,idles,reports,step}=pump;
  pump.warm();
  step({eraseReplay:true,retry:true});
  const [[id,fn]]=idles;
  idles.delete(id);
  reports.push({pending:true});
  fn({timeRemaining:()=>10});
  assert.equal(idles.size,0);
  assert.equal(frames.size,1);
  step({presented:'5'});
  assert.deepEqual(events,['retry','retry','5','show-5']);
  assert.equal(frames.size,0);
});

test('expensive replay and isolated cheap retries stay on the animation frame',()=>{
  const pump=replayPump();
  for(const cost of [8,0.1,0.1,22,4.9,4.7,19.6,71.2,7.4,40.2]){
    pump.step({eraseReplay:true,retry:true,cost});
    assert.equal(pump.idles.size,0);
  }
  pump.warm();
  pump.step({eraseReplay:true,retry:true,cost:1.5});
  const [[id,fn]]=pump.idles;
  pump.idles.delete(id);
  pump.reports.push({eraseReplay:true,retry:true,cost:1.5});
  fn({timeRemaining:()=>11});
  assert.equal(pump.idles.size,0);
  assert.equal(pump.frames.size,1);
  pump.step({eraseReplay:true,retry:true,cost:42});
  assert.equal(pump.idles.size,0);
  pump.step({presented:'7'});
  assert.equal(pump.frames.size,0);
});

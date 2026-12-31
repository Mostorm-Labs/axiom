import test from 'node:test';import assert from 'node:assert/strict';import fs from 'node:fs';import vm from 'node:vm';
const root=fs.readFileSync(new URL('../../sdk/web/axiom.mjs',import.meta.url),'utf8');
const pumpSource=root.slice(root.indexOf('  const pumpPending=()=>{'),root.indexOf('  const listeners='));
function rootFixture(status={failed:'0',requestReady:false,state:'FrozenAwaitingPreparation'}){
 const reads={facts:0,status:0,observation:0,clientStatus:0,actions:[],errors:[]};
 const client={observation(){++reads.observation;return{closed:false,executor:'1',ledger:Array(64).fill({})};},status(){++reads.clientStatus;return{closed:false,executor:'1'};}};
 const c={performance,continuations:0,remainingMs:0,updateAnchorViewport(){},pendingWorker:client,pendingTask:null,pendingRestart:null,pendingReplacement:null,pendingRestarts:0,pendingFailed:'0',pendingRoot:{},closed:false,closing:false,closeBarrier:false,
  call:(cmd,args)=>{if(cmd==='cpuPending'){if(!args||args.action==='facts')++reads.facts;else if(args.action==='status')++reads.status;else reads.actions.push(args.action);return{...status};}if(cmd==='state')return{value:{surface:{available:true}}};throw Error(cmd);},emitError:e=>reads.errors.push(e),AxiomError:Error,schedule(){}};
 vm.createContext(c);vm.runInContext(pumpSource+';globalThis.pump=pumpPending;',c);return{c,reads,client};
}
test('actual ordinary root pump reads no full facts or client observation',()=>{
 const f=rootFixture();for(let i=0;i<100;++i)f.c.pump();assert.equal(f.reads.facts,0);assert.equal(f.reads.observation,0);assert.equal(f.reads.status,100);assert.equal(f.reads.clientStatus,100);
});
test('actual root rereads fresh token after replacement bind and empty take avoids submit',()=>{
 const f=rootFixture({failed:'0',state:'WaitingWorker',requestReady:true,token:['1','1','2','0','1','4','5','1']});let bound=false,submitted=0;
 f.c.pendingReplacement={status:()=>({executor:'2',closed:false}),observation:()=>({executor:'2',closed:false}),submit:()=>++submitted};
 f.c.call=(cmd,args)=>{if(cmd==='state')return{value:{surface:{available:true}}};if(args?.action==='bind'){bound=true;return{ok:true};}if(args?.action==='take')return{bytes:0};if(args?.action==='status'||!args)return{failed:'0',requestReady:true,state:'WaitingWorker',token:['1','1','2','0',bound?'2':'1','4','5','1']};return{};};
 f.c.pump();assert.equal(bound,true);assert.equal(submitted,0);assert.equal(f.c.pendingReplacement,null);
});
test('actual root replacement nonempty request completes with fresh full token and releases result',async()=>{
 const oldToken=['1','2','3','4','1','6','7','8'],newToken=['1','2','3','4','2','6','7','8'];let bound=false,finish,completed,released=0;
 const f=rootFixture();f.c.module={HEAPU8:new Uint8Array([7,8,9]),_axiom_js_bytes:()=>0,_axiom_js_size:()=>3};
 f.c.pendingReplacement={status:()=>({executor:'2',closed:false}),submit:bytes=>{assert.deepEqual([...new Uint8Array(bytes)],[7,8,9]);return{result:new Promise(r=>finish=r)};}};
 f.c.call=(cmd,args,bytes)=>{if(cmd==='state')return{value:{surface:{available:true}}};if(args?.action==='bind'){bound=true;return{};}if(args?.action==='status')return{failed:'0',requestReady:true,token:bound?newToken:oldToken};if(args?.action==='take')return{bytes:3};if(args?.action==='complete'){completed={token:[...args.token],success:args.success,bytes:bytes?.length};return{};}throw Error('unexpected');};
 f.c.pump();finish({status:'Ready',bytes:new ArrayBuffer(2),release:()=>++released});await Promise.resolve();assert.deepEqual(completed,{token:newToken,success:true,bytes:2});assert.equal(released,1);assert.equal(f.c.pendingTask,null);
});
test('actual root post-bind status exception preserves installed executor and original error',()=>{
 const f=rootFixture();let reads=0,closed=0,unavailable=0;
 const replacement={status:()=>({executor:'2',closed:false}),close:()=>++closed};f.c.pendingReplacement=replacement;
 f.c.call=(cmd,args)=>{if(cmd==='state')return{value:{surface:{available:true}}};if(args?.action==='status'){if(++reads===2)throw Error('OUT_OF_MEMORY');return{failed:'0'};}if(args?.action==='unavailable')++unavailable;return{};};
 assert.throws(()=>f.c.pump(),/OUT_OF_MEMORY/);assert.equal(f.c.pendingWorker,replacement);assert.equal(f.c.pendingReplacement,null);assert.equal(closed,0);assert.equal(unavailable,0);
});
test('actual root bind failure closes only replacement and marks owner unavailable',()=>{
 const f=rootFixture();let closed=0;const actions=[];f.c.pendingReplacement={status:()=>({executor:'2'}),close:()=>++closed};
 f.c.call=(cmd,args)=>{if(cmd==='state')return{value:{surface:{available:true}}};if(args?.action==='bind')throw Error('BIND_REJECTED');if(args)actions.push(args.action);return{failed:'0'};};
 f.c.pump();assert.equal(closed,1);assert.equal(f.c.pendingReplacement,null);assert(actions.includes('unavailable'));assert.match(String(f.reads.errors[0]),/BIND_REJECTED/);
});
test('actual root failure counter notification changes only when current status changes',()=>{
 const f=rootFixture();let failed='1';f.c.call=()=>({failed,error:'FAILED',requestReady:false});f.c.pump();f.c.pump();assert.equal(f.reads.errors.length,1);failed='2';f.c.pump();assert.equal(f.reads.errors.length,2);
});
test('actual root submit and asynchronous result errors preserve completion and scheduling',async()=>{
 for(const mode of['submit','reject','complete']){
  let settle,complete=0,releases=0,schedules=0;const f=rootFixture();f.c.module={HEAPU8:new Uint8Array([1]),_axiom_js_bytes:()=>0,_axiom_js_size:()=>1};
  f.client.submit=()=>{if(mode==='submit')throw Error('SUBMIT_ERROR');return{result:new Promise((resolve,reject)=>settle=mode==='reject'?()=>reject(Error('RESULT_ERROR')):()=>resolve({status:'Ready',bytes:new ArrayBuffer(0),release:()=>++releases}))};};
  f.c.schedule=()=>++schedules;f.c.call=(cmd,args)=>{if(args.action==='status')return{failed:'0',requestReady:true,token:Array(8).fill('1')};if(args.action==='take')return{bytes:1};if(args.action==='complete'){++complete;if(mode==='complete')throw Error('COMPLETE_ERROR');return{};}throw Error('unexpected');};
  f.c.pump();settle?.();await Promise.resolve();await Promise.resolve();assert.equal(complete,1);assert.equal(f.c.pendingTask,null);assert.equal(schedules,1);assert.equal(f.reads.errors.length,1);assert.equal(releases,mode==='complete'?1:0);
 }
});
test('actual render consumes current status on both sides of owner frame mutation',()=>{
 const source=root.slice(root.indexOf('  let eraseIdle ='),root.indexOf('  const schedule ='));
 const f=rootFixture();let ready=false,reads=[],initial=true;
 // A closed-client observation and the owner's workerPoll flag request
 // fresh status on either side. An ordinary frame needs neither query.
 f.client.status=()=>{const closed=initial;initial=false;return{closed,executor:'1'};};
 f.c.call=(cmd,args)=>{if(cmd==='frame'){ready=true;return{pending:false,retry:false,workerPoll:true};}reads.push(ready);return{failed:'0',requestReady:false};};
 Object.assign(f.c,{performance,scheduled:1,pendingReceiptTimer:0,clearTimeout(){},retainedActive:false,pendingResize:false,resolveTerminals(){},dispatch(){},terminalWaiters:new Map(),text:null,schedule(){}});
 vm.runInContext(source+';render();',f.c);assert.deepEqual(reads,[false,true]);assert.deepEqual(f.reads.errors,[]);
 f.c.call=cmd=>{assert.equal(cmd,'frame');return{pending:false,retry:false};};
 vm.runInContext('render();',f.c);assert.deepEqual(f.reads.errors,[]);
});

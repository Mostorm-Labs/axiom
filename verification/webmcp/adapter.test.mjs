import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createWebCommandClient} from '../../sdk/web/axiom.mjs';
import {createWebMcpAdapter} from '../../demos/webmcp/adapter.mjs';

const target=(sessionId)=>({sessionId,canvasId:'same',connectionId:'route'});
const makeBasis=id=>({owner:id,documentId:id.repeat(32),target:{runtimeEpoch:'1',viewId:'1',viewEpoch:'1',attachmentEpoch:'1'},generation:'1'});
function registry(){const tools=new Map();return {tools,async registerTool(tool,{signal}){if(tools.has(tool.name))throw Error('collision');tools.set(tool.name,tool);signal.addEventListener('abort',()=>{if(tools.get(tool.name)===tool)tools.delete(tool.name);},{once:true});}};}
const ctrl=id=>({exportSceneJson:async()=>({basis:makeBasis(id),generation:'1',scene:{version:1,objects:[]}}),applyScenePatch:async()=>({status:'applied'}),exportImage:async()=>({mimeType:'image/png',bytes:new Uint8Array([1,2])})});
const err=async fn=>{try{await fn();return 'OK';}catch(e){return e.code||e.message;}};
const call=async(tool,args)=>{const x=await tool.execute(args);if(!x.ok)throw Object.assign(new Error(x.code),{code:x.code});return x.result;};
test('capabilities, same-name route isolation, revocation and no replay',async()=>{
 const reg=registry(), commands=createWebCommandClient(), adapter=createWebMcpAdapter({commands,modelContext:reg});let grant=true,writes=0,lose=false;
 const a=ctrl('a'), b=ctrl('b'), apply=a.applyScenePatch;a.applyScenePatch=async(...args)=>{writes++;const result=await apply(...args);if(lose)throw Error('lost');return result;};
 const select=(id,controller)=>adapter.select({target:target(id),controller,authorize:()=>grant});
 let selected=await select('one',a);assert(!selected.registered.includes('axiom_patch_atomic'));
 const old=reg.tools.get('axiom_read'),read=await call(old,{});assert.equal(read.basis.owner,'a');
 lose=true;assert.equal(await err(()=>call(reg.tools.get('axiom_patch'),{basis:read.basis,changes:[]})),'LIVE_WRITE_OUTCOME_UNKNOWN');
 assert.equal(await err(()=>call(reg.tools.get('axiom_patch'),{basis:read.basis,changes:[]})),'LIVE_READ_REQUIRED_NOT_DISPATCHED');assert.equal(writes,1);
 await select('two',b);assert.equal(await err(()=>call(old,{})),'WEBMCP_AUTHORIZATION_REVOKED');assert.equal((await call(reg.tools.get('axiom_read'),{})).basis.owner,'b');
 grant=false;assert.equal(await err(()=>call(reg.tools.get('axiom_read'),{})),'WEBMCP_ACCESS_DENIED');adapter.revoke();assert.equal(reg.tools.size,0);adapter.dispose();
});
test('unsupported and registration collisions fail closed without disturbing existing tools',async()=>{
 const commands=createWebCommandClient(), no=createWebMcpAdapter({commands,modelContext:null});assert.deepEqual(await no.select({target:target('x'),controller:ctrl('a'),authorize:()=>true}),{supported:false,registered:[]});
 const reg=registry(),foreign={name:'axiom_read'};reg.tools.set(foreign.name,foreign);const adapter=createWebMcpAdapter({commands,modelContext:reg});
 assert.equal(await err(()=>adapter.select({target:target('x'),controller:ctrl('a'),authorize:()=>true})),'collision');assert.equal(reg.tools.size,1);assert.equal(reg.tools.get('axiom_read'),foreign);
});
test('revocation during an admitted write reports unknown and fences stale closures',async()=>{
 const reg=registry(),commands=createWebCommandClient(),adapter=createWebMcpAdapter({commands,modelContext:reg});let release,started;const begun=new Promise(r=>started=r);
 const a=ctrl('a');a.applyScenePatch=async()=>{started();await new Promise(r=>release=r);return {status:'applied'};};
 await adapter.select({target:target('x'),controller:a,authorize:()=>true});const read=await call(reg.tools.get('axiom_read'),{}), tool=reg.tools.get('axiom_patch');const pending=call(tool,{basis:read.basis,changes:[]});await begun;adapter.revoke();release();assert.equal(await err(()=>pending),'LIVE_WRITE_OUTCOME_UNKNOWN');assert.equal(await err(()=>call(tool,{basis:read.basis,changes:[]})),'WEBMCP_AUTHORIZATION_REVOKED');
});
test('read-only grant advertises no writes and a pending registration cannot revive a revoked grant',async()=>{
 const reg=registry(),commands=createWebCommandClient(),adapter=createWebMcpAdapter({commands,modelContext:reg});
 const selected=await adapter.select({target:target('x'),controller:ctrl('a'),authorize:p=>p==='read'});
 assert(selected.registered.includes('axiom_read'));assert(!selected.registered.includes('axiom_patch'));adapter.revoke();
 let finish,started;const begun=new Promise(r=>started=r), slow=registry(), register=slow.registerTool;
 slow.registerTool=async(...args)=>{await register(...args);started();await new Promise(r=>finish=r);};
 const other=createWebMcpAdapter({commands,modelContext:slow}),pending=other.select({target:target('y'),controller:ctrl('b'),authorize:()=>true});await begun;other.revoke();finish();
 assert.equal(await err(()=>pending),'WEBMCP_AUTHORIZATION_REVOKED');assert.equal(slow.tools.size,0);other.dispose();adapter.dispose();
});

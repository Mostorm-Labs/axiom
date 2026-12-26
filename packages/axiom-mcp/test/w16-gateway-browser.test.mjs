import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes} from 'node:crypto';
import {resolve} from 'node:path';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {withBrowser} from '../../../verification/mcp-p0-e2e/browser-harness.mjs';
const sdk=process.env.AXIOM_W16_WEB_SDK, token=()=>randomBytes(32).toString('hex');
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const value=result=>{if(result.isError)throw Error(result.content?.[0]?.text);return JSON.parse(result.content[0].text);};
const html=`<!doctype html><div id="mount" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';import {createLiveAgent} from '/agent.mjs';
try {const controller=await createController({mount:document.querySelector('#mount'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 await controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',generation:(await controller.readState()).generation,kind:'rectangle',bounds:{x:40,y:40,width:80,height:60}});
 await controller.createShape({objectId:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',generation:(await controller.readState()).generation,kind:'rectangle',bounds:{x:180,y:40,width:80,height:60}});
 const wrapper={...controller,transformIntentGroup:async input=>{const result=await controller.transformIntentGroup(input);window.p0.applied++;if(window.p0.hold)await new Promise(resolve=>window.p0.release=resolve);return result;}};
 const agent=createLiveAgent({controller:wrapper,commands:createWebCommandClient(),sessionId:'s',canvasId:'c',authorize:()=>true,reconnectDelay:30});
 window.p0={controller,agent,hold:false,applied:0,release:null};
}catch(e){window.p0error=String(e?.stack||e)}</script>`;

test('real MCP and Web Runtime recover a committed lost response without replay', {timeout:180000},async()=>{
 assert.ok(sdk,'set AXIOM_W16_WEB_SDK to the matching task build');
 await withBrowser({sdk,agent:resolve('packages/axiom-live/index.mjs'),html},async({origin,evaluate,browserVersion})=>{
  let gateway,client,other;
  try {
   const browserToken=token(),clientToken=token(),otherToken=token(),board={sessionId:'s',canvasId:'c',permissions:['read','write']};
   gateway=await startLoopbackGateway({origin,browsers:[{...board,token:browserToken,peerId:'w16'}],clients:[{token:clientToken,targets:[board]},{token:otherToken,targets:[board]}]});
   await evaluate(`window.p0.agent.start({url:'ws://127.0.0.1:${gateway.port}/agent',token:${JSON.stringify(browserToken)},gateway:true})`);
   for(let i=0;i<200&&!await evaluate('Boolean(window.p0.agent.target)');i++)await delay(25);
   const connect=async credential=>{const c=new Client({name:'w16-test',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
   client=await connect(clientToken);other=await connect(otherToken);
   const call=(c,name,args={})=>c.callTool({name,arguments:args});let target=value(await call(client,'live_targets'))[0];assert(target);
   const basis=async()=>value(await call(client,'live_project_basis',{target})).basis;
   const groupId='1'.repeat(32),batchId='2'.repeat(32),objectIds=['a'.repeat(32)],transform={objectIds,matrix:[1,0,0,1,5,0]};
   value(await call(client,'live_intent_begin',{target,basis:await basis(),groupId}));
   assert((await call(other,'live_intent_read',{target,basis:await basis(),groupId})).isError);
   const preview=value(await call(client,'live_intent_preview',{target,basis:await basis(),groupId,batchId,transform}));
   assert.equal(preview.preview[0].matrix[4],45);assert.equal(await evaluate('(async()=> (await window.p0.controller.readShape("a".repeat(32))).transform[4])()'),40);
   await evaluate('window.p0.hold=true');
   const pending=call(client,'live_intent_transform',{target,basis:await basis(),groupId,batchId,transform});
   for(let i=0;i<200&&!await evaluate('Boolean(window.p0.release)');i++)await delay(25);
   assert.equal(await evaluate('window.p0.applied'),1);gateway.disconnectBrowser(browserToken);await evaluate('window.p0.release()');
   assert((await pending).isError);
   let replacement;for(let i=0;i<200;i++){const current=await evaluate('window.p0.agent.target');if(current&&current.connectionId!==target.connectionId){replacement=current;break;}await delay(25);}
   assert(replacement);target=replacement;
   const status=value(await call(client,'live_intent_read',{target,basis:await basis(),groupId}));
   assert.equal(status.batches.length,1);assert.equal(status.batches[0].batchId,batchId);assert.equal(status.batches[0].commits.length,1);
   assert.equal(await evaluate('window.p0.applied'),1);assert.equal(await evaluate('(async()=> (await window.p0.controller.readShape("a".repeat(32))).transform[4])()'),45);
   assert((await call(client,'live_intent_transform',{target,basis:await basis(),groupId,batchId,transform})).isError);
   assert.equal(await evaluate('(async()=> (await window.p0.controller.readShape("a".repeat(32))).transform[4])()'),45);
   value(await call(client,'live_intent_finish',{target,basis:await basis(),groupId}));
   await evaluate('window.p0.controller.undo()');assert.equal(await evaluate('(async()=> (await window.p0.controller.readShape("a".repeat(32))).transform[4])()'),40);
   await evaluate('window.p0.controller.redo()');assert.equal(await evaluate('(async()=> (await window.p0.controller.readShape("a".repeat(32))).transform[4])()'),45);
   console.log(JSON.stringify({browserVersion,status}));
  } finally {await client?.close();await other?.close();await gateway?.close();}
 });
});

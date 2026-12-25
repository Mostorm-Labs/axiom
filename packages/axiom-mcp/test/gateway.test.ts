import {test} from 'node:test';
import assert from 'node:assert/strict';
import WebSocket from 'ws';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {createWebCommandClient} from '@mostorm/axiom';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createLiveAgent} from '../../axiom-live/index.mjs';
import {once} from 'node:events';
import {request} from 'node:http';

const origin='http://localhost:5173';
const browserToken='browser-token-for-isolated-test-123456789';
const clientToken='client-token-for-isolated-test--123456789';
const otherToken='another-token-for-isolated-test-123456789';
const wait=async(fn:()=>boolean)=>{const until=Date.now()+5000;while(!fn()){if(Date.now()>until)throw Error('timeout');await new Promise(r=>setTimeout(r,10));}};
const result=(r:any)=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};

test('gateway Agent requires an explicit browser authorization policy',()=>{
  const agent=createLiveAgent({controller:{},sessionId:'s',canvasId:'c',commands:createWebCommandClient()});
  assert.throws(()=>agent.start({url:'ws://127.0.0.1:1234/agent',token:browserToken,gateway:true}),/GATEWAY_COMMANDS_REQUIRED/);
});

test('Streamable HTTP client discovers and reads an explicitly granted Agent',async()=>{
  const grant={sessionId:'s',canvasId:'c',permissions:['read','write'] as const};
  const options={origin,browsers:[{token:browserToken,peerId:'device',...grant,permissions:[...grant.permissions]}],clients:[{token:clientToken,targets:[{...grant,permissions:[...grant.permissions]}]},{token:otherToken,targets:[{...grant,permissions:[...grant.permissions]}]}]};
  const gateway=await startLoopbackGateway(options);options.origin='https://evil.invalid';options.browsers[0].sessionId='foreign';(options.clients[0].targets[0].permissions as string[]).push('revoke');
  const sockets:WebSocket[]=[];
  class Socket extends WebSocket {constructor(url:string){super(url,{origin});sockets.push(this);}}
  const model={async exportSceneJson(){return {basis:{owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'},generation:'1',scene:{version:1,objects:[]}};}};
  const agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,commands:createWebCommandClient(),authorize:()=>true,reconnectDelay:25});
  const transport=new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}});
  const client=new Client({name:'gateway-test',version:'1'});
  try {
    agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken,gateway:true});await wait(()=>agent.state==='connected');
    await client.connect(transport);
    assert((await client.listTools()).tools.some(t=>t.name==='live_read'));
    const targets=result(await client.callTool({name:'live_targets',arguments:{}}));assert.deepEqual(targets,[agent.target]);
    assert((await client.callTool({name:'live_revoke',arguments:{target:targets[0]}})).isError);
    assert.deepEqual(result(await client.callTool({name:'live_select',arguments:{target:targets[0]}})),targets[0]);
    const read=result(await client.callTool({name:'live_read',arguments:{target:targets[0]}}));assert.equal(read.scene.objects.length,0);
    for(const method of ['GET','POST','DELETE']) {const denied=await fetch(`http://127.0.0.1:${gateway.port}/mcp`,{method,headers:{origin:'https://evil.invalid',authorization:`Bearer ${clientToken}`}});assert.equal(denied.status,403);}
    const stolen=await fetch(`http://127.0.0.1:${gateway.port}/mcp`,{headers:{authorization:`Bearer ${otherToken}`,'mcp-session-id':transport.sessionId!}});assert.equal(stolen.status,404);
    const missing=await fetch(`http://127.0.0.1:${gateway.port}/mcp`,{headers:{'mcp-session-id':transport.sessionId!}});assert.equal(missing.status,401);
    const version=await fetch(`http://127.0.0.1:${gateway.port}/mcp`,{headers:{authorization:`Bearer ${clientToken}`,'mcp-session-id':transport.sessionId!,'mcp-protocol-version':'1900-01-01',accept:'text/event-stream'}});assert.equal(version.status,400);
    const host=await new Promise<number>((resolve,reject)=>{const req=request({host:'127.0.0.1',port:gateway.port,path:'/mcp',headers:{host:'evil.invalid',authorization:`Bearer ${clientToken}`}},res=>{resolve(res.statusCode!);res.resume();});req.on('error',reject);req.end();});assert.equal(host,403);
    const wrongOrigin=new WebSocket(`ws://127.0.0.1:${gateway.port}/agent`,{origin:'https://evil.invalid'});
    const status=await new Promise<number>(resolve=>wrongOrigin.once('unexpected-response',(_req,res)=>{resolve(res.statusCode!);res.resume();}));assert.equal(status,403);
    const badCredential=new WebSocket(`ws://127.0.0.1:${gateway.port}/agent`,{origin});await once(badCredential,'open');
    const badClosed=once(badCredential,'close');badCredential.send(JSON.stringify({jsonrpc:'2.0',id:'authenticate',method:'session.authenticate',params:{token:'invalid'}}));await badClosed;
    const spoof=new WebSocket(`ws://127.0.0.1:${gateway.port}/agent`,{origin});await once(spoof,'open');
    const ack=once(spoof,'message');spoof.send(JSON.stringify({jsonrpc:'2.0',id:'authenticate',method:'session.authenticate',params:{token:browserToken}}));await ack;
    const rejection=once(spoof,'message'),closed=once(spoof,'close');
    spoof.send(JSON.stringify({jsonrpc:'2.0',id:'register',method:'session.register',params:{protocol:'axiom-live-trusted/1',sessionId:'foreign',canvasId:'c',generation:'x',capabilities:['scene.read']}}));
    const [frame]:any=await rejection;assert.equal(JSON.parse(frame.toString()).error.message,'REGISTRATION_REJECTED');await closed;
    assert.deepEqual(result(await client.callTool({name:'live_targets',arguments:{}})),targets);
  } finally {agent.stop();await client.close();await gateway.close();}
});

test('revoking a client during an admitted write closes its stream and never replays',async()=>{
  const gateway=await startLoopbackGateway({origin,browsers:[{token:browserToken,peerId:'device',sessionId:'s',canvasId:'c',permissions:['read','write']}],clients:[{token:clientToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read','write']}]}]});
  class Socket extends WebSocket {constructor(url:string){super(url,{origin});}}
  let release!:()=>void,started!:()=>void,writes=0;const entered=new Promise<void>(r=>started=r),held=new Promise<void>(r=>release=r);
  const basis={owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'};
  const model={async exportSceneJson(){return {basis,generation:'1',scene:{version:1,objects:[]}};},async applyScenePatch(){writes++;started();await held;return {status:'applied',basis,results:[]};}};
  const agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,commands:createWebCommandClient(),authorize:()=>true,reconnectDelay:25});
  const transport=new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}});
  const client=new Client({name:'revocation-test',version:'1'});
  try {
    agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken,gateway:true});await wait(()=>agent.state==='connected');await client.connect(transport);
    const target=result(await client.callTool({name:'live_targets',arguments:{}}))[0],read=result(await client.callTool({name:'live_read',arguments:{target}}));
    const pending=client.callTool({name:'live_patch',arguments:{target,basis:read.basis,changes:[]}}).then(r=>r.isError?'unknown':'unexpected-success',()=> 'disconnected');
    await entered;await gateway.revokeClient(clientToken);
    const outcome=await Promise.race([pending,new Promise(r=>setTimeout(()=>r('timeout'),2000))]);assert.notEqual(outcome,'timeout');assert.notEqual(outcome,'unexpected-success');
    release();await new Promise(r=>setTimeout(r,100));assert.equal(writes,1);
  } finally {release();agent.stop();await client.close();await gateway.close();}
});

test('browser authorization withdrawn during a write cannot return success',async()=>{
  const gateway=await startLoopbackGateway({origin,browsers:[{token:browserToken,peerId:'device',sessionId:'s',canvasId:'c',permissions:['read','write']}],clients:[{token:clientToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read','write']}]}]});
  class Socket extends WebSocket {constructor(url:string){super(url,{origin});}}
  let release!:()=>void,started!:()=>void,allowed=true,writes=0;const entered=new Promise<void>(r=>started=r),held=new Promise<void>(r=>release=r);
  const basis={owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'};
  const model={async exportSceneJson(){return {basis,generation:'1',scene:{version:1,objects:[]}};},async applyScenePatch(){writes++;started();await held;return {status:'applied',basis,results:[]};}};
  const agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,commands:createWebCommandClient(),authorize:()=>allowed,reconnectDelay:25});
  const client=new Client({name:'browser-policy-test',version:'1'});
  try {
    agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken,gateway:true});await wait(()=>agent.state==='connected');
    await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const target=result(await client.callTool({name:'live_targets',arguments:{}}))[0],read=result(await client.callTool({name:'live_read',arguments:{target}}));
    const pending=client.callTool({name:'live_patch',arguments:{target,basis:read.basis,changes:[]}});await entered;allowed=false;release();
    const failed:any=await pending;assert(failed.isError);assert.match(failed.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);assert.equal(writes,1);
    assert((await client.callTool({name:'live_read',arguments:{target}})).isError);
  } finally {release();agent.stop();await client.close();await gateway.close();}
});

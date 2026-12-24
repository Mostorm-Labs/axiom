import {test} from 'node:test';
import assert from 'node:assert/strict';
import WebSocket from 'ws';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {createWebCommandClient} from '@mostorm/axiom';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createLiveAgent} from '../../axiom-live/index.mjs';

const origin='http://localhost:5173';
const browserToken='browser-token-for-isolated-test-123456789';
const clientToken='client-token-for-isolated-test--123456789';
const wait=async(fn:()=>boolean)=>{const until=Date.now()+5000;while(!fn()){if(Date.now()>until)throw Error('timeout');await new Promise(r=>setTimeout(r,10));}};
const result=(r:any)=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};

test('Streamable HTTP client discovers and reads an explicitly granted Agent',async()=>{
  const gateway=await startLoopbackGateway({origin,browsers:[{token:browserToken,peerId:'device',sessionId:'s',canvasId:'c',permissions:['read','write']}],clients:[{token:clientToken,targets:[{sessionId:'s',canvasId:'c',permissions:['read','write']}]}]});
  const sockets:WebSocket[]=[];
  class Socket extends WebSocket {constructor(url:string){super(url,{origin});sockets.push(this);}}
  const model={async exportSceneJson(){return {basis:{owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'},generation:'1',scene:{version:1,objects:[]}};}};
  const agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,commands:createWebCommandClient(),reconnectDelay:25});
  const transport=new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}});
  const client=new Client({name:'gateway-test',version:'1'});
  try {
    agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken,gateway:true});await wait(()=>agent.state==='connected');
    await client.connect(transport);
    assert((await client.listTools()).tools.some(t=>t.name==='live_read'));
    const targets=result(await client.callTool({name:'live_targets',arguments:{}}));assert.deepEqual(targets,[agent.target]);
    assert.deepEqual(result(await client.callTool({name:'live_select',arguments:{target:targets[0]}})),targets[0]);
    const read=result(await client.callTool({name:'live_read',arguments:{target:targets[0]}}));assert.equal(read.scene.objects.length,0);
    const denied=await fetch(`http://127.0.0.1:${gateway.port}/mcp`,{headers:{origin:'https://evil.invalid',authorization:`Bearer ${clientToken}`}});assert.equal(denied.status,403);
  } finally {agent.stop();await client.close();await gateway.close();}
});

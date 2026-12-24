import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import WebSocket from 'ws';
import {createWebCommandClient} from '@mostorm/axiom';
import {createLiveAgent} from '../../axiom-live/index.mjs';

test('documented loopback host and MCP client examples interoperate', {timeout:15000},async()=>{
  const origin='http://localhost:5173',browserToken='example-browser-secret-12345678901234567890',clientToken='example-client-secret--12345678901234567890';
  const env={...process.env,AXIOM_GATEWAY_ORIGIN:origin,AXIOM_GATEWAY_SESSION_ID:'s',AXIOM_GATEWAY_CANVAS_ID:'c',AXIOM_GATEWAY_BROWSER_TOKEN:browserToken,AXIOM_GATEWAY_CLIENT_TOKEN:clientToken};
  const host=spawn(process.execPath,['dist/gateway-example.js'],{env,stdio:['ignore','pipe','pipe']});let output='',errors='',agent:any;
  host.stdout.on('data',chunk=>output+=chunk);host.stderr.on('data',chunk=>errors+=chunk);
  try {
    const deadline=Date.now()+5000;while(!output.includes('Browser Agent:')) {if(host.exitCode!==null || Date.now()>deadline)throw Error(errors || 'host startup timeout');await new Promise(r=>setTimeout(r,10));}
    const port=Number(output.match(/127\.0\.0\.1:(\d+)\/mcp/)?.[1]);assert(port>0);assert(!output.includes(browserToken));assert(!output.includes(clientToken));
    class Socket extends WebSocket {constructor(url:string){super(url,{origin});}}
    const model={async exportSceneJson(){return {basis:{owner:'owner',documentId:'0123456789abcdef0123456789abcdef',target:{runtimeEpoch:'1',viewId:'2',viewEpoch:'3',attachmentEpoch:'4'},generation:'1'},generation:'1',scene:{version:1,objects:[]}};}};
    agent=createLiveAgent({controller:model,sessionId:'s',canvasId:'c',WebSocket:Socket,commands:createWebCommandClient(),authorize:()=>true,reconnectDelay:25});
    agent.start({url:`ws://127.0.0.1:${port}/agent`,token:browserToken,gateway:true});
    while(agent.state!=='connected'){if(Date.now()>deadline)throw Error('agent timeout');await new Promise(r=>setTimeout(r,10));}
    const child=spawn(process.execPath,['dist/gateway-client-example.js'],{env:{...env,AXIOM_GATEWAY_MCP_URL:`http://127.0.0.1:${port}/mcp`},stdio:['ignore','pipe','pipe']});let stdout='',stderr='';
    child.stdout.on('data',chunk=>stdout+=chunk);child.stderr.on('data',chunk=>stderr+=chunk);const [code]=await once(child,'exit');assert.equal(code,0,stderr);
    const response=JSON.parse(stdout);assert.equal(JSON.parse(response.content[0].text).scene.objects.length,0);assert(!stdout.includes(clientToken));
  } finally {agent?.stop();if(host.exitCode===null){const closed=once(host,'exit');host.kill('SIGTERM');await closed;}}
});

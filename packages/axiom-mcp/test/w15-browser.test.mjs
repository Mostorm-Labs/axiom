import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {randomBytes} from 'node:crypto';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {launchChrome} from './chrome-probe.mjs';
import {closeBrowser} from '../../../verification/web-test-cleanup.mjs';

const sdk=process.env.AXIOM_W15_WEB_SDK;
const chrome=process.env.AXIOM_W15_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const delay=ms=>new Promise(r=>setTimeout(r,ms)),token=()=>randomBytes(32).toString('hex');
const value=r=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};
const html=`<!doctype html><div id="mount" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';import {createLiveAgent} from '/agent.mjs';
try {const controller=await createController({mount:document.querySelector('#mount'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 const agent=createLiveAgent({controller,commands:createWebCommandClient(),sessionId:'s',canvasId:'c',authorize:()=>true,reconnectDelay:50});
 await controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',generation:(await controller.readState()).generation,kind:'rectangle',bounds:{x:40,y:40,width:80,height:60}});
 await controller.createShape({objectId:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',generation:(await controller.readState()).generation,kind:'rectangle',bounds:{x:180,y:40,width:80,height:60}});
 await controller.selectTool('select');
 window.w15={controller,agent,async click(x,y){const c=document.querySelector('canvas');const r=c.getBoundingClientRect();for(const type of ['pointerdown','pointerup'])c.dispatchEvent(new PointerEvent(type,{pointerId:1,pointerType:'mouse',clientX:r.left+x,clientY:r.top+y,button:0,buttons:type==='pointerdown'?1:0,bubbles:true}));await new Promise(r=>setTimeout(r,100));}};
}catch(e){window.w15error=String(e?.stack||e)}</script>`;

test('real Web selection deltas, gaps, disconnect fencing and bounded watchers', {skip:!sdk&&'set AXIOM_W15_WEB_SDK',timeout:180000}, async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w15-browser-'));let browser,socket,gateway,client,peer;
  const http=createServer(async(req,res)=>{try{const p=new URL(req.url,'http://localhost').pathname;let data;
    if(p==='/'){res.setHeader('content-type','text/html');data=html;}
    else if(p==='/agent.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../axiom-live/index.mjs',import.meta.url));}
    else if(p.startsWith('/sdk/')){const file=path.resolve(sdk,'.'+p.slice(4));if(!file.startsWith(path.resolve(sdk)+path.sep))throw Error();res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}
    else throw Error();res.end(data);}catch{res.writeHead(404);res.end();}});
  try {
    await new Promise(r=>http.listen(0,'127.0.0.1',r));const origin=`http://127.0.0.1:${http.address().port}`;
    const browserToken=token(),clientToken=token(),peerToken=token(),board={sessionId:'s',canvasId:'c',permissions:['read','write']};
    gateway=await startLoopbackGateway({origin,browsers:[{...board,token:browserToken,peerId:'w15'}],clients:[{token:clientToken,targets:[board]},{token:peerToken,targets:[board]}]});
    const launched=await launchChrome(chrome,path.join(root,'profile'),[]);browser=launched.browser;
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let id=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id,timer=setTimeout(()=>{pending.delete(n);reject(Error('CDP timeout'));},30000);pending.set(n,{resolve,reject,timer});socket.send(JSON.stringify({id:n,method,params}));});
    const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:origin});
    for(let i=0;i<600&&!await evaluate('Boolean(window.w15||window.w15error)');i++)await delay(50);
    assert.equal(await evaluate('window.w15error||null'),null);assert(await evaluate('Boolean(window.w15)'));
    await evaluate(`window.w15.agent.start({url:'ws://127.0.0.1:${gateway.port}/agent',token:${JSON.stringify(browserToken)},gateway:true})`);
    for(let i=0;i<200&&!await evaluate('Boolean(window.w15.agent.target)');i++)await delay(25);
    const connect=async credential=>{const c=new Client({name:'w15-test',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
    client=await connect(clientToken);peer=await connect(peerToken);
    const call=(c,name,args={})=>c.callTool({name,arguments:args});const target=value(await call(client,'live_targets'))[0];
    assert(target);const initialSelection=await evaluate('window.w15.controller.readSelection()');
    const initialResponse=await call(client,'live_selection_subscribe',{target});assert(!initialResponse.isError,JSON.stringify({initialResponse,initialSelection}));
    const start=value(initialResponse);assert.deepEqual(start.state.roots,[]);
    assert((await call(peer,'live_selection_poll',{subscription:start.subscription})).isError);
    await evaluate('window.w15.click(60,60)');let e=value(await call(client,'live_selection_poll',{subscription:start.subscription}));
    assert.equal(e.type,'delta',JSON.stringify(e));assert.deepEqual(e.added,['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa']);
    const debug=await evaluate('(async()=>({hierarchy:await window.w15.controller.readObjectHierarchy(),basis:await window.w15.controller.readSceneBasis()}))()');
    const selectedReply=await call(client,'live_objects',{target,filter:{selected:true}});assert(!selectedReply.isError,JSON.stringify({selectedReply,debug}));
    const selected=value(selectedReply);assert.equal(selected.objects[0].objectId,'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa');
    await evaluate('window.w15.click(200,60)');e=value(await call(client,'live_selection_poll',{subscription:start.subscription}));
    assert.equal(e.type,'delta',JSON.stringify(e));assert.deepEqual(e.added,['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb']);assert.deepEqual(e.removed,['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa']);
    await evaluate('window.w15.click(60,60)');await evaluate('window.w15.click(200,60)');
    e=value(await call(client,'live_selection_poll',{subscription:start.subscription}));assert.equal(e.type,'resync',JSON.stringify(e));assert.equal(e.reason,'gap');
    const slow=value(await call(client,'live_selection_subscribe',{target}));
    await evaluate('window.w15.controller.createShape({kind:"rectangle",bounds:{x:300,y:40,width:40,height:40}})');
    assert.equal(value(await call(client,'live_selection_poll',{subscription:slow.subscription})).type,'unchanged');
    gateway.disconnectBrowser(browserToken);assert((await call(client,'live_selection_poll',{subscription:start.subscription})).isError);
    let replacement;for(let i=0;i<200;i++){const current=await evaluate('window.w15.agent.target');if(current && current.connectionId!==target.connectionId){replacement=current;break;}await delay(25);}
    assert(replacement);assert.notEqual(replacement.connectionId,target.connectionId);
    assert((await call(client,'live_selection_poll',{subscription:start.subscription})).isError);
    const fresh=value(await call(client,'live_selection_subscribe',{target:replacement}));
    assert.equal(fresh.type,'snapshot');assert.deepEqual(fresh.state.roots,['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb']);
  } finally {try{await client?.close();await peer?.close();await gateway?.close();}finally{socket?.close();if(browser)await closeBrowser(browser);await new Promise(r=>http.close(r));await rm(root,{recursive:true,force:true});}}
});

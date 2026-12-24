import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {randomBytes,createHash} from 'node:crypto';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {launchChrome} from './chrome-probe.mjs';
import {closeBrowser} from '../../../verification/web-test-cleanup.mjs';

const sdk=process.env.AXIOM_W4_WEB_SDK;
const chrome=process.env.AXIOM_W4_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const delay=ms=>new Promise(r=>setTimeout(r,ms));
const token=()=>randomBytes(32).toString('hex');
const html=`<!doctype html><div id="mount" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
import {createLiveAgent} from '/agent.mjs';
try {
 const controller=await createController({mount:document.getElementById('mount'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 let allowed=true;
 const agent=createLiveAgent({controller,commands:createWebCommandClient(),sessionId:'session-a',canvasId:'canvas-a',authorize:()=>allowed,reconnectDelay:100});
 window.w4={controller,agent,deny(){allowed=false},stop(){agent.stop()}};
} catch(error) {window.w4error=error.stack||String(error)}
</script>`;
const result=r=>{if(r.isError) throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};

test('real Chrome and matching WASM through Streamable HTTP and WebSocket', {skip:!sdk&&'set AXIOM_W4_WEB_SDK',timeout:180000}, async()=>{
  assert(path.isAbsolute(sdk));const root=await mkdtemp(path.join(tmpdir(),'axiom-w4-'));let browser,socket,gateway,client;
  const staticServer=createServer(async(req,res)=>{try{
    const p=new URL(req.url,'http://localhost').pathname;let data;
    if(p==='/'){res.setHeader('content-type','text/html');data=html;}
    else if(p==='/agent.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../axiom-live/index.mjs',import.meta.url));}
    else if(p.startsWith('/sdk/')) {const file=path.resolve(sdk,'.'+p.slice(4));if(!file.startsWith(path.resolve(sdk)+path.sep))throw Error();res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}
    else throw Error();res.end(data);
  }catch{res.writeHead(404);res.end();}});
  try {
    await new Promise(r=>staticServer.listen(0,'127.0.0.1',r));const origin=`http://127.0.0.1:${staticServer.address().port}`;
    const browserToken=token(),clientToken=token();
    gateway=await startLoopbackGateway({origin,browsers:[{token:browserToken,peerId:'device-a',sessionId:'session-a',canvasId:'canvas-a',permissions:['read','write']}],clients:[{token:clientToken,targets:[{sessionId:'session-a',canvasId:'canvas-a',permissions:['read','write']}]}]});
    const launched=await launchChrome(chrome,path.join(root,'profile'));browser=launched.browser;
    const version=await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r=>r.json());
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let id=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data);if(pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;const timer=setTimeout(()=>{pending.delete(n);reject(Error('CDP timeout'));},90000);pending.set(n,{resolve,reject,timer});socket.send(JSON.stringify({id:n,method,params}));});
    const evaluate=async expression=>{const x=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(x.exceptionDetails)throw Error(JSON.stringify(x.exceptionDetails));return x.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:origin});
    for(let i=0;i<600&&!await evaluate('Boolean(window.w4||window.w4error)');i++)await delay(50);
    assert.equal(await evaluate('window.w4error||null'),null);assert(await evaluate('Boolean(window.w4)'));
    await evaluate(`window.w4.agent.start({url:${JSON.stringify(`ws://127.0.0.1:${gateway.port}/agent`)},token:${JSON.stringify(browserToken)},gateway:true})`);
    for(let i=0;i<200&&!await evaluate("window.w4.agent.state==='connected'");i++)await delay(25);
    assert.equal(await evaluate('window.w4.agent.state'),'connected');
    client=new Client({name:'axiom-w4-real-browser',version:'1'});
    await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    assert((await client.listTools()).tools.some(t=>t.name==='live_read'));
    const targets=result(await client.callTool({name:'live_targets',arguments:{}}));assert.equal(targets.length,1);
    assert.deepEqual(result(await client.callTool({name:'live_select',arguments:{target:targets[0]}})),targets[0]);
    const read=result(await client.callTool({name:'live_read',arguments:{target:targets[0]}}));assert.equal(read.scene.objects.length,0);
    console.log(JSON.stringify({browser:version.Browser,build:await evaluate('window.w4.controller.readBuildInfo()'),wasm:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex'),read:'empty authorized board'}));
    await evaluate('window.w4.stop()');
  } finally {
    await client?.close();await gateway?.close();try {await closeBrowser(browser,socket);} finally {socket?.close();await new Promise(r=>staticServer.close(r));await rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250});}
  }
});

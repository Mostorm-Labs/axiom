import {test} from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {randomBytes,createHash,X509Certificate} from 'node:crypto';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway,startSecureGateway} from '../dist/gateway.js';
import {launchChrome} from './chrome-probe.mjs';
import {closeBrowser} from '../../../verification/web-test-cleanup.mjs';

const sdk=process.env.AXIOM_W4_WEB_SDK;
const chrome=process.env.AXIOM_W4_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const tlsCert=process.env.AXIOM_W4_TLS_CERT, tlsKey=process.env.AXIOM_W4_TLS_KEY;
const delay=ms=>new Promise(r=>setTimeout(r,ms));
const token=()=>randomBytes(32).toString('hex');
const html=`<!doctype html><div id="mount" style="width:600px;height:400px"></div><div id="mount2" style="width:600px;height:400px"></div><script type="module">
import {createController,createWebCommandClient} from '/sdk/axiom.mjs';
import {createLiveAgent} from '/agent.mjs';
import {createCli} from '/cli.mjs';import {createWebMcpAdapter} from '/webmcp.mjs';
try {
 const controller=await createController({mount:document.getElementById('mount'),documentId:'11111111111111111111111111111111',permission:'localSingleUser'});
 const other=await createController({mount:document.getElementById('mount2'),documentId:'22222222222222222222222222222222',permission:'localSingleUser'});
 let allowed=true,hold=false,release,committed=false,writes=0;
 const wrapped={readBuildInfo:()=>controller.readBuildInfo(),exportSceneJson:()=>controller.exportSceneJson(),exportImage:o=>controller.exportImage(o),importSceneJson:(...a)=>controller.importSceneJson(...a),applyScenePatchAtomic:(...a)=>controller.applyScenePatchAtomic(...a),async applyScenePatch(...a){writes++;const value=await controller.applyScenePatch(...a);if(hold){hold=false;committed=true;await new Promise(r=>release=r);}return value;}};
 const agent=createLiveAgent({controller:wrapped,commands:createWebCommandClient(),sessionId:'session-a',canvasId:'canvas-a',sessionName:'Same',canvasName:'Same',authorize:()=>allowed,reconnectDelay:100});
 const agent2=createLiveAgent({controller:other,commands:createWebCommandClient(),sessionId:'session-b',canvasId:'canvas-b',sessionName:'Same',canvasName:'Same',authorize:()=>true,reconnectDelay:100});
 const localTarget={sessionId:'local',canvasId:'local-a',connectionId:'cli'},localCommands=createWebCommandClient();
 localCommands.register({target:localTarget,controller,authorize:()=>true});
 const cli=createCli({client:localCommands,boards:new Map([['A',{target:localTarget}]])});
 const webmcp=createWebMcpAdapter({commands:createWebCommandClient()});
 const webmcpState=await webmcp.select({target:{...localTarget,connectionId:'webmcp'},controller,authorize:()=>true});
 window.w4={controller,agent,agent2,cli,webmcp,webmcpState,deny(){allowed=false},hold(){hold=true;committed=false},get committed(){return committed},get writes(){return writes},release(){release?.()},stop(){agent.stop();agent2.stop();webmcp.dispose()}};
} catch(error) {window.w4error=error.stack||String(error)}
</script>`;
const result=r=>{if(r.isError) throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};

test('real Chrome and matching WASM through Streamable HTTP and WebSocket', {skip:!sdk&&'set AXIOM_W4_WEB_SDK',timeout:180000}, async()=>{
  assert(path.isAbsolute(sdk));const root=await mkdtemp(path.join(tmpdir(),'axiom-w4-'));let browser,socket,gateway,client,clientB,clientPeer,clientReadOnly;
  const staticServer=createServer(async(req,res)=>{try{
    const p=new URL(req.url,'http://localhost').pathname;let data;
    if(p==='/'){res.setHeader('content-type','text/html');data=html;}
    else if(p==='/agent.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../axiom-live/index.mjs',import.meta.url));}
    else if(p==='/cli.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../../demos/web-cli/cli.mjs',import.meta.url));}
    else if(p==='/webmcp.mjs'){res.setHeader('content-type','text/javascript');data=await readFile(new URL('../../../demos/webmcp/adapter.mjs',import.meta.url));}
    else if(p.startsWith('/sdk/')) {const file=path.resolve(sdk,'.'+p.slice(4));if(!file.startsWith(path.resolve(sdk)+path.sep))throw Error();res.setHeader('content-type',file.endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}
    else throw Error();res.end(data);
  }catch{res.writeHead(404);res.end();}});
  try {
    await new Promise(r=>staticServer.listen(0,'127.0.0.1',r));const origin=`http://127.0.0.1:${staticServer.address().port}`;
    const browserToken=token(),browserTokenB=token(),clientToken=token(),clientTokenB=token(),peerToken=token(),readOnlyToken=token();
    const a={sessionId:'session-a',canvasId:'canvas-a',permissions:['read','write']},b={sessionId:'session-b',canvasId:'canvas-b',permissions:['read','write']};
    const config={origin,browsers:[{token:browserToken,peerId:'device-a',...a},{token:browserTokenB,peerId:'device-b',...b,permissions:['read']}],clients:[{token:clientToken,targets:[a]},{token:clientTokenB,targets:[b]},{token:peerToken,targets:[a]},{token:readOnlyToken,targets:[{...a,permissions:['read']}]}]};
    let browserArgs=['--enable-features=WebMCP'];
    if(tlsCert && tlsKey) {
      const cert=await readFile(tlsCert),key=await readFile(tlsKey);
      gateway=await startSecureGateway({...config,host:'127.0.0.1',publicHostname:'127.0.0.1',tls:{cert,key}});
      const spki=new X509Certificate(cert).publicKey.export({type:'spki',format:'der'});
      browserArgs.push(`--ignore-certificate-errors-spki-list=${createHash('sha256').update(spki).digest('base64')}`);
    } else gateway=await startLoopbackGateway(config);
    const httpScheme=tlsCert?'https':'http', wsScheme=tlsCert?'wss':'ws';
    const launched=await launchChrome(chrome,path.join(root,'profile'),browserArgs);browser=launched.browser;
    const version=await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r=>r.json());
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let id=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data);if(pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;const timer=setTimeout(()=>{pending.delete(n);reject(Error('CDP timeout'));},90000);pending.set(n,{resolve,reject,timer});socket.send(JSON.stringify({id:n,method,params}));});
    const evaluate=async expression=>{const x=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(x.exceptionDetails)throw Error(JSON.stringify(x.exceptionDetails));return x.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:origin});
    for(let i=0;i<600&&!await evaluate('Boolean(window.w4||window.w4error)');i++)await delay(50);
    assert.equal(await evaluate('window.w4error||null'),null);assert(await evaluate('Boolean(window.w4)'));
    assert.equal(await evaluate('window.w4.webmcpState.supported'),true);
    await evaluate(`window.w4.agent.start({url:${JSON.stringify(`${wsScheme}://127.0.0.1:${gateway.port}/agent`)},token:${JSON.stringify(browserToken)},gateway:true})`);
    await evaluate(`window.w4.agent2.start({url:${JSON.stringify(`${wsScheme}://127.0.0.1:${gateway.port}/agent`)},token:${JSON.stringify(browserTokenB)},gateway:true})`);
    for(let i=0;i<200&&!await evaluate("window.w4.agent.state==='connected' && window.w4.agent2.state==='connected'");i++)await delay(25);
    assert.equal(await evaluate('window.w4.agent.state'),'connected');
    assert.equal(await evaluate('window.w4.agent2.state'),'connected');
    const connect=async credential=>{const c=new Client({name:'axiom-w4-real-browser',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`${httpScheme}://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
    client=await connect(clientToken);clientB=await connect(clientTokenB);clientPeer=await connect(peerToken);clientReadOnly=await connect(readOnlyToken);
    const call=(c,name,args={})=>c.callTool({name,arguments:args});
    assert((await client.listTools()).tools.some(t=>t.name==='live_read'));
    const targets=result(await call(client,'live_targets'));assert.equal(targets.length,1);let target=targets[0];
    const targetsB=result(await call(clientB,'live_targets'));assert.equal(targetsB.length,1);const targetB=targetsB[0];
    const sessionsA=result(await call(client,'live_sessions')),sessionsB=result(await call(clientB,'live_sessions'));
    assert.equal(sessionsA[0].canvases[0].canvasName,'Same');assert.equal(sessionsB[0].canvases[0].canvasName,'Same');
    assert.notEqual(target.sessionId,targetB.sessionId);assert((await call(client,'live_read',{target:targetB})).isError);
    assert.deepEqual(result(await call(client,'live_select',{target})),target);
    let read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,0);
    assert.equal(result(await call(clientB,'live_read',{target:targetB})).scene.objects.length,0);
    const stolenBasis=await call(clientPeer,'live_patch',{target,basis:read.basis,changes:[]});assert(stolenBasis.isError);assert.match(stolenBasis.content[0].text,/LIVE_READ_REQUIRED_NOT_DISPATCHED/);
    const readOnlyRead=result(await call(clientReadOnly,'live_read',{target}));const readOnlyWrite=await call(clientReadOnly,'live_patch',{target,basis:readOnlyRead.basis,changes:[]});assert(readOnlyWrite.isError);assert.match(readOnlyWrite.content[0].text,/LIVE_TARGET_UNAVAILABLE/);
    const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
    const inserted=result(await call(client,'live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}}));assert.equal(inserted.status,'applied');
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,1);
    const atomic=result(await call(client,'live_patch_atomic',{target,basis:read.basis,changes:[{action:'add',after:read.scene.objects[0]}]}));assert.equal(atomic.status,'noChange');
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,1);
    const image=await call(client,'live_screenshot',{target});assert.equal(image.content[0].mimeType,'image/png');assert.deepEqual([...Buffer.from(image.content[0].data,'base64').subarray(0,8)],[137,80,78,71,13,10,26,10]);
    const decoded=await evaluate(`(async()=>{const blob=await(await fetch('data:image/png;base64,'+${JSON.stringify(image.content[0].data)})).blob();const bitmap=await createImageBitmap(blob);return {width:bitmap.width,height:bitmap.height}})()`);assert(decoded.width>0 && decoded.height>0);
    const bRead=result(await call(clientB,'live_read',{target:targetB}));assert((await call(clientB,'live_patch',{target:targetB,basis:bRead.basis,changes:[{action:'add',after:shape}]})).isError);assert.equal(result(await call(clientB,'live_read',{target:targetB})).scene.objects.length,0);
    const before=read.scene.objects[0],moved={...before,transform:[1,0,0,1,50,30]};
    await evaluate("window.w4.cli.execute('select A')");await evaluate("window.w4.cli.execute('read')");
    const local=await evaluate(`window.w4.cli.execute(${JSON.stringify('patch '+JSON.stringify([{action:'update',before,after:moved}]))})`);assert.equal(local.status,'applied');
    const stale=await call(client,'live_patch',{target,basis:read.basis,changes:[]});assert(stale.isError);assert.match(stale.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],50);
    const webRead=await evaluate(`(async()=>{const t=(await document.modelContext.getTools()).find(t=>t.name==='axiom_read');const v=await document.modelContext.executeTool(t,{});return typeof v==='string'?JSON.parse(v):v})()`);assert.equal(webRead.ok,true);assert.equal(webRead.result.scene.objects[0].transform[4],50);
    const partial=result(await call(client,'live_patch',{target,basis:read.basis,changes:[{action:'add',after:{...shape,id:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',transform:[1,0,0,1,200,30]}},{action:'add',after:{id:'cccccccccccccccccccccccccccccccc',kind:'text',transform:[1,0,0,1,20,180],content:'text',width:100,fontId:'99999999999999999999999999999999'}}]}));
    assert.equal(partial.status,'failed');assert.equal(partial.results.length,1);assert.equal(partial.remainingFrom,2);
    assert((await call(client,'live_patch',{target,basis:read.basis,changes:[]})).isError);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,2);
    await evaluate('window.w4.hold()');const writes=await evaluate('window.w4.writes');
    const changed={...read.scene.objects[0],transform:[1,0,0,1,70,30]};
    const pendingWrite=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:changed}]});
    for(let i=0;i<200&&!await evaluate('window.w4.committed');i++)await delay(25);assert(await evaluate('window.w4.committed'));
    const oldTarget=target;gateway.disconnectBrowser(browserToken);const lost=await pendingWrite;assert(lost.isError);assert.match(lost.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);
    await evaluate('window.w4.release()');
    for(let i=0;i<300;i++){const next=await evaluate('window.w4.agent.target');if(next && next.connectionId!==oldTarget.connectionId){target=next;break;}await delay(25);}
    assert.notEqual(target.connectionId,oldTarget.connectionId);assert((await call(client,'live_read',{target:oldTarget})).isError);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],70);await delay(250);assert.equal(await evaluate('window.w4.writes'),writes+1);
    await gateway.revokeClient(peerToken);await assert.rejects(()=>call(clientPeer,'live_targets'));assert.equal(result(await call(client,'live_read',{target})).scene.objects.length,2);
    await evaluate('window.w4.hold()');read=result(await call(client,'live_read',{target}));
    const revoking=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:{...read.scene.objects[0],transform:[1,0,0,1,90,30]}}]});
    for(let i=0;i<200&&!await evaluate('window.w4.committed');i++)await delay(25);assert(await evaluate('window.w4.committed'));
    gateway.revokeBrowser(browserToken);const revoked=await revoking;assert(revoked.isError);assert.match(revoked.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);await evaluate('window.w4.release()');
    assert((await call(client,'live_read',{target})).isError);assert.equal(result(await call(clientB,'live_read',{target:targetB})).scene.objects.length,0);
    console.log(JSON.stringify({browser:version.Browser,transport:httpScheme,build:await evaluate('window.w4.controller.readBuildInfo()'),wasm:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex'),verified:'read/write/screenshot, same-name isolation, denied write, stale and partial, real socket disconnect and revoke after held committed response, no replay'}));
    await evaluate('window.w4.stop()');
  } finally {
    await client?.close();await clientB?.close();await clientPeer?.close();await clientReadOnly?.close();await gateway?.close();try {await closeBrowser(browser,socket);} finally {socket?.close();await new Promise(r=>staticServer.close(r));await rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250});}
  }
});

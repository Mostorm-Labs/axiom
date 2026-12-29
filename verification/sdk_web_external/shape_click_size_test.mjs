// Run against a staged Demo made from the matching installed Web SDK:
// node verification/sdk_web_external/shape_click_size_test.mjs /absolute/path/to/demo
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {readFile, mkdtemp} from 'node:fs/promises';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';

const root=path.resolve(process.argv[2] || '');
if (!process.argv[2]) throw Error('Pass a staged Demo directory');
const html=`<!doctype html><style>body{margin:0}#mount{width:900px;height:700px}</style><div id="mount"></div>
<script type="module">import {createRuntime} from '/axiom.mjs';
window.openRuntime=async()=>window.r=await createRuntime({mount:document.querySelector('#mount'),documentId:'11111111111111111111111111111111',permission:'localSingleUser',assetBaseURL:location.href});
</script>`;
const server=createServer(async(req,res)=>{try{
  const url=new URL(req.url,'http://localhost');
  if(url.pathname==='/'){res.setHeader('Content-Type','text/html');res.end(html);return;}
  const file=path.resolve(root,'.'+url.pathname);
  if(!file.startsWith(root+path.sep)) throw Error('invalid path');
  res.setHeader('Content-Type',file.endsWith('.wasm')?'application/wasm':file.endsWith('.mjs')?'text/javascript':'application/octet-stream');
  res.end(await readFile(file));
}catch{res.writeHead(404);res.end();}});
let browser,socket;
try {
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const profile=await mkdtemp(path.join(path.dirname(root),'shape-click-chrome-profile-'));
  const started=await launchChrome(process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',profile);
  browser=started.browser;
  const tab=await fetch(`http://127.0.0.1:${started.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
  socket=new WebSocket(tab.webSocketDebuggerUrl);
  await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  let serial=0;const pending=new Map();
  socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++serial;pending.set(id,{resolve,reject});socket.send(JSON.stringify({id,method,params}));});
  const evalJS=async expression=>{const result=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(result.exceptionDetails)throw Error(JSON.stringify(result.exceptionDetails));return result.result.value;};
  const wait=async condition=>{for(let i=0;i<200;++i){if(await evalJS(condition))return;await new Promise(r=>setTimeout(r,25));}throw Error('Timed out: '+condition);};
  const mouse=async(type,x,y,buttons=0)=>send('Input.dispatchMouseEvent',{type,x,y,button:type==='mouseMoved'?'none':'left',buttons,clickCount:1});
  const draw=async(x,y,x2=x,y2=y)=>{await mouse('mouseMoved',x,y);await mouse('mousePressed',x,y,1);if(x!==x2||y!==y2)await mouse('mouseMoved',x2,y2,1);await mouse('mouseReleased',x2,y2);};
  const shape=()=>evalJS('r.readShape(r.readSelection().primary)');
  const expectSize=async(w,h)=>{await wait('r.readSelection().count===1');const s=await shape();assert.equal(s.width,w);assert.equal(s.height,h);return s;};
  await send('Page.enable');await send('Runtime.enable');
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
  await wait('typeof window.openRuntime === "function"');await evalJS('openRuntime().then(()=>true)');
  const build=await evalJS('r.readBuildInfo()');
  await evalJS("r.selectShape('rectangle')");await draw(100,100);await wait('r.readState().objects===1');
  let s=await expectSize(240,160);assert.deepEqual(s.transform.slice(4),[100,100]);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS('r.redo()');await wait('r.readState().objects===1');
  const defaultRestored=await evalJS(`r.readShape('${s.id}')`);
  assert.equal(defaultRestored.width,240);assert.equal(defaultRestored.height,160);assert.deepEqual(defaultRestored.transform,s.transform);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  for(const bad of ['{width:0,height:2}','{width:NaN,height:2}','{width:1,height:Infinity}','{width:1000001,height:2}','{width:1,height:2,extra:3}'])
    assert.equal(await evalJS(`r.setShapeClickSize(${bad}).then(()=>"unexpected",e=>e.code)`),'INVALID_ARGUMENT');
  for(const tool of ['ellipse','triangle','diamond','parallelogram']) {
    await evalJS(`r.selectShape('${tool}')`);await draw(100,100);await wait('r.readState().objects===1');await expectSize(240,160);
    await evalJS('r.undo()');await wait('r.readState().objects===0');
  }
  await evalJS('r.setShapeClickSize({width:120,height:80})');
  await evalJS("r.selectShape('rectangle')");
  await mouse('mouseMoved',100,100);await mouse('mousePressed',100,100,1);
  assert.equal(await evalJS('r.setShapeClickSize({width:300,height:200}).then(()=>"unexpected",e=>e.code)'),'BUSY');
  await mouse('mouseReleased',100,100);await wait('r.readState().objects===1');await expectSize(120,80);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS("r.selectShape('rectangle')");
  await draw(100,100);await wait('r.readState().objects===1');s=await expectSize(120,80);assert.deepEqual(s.transform.slice(4),[100,100]);
  await evalJS('r.undo()');await wait('r.readState().objects===0');await evalJS('r.redo()');await wait('r.readState().objects===1');
  const restored=await evalJS(`r.readShape('${s.id}')`);assert.equal(restored.width,120);assert.equal(restored.height,80);assert.deepEqual(restored.transform,s.transform);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  for(const tool of ['triangle','diamond','parallelogram']) {
    await evalJS(`r.selectShape('${tool}')`);await draw(100,100);await wait('r.readState().objects===1');await expectSize(120,80);
    await evalJS('r.undo()');await wait('r.readState().objects===0');
  }
  await evalJS('r.zoomAt(0,0,2)');await evalJS('r.panBy(30,20)');
  const camera=await evalJS('r.readState().camera');
  await evalJS("r.selectShape('ellipse')");await draw(250,180);await wait('r.readState().objects===1');s=await expectSize(120,80);
  assert(Math.abs(s.transform[4]-(250-camera.x)/camera.scale)<0.01);assert(Math.abs(s.transform[5]-(180-camera.y)/camera.scale)<0.01);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS("r.selectShape('rectangle')");await draw(250,180,390,260);await wait('r.readState().objects===1');await expectSize(70,40);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS("r.selectShape('sticky')");await draw(250,180);await wait('r.readState().objects===1');
  const sticky=await evalJS('r.readSelectedSticky()');assert.equal(sticky.width,200);assert.equal(sticky.height,200);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS("r.selectShape('table')");await draw(250,180);await wait('r.readState().objects===1');
  const table=await evalJS('r.table.read()');assert.equal(table.available,true);
  assert.deepEqual(table.columns.map(c=>c.size),[120,120]);assert.deepEqual(table.rows.map(row=>row.size),[48,48]);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS("r.selectShape('line')");await draw(250,180,390,260);await wait('r.readState().objects===1');
  const wire=await evalJS('r.readSimpleConnector(r.readSelection().primary)');
  assert.deepEqual(wire.end.point.map((v,i)=>v-wire.start.point[i]),[70,40]);
  await evalJS('r.close()');await evalJS('openRuntime().then(()=>true)');
  await evalJS("r.selectShape('rectangle')");await draw(100,100);await wait('r.readState().objects===1');await expectSize(240,160);
  await evalJS('r.undo()');await wait('r.readState().objects===0');
  await evalJS('r.zoomAt(0,0,2)');await evalJS('r.panBy(30,20)');
  const defaultCamera=await evalJS('r.readState().camera');
  for(const tool of ['rectangle','ellipse','triangle','diamond','parallelogram']) {
    await evalJS(`r.selectShape('${tool}')`);await draw(250,180);await wait('r.readState().objects===1');
    s=await expectSize(240,160);
    assert(Math.abs(s.transform[4]-(250-defaultCamera.x)/defaultCamera.scale)<0.01);
    assert(Math.abs(s.transform[5]-(180-defaultCamera.y)/defaultCamera.scale)<0.01);
    await evalJS('r.undo()');await wait('r.readState().objects===0');
  }
  await evalJS('r.close()');
  console.log('Build identity:',JSON.stringify({sdkVersion:build.sdkVersion,sourceRevision:build.sourceRevision,dirty:build.dirty,platform:build.platform}));
  console.log('PASS: default, validation, configured click, undo/redo, zoom/pan, drag, sticky, table, line, session isolation');
} finally {
  if(browser)await closeBrowser(browser,socket);socket?.close();await new Promise(resolve=>server.close(resolve));
}

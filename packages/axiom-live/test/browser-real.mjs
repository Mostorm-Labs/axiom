import https from 'node:https'; import fs from 'node:fs/promises'; import path from 'node:path';
import assert from 'node:assert/strict'; import {pathToFileURL} from 'node:url'; import {randomBytes} from 'node:crypto';

const required = name => {if(!process.env[name]) throw Error(`${name} is required`);return process.env[name];};
const modules=path.resolve(required('AXIOM_LIVE_TEST_MODULES'));
const {chromium}=await import(pathToFileURL(path.join(modules,'playwright-core/index.mjs')).href);
const {WebSocketServer}=await import(pathToFileURL(path.join(modules,'ws/wrapper.mjs')).href);
const root=path.resolve(required('AXIOM_WEB_DEMO_DIR')), address=required('AXIOM_LAN_ADDRESS');
const token=randomBytes(32).toString('hex');
const server=https.createServer({key:await fs.readFile(required('AXIOM_DEMO_TLS_KEY')),cert:await fs.readFile(required('AXIOM_DEMO_TLS_CERT'))},async(req,res)=>{
  try {const url=new URL(req.url,'https://localhost');
    if(url.pathname==='/controller-probe.html') {res.setHeader('Content-Type','text/html');res.end('<!doctype html><div id="mount" style="width:800px;height:600px"></div>');return;}
    const file=path.resolve(root,'.'+decodeURIComponent(url.pathname));
    if(!file.startsWith(root+path.sep))throw Error('path');
    const ext=path.extname(file); res.setHeader('Content-Type',({'.mjs':'text/javascript','.html':'text/html','.wasm':'application/wasm','.css':'text/css','.json':'application/json'})[ext]||'application/octet-stream');res.end(await fs.readFile(file));
  } catch {res.statusCode=404;res.end();}
});
await new Promise(resolve=>server.listen(0,'0.0.0.0',resolve));
const port=server.address().port, origin=`https://${address}:${port}`;
const wss=new WebSocketServer({port:0,host:'127.0.0.1'}); await new Promise(resolve=>wss.once('listening',resolve));
let peer, target, capabilities, serial=0, registers=0, closures=0; const pending=new Map();
wss.on('connection',(ws,request)=>{assert.equal(request.headers.origin,origin); peer=ws; ws.on('close',()=>closures++); ws.on('message',data=>{
  const m=JSON.parse(data);
  if(m.method==='session.register') {
    assert.equal(m.params.token,token);assert.equal(m.params.protocol,'axiom-live/1');registers++;
    capabilities=m.params.capabilities;target={sessionId:m.params.sessionId,canvasId:m.params.canvasId,connectionId:`conn-${registers}`};
    ws.send(JSON.stringify({jsonrpc:'2.0',id:m.id,result:{connectionId:target.connectionId}}));
  } else {const waiter=pending.get(m.id); if(waiter) {pending.delete(m.id);waiter(m);}}
});});
const request=(method,params={})=>new Promise((resolve,reject)=>{const id=++serial;const timer=setTimeout(()=>reject(Error('RPC timeout '+method)),20000);pending.set(id,m=>{clearTimeout(timer);resolve(m);});peer.send(JSON.stringify({jsonrpc:'2.0',id,method,params:{target,...params}}));});
const browser=await chromium.launch({executablePath:required('CHROME_EXECUTABLE'),headless:true,args:process.platform==='darwin'?['--use-mock-keychain']:[]});
const context=await browser.newContext({viewport:{width:1280,height:900}});const page=await context.newPage();let errors=[];
page.on('pageerror',e=>errors.push(e.message));
const waitUntil=async(fn,label)=>{for(let i=0;i<200;i++){if(await fn())return;await new Promise(r=>setTimeout(r,50));}throw Error('Timeout: '+label);};
const keyButton=async locator=>{await locator.focus();await page.keyboard.press('Enter');};
try {
  try {await page.goto(`${origin}/example.html`,{timeout:30000});} catch(e) {if(!e.message.includes('ERR_CERT_AUTHORITY_INVALID')) throw e;}
  const warning=await page.locator('#details-button').count();
  if(warning) {await page.locator('#details-button').click();await page.locator('#proceed-link').click();}
  await page.locator('#tools[aria-busy="false"]').waitFor({timeout:90000});
  assert.equal(await page.evaluate(()=>isSecureContext),true);assert.equal(registers,0,'no auto connect');
  console.log('READY',await page.title(),await page.locator('#status').textContent());
  await keyButton(page.locator('#board-toggle'));
  await keyButton(page.getByRole('button',{name:'Live Agent'}));
  assert.equal(await page.locator('dialog[open]').count(),1);
  await page.locator('input[name=url]').focus(); await page.keyboard.press('ControlOrMeta+A');await page.keyboard.insertText(`ws://127.0.0.1:${wss.address().port}`);
  await page.keyboard.press('Tab'); assert.equal(await page.evaluate(()=>document.activeElement.name),'token');
  await page.keyboard.insertText(token);await page.keyboard.press('Tab');
  assert.equal(await page.evaluate(()=>document.activeElement.hasAttribute('data-start')),true);
  await page.keyboard.press('Enter');await page.getByText('已连接并授权').waitFor();
  assert.equal(await page.locator('input[name=token]').inputValue(),'');
  assert.deepEqual(JSON.parse(await page.locator('[data-target]').textContent()),target);
  assert.equal(capabilities.includes('scene.patchAtomic'),process.env.AXIOM_EXPECT_ATOMIC==='1');
  const firstTarget={...target};
  console.log('AUTHORIZED');
  const initial=(await request('scene.read')).result;assert.equal(initial.scene.objects.length,0);
  const shape={id:'10000000000000000000000000000001',kind:'shape',transform:[1,0,0,1,80,80],shape:'rectangle',width:180,height:64,style:{fill:[0.9,0.95,1,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:2,opacity:1}};
  const imported=await request('scene.import',{basis:initial.basis,scene:{version:1,objects:[shape]}});assert.equal(imported.result?.status,'applied');
  const scene=(await request('scene.read')).result;assert.equal(scene.scene.objects.length,1);
  const before=scene.scene.objects[0],after={...before,transform:[1,0,0,1,before.transform[4]+20,before.transform[5]+10]};
  const patch=await request('scene.patch',{basis:scene.basis,changes:[{action:'update',before,after}]});assert.equal(patch.result?.status,'applied');
  await request('scene.read');
  const stale=await request('scene.patch',{basis:scene.basis,changes:[{action:'update',before,after}]});assert.equal(stale.error?.data?.sdkCode,'STALE');
  const blocked=await request('scene.patch',{basis:scene.basis,changes:[{action:'update',before,after}]});assert.equal(blocked.error?.code,-32006);
  const refreshed=(await request('scene.read')).result;assert.equal(refreshed.scene.objects[0].transform[4],after.transform[4]);
  const conflict=await request('scene.patch',{basis:refreshed.basis,changes:[{action:'update',before,after:{...after,transform:[1,0,0,1,150,120]}}]});assert.equal(conflict.error?.data?.sdkCode,'CONFLICT');
  const reread=(await request('scene.read')).result;assert.equal(reread.scene.objects[0].transform[4],after.transform[4]);
  const image=(await request('scene.screenshot')).result;assert.equal(image.mimeType,'image/png');assert.deepEqual([...Buffer.from(image.data,'base64').subarray(0,8)],[137,80,78,71,13,10,26,10]);assert(image.width>0&&image.height>0);
  const decoded=await page.evaluate(async data=>{const blob=await (await fetch(`data:image/png;base64,${data}`)).blob();const bitmap=await createImageBitmap(blob);return {width:bitmap.width,height:bitmap.height};},image.data);
  assert.deepEqual(decoded,{width:image.width,height:image.height});console.log('SCREENSHOT',image.width,image.height,image.generation);
  // The user draws independently after the Agent read; that basis must now reject.
  await page.keyboard.press('Escape');if(await page.locator('#new-board').isVisible()) await keyButton(page.locator('#board-toggle'));
  await page.locator('#shape-tool').click();await page.locator('#shape-options [data-tool="shape:0"]').click();
  const canvas=await page.locator('#canvas').boundingBox();await page.mouse.move(canvas.x+350,canvas.y+240);await page.mouse.down();await page.mouse.move(canvas.x+460,canvas.y+310,{steps:5});await page.mouse.up();
  await waitUntil(async()=>await page.locator('#status').getAttribute('data-objects')==='2','local user shape');
  const raced=await request('scene.patch',{basis:reread.basis,changes:[{action:'update',before:after,after:{...after,transform:[1,0,0,1,170,120]}}]});
  assert.equal(raced.error?.data?.sdkCode,'STALE');const localRead=(await request('scene.read')).result;assert.equal(localRead.scene.objects.length,2);console.log('USER_EDIT_STALE_READ',localRead.scene.objects.length);
  if(process.env.AXIOM_EXPECT_ATOMIC==='1') {
    const atomicShape={...shape,id:'10000000000000000000000000000002',transform:[1,0,0,1,260,100]};
    const added=await request('scene.patchAtomic',{basis:localRead.basis,changes:[{action:'add',after:atomicShape}]});
    assert.equal(added.result?.status,'applied');assert.ok(added.result.commit?.operationId);
    const fresh=(await request('scene.read')).result;assert.equal(fresh.scene.objects.length,3);
    const noChange=await request('scene.patchAtomic',{basis:fresh.basis,changes:[{action:'add',after:atomicShape}]});assert.equal(noChange.result?.status,'noChange');
    const latest=(await request('scene.read')).result;
    const rejected=await request('scene.patchAtomic',{basis:latest.basis,changes:[{action:'remove',before:atomicShape}]});assert.equal(rejected.error?.data?.sdkCode,'UNSUPPORTED_ATOMIC');
    const blockedAgain=await request('scene.patchAtomic',{basis:latest.basis,changes:[]});assert.equal(blockedAgain.error?.code,-32006);
    const final=(await request('scene.read')).result;assert.equal(final.scene.objects.length,3);console.log('ATOMIC applied noChange rejected reread');
  }
  // Create another board and verify the old socket closes.
  if(!await page.locator('#new-board').isVisible()) await keyButton(page.locator('#board-toggle'));await keyButton(page.locator('#new-board'));
  await page.locator('#drawing-preset-confirm').waitFor({state:'visible'});await keyButton(page.locator('#drawing-preset-confirm'));
  await waitUntil(()=>closures>=1,'switch revoked socket');
  await page.locator('iframe.axiom-demo-board-frame').waitFor({state:'visible',timeout:90000});
  const frame=page.frameLocator('iframe.axiom-demo-board-frame'); await frame.locator('#tools[aria-busy="false"]').waitFor({timeout:90000});
  assert.equal(registers,1,'new board defaults off');
  await keyButton(frame.locator('#board-toggle'));await keyButton(frame.getByRole('button',{name:'Live Agent'}));
  await frame.locator('input[name=url]').fill(`ws://127.0.0.1:${wss.address().port}`);await frame.locator('input[name=token]').fill(token);
  await keyButton(frame.locator('[data-start]'));await frame.getByText('已连接并授权').waitFor();
  assert.equal(registers,2);const newTarget=target;assert.notEqual(newTarget.canvasId,firstTarget.canvasId);
  const empty=(await request('scene.read')).result;assert.equal(empty.scene.objects.length,0);
  await keyButton(frame.locator('[data-stop]'));await waitUntil(()=>closures>=2,'explicit stop closed socket');
  assert.equal(await frame.locator('[data-state]').textContent(),'已停止');assert.equal(await frame.locator('[data-target]').textContent(),'');
  const fixture=await context.newPage();await fixture.goto(`${origin}/controller-probe.html`);
  const build=await fixture.evaluate(async({port,token})=>{
    const {createController}=await import('./axiom.mjs');const {createLiveAgent}=await import('./axiom-live.mjs');
    window.controller=await createController({mount:document.getElementById('mount'),permission:'localSingleUser'});
    window.agent=createLiveAgent({controller:window.controller,sessionId:'controller-session',canvasId:'controller-canvas'});
    window.agent.start({url:`ws://127.0.0.1:${port}`,token});return await window.controller.readBuildInfo();
  },{port:wss.address().port,token});
  await waitUntil(()=>registers===3,'public Controller registration');
  assert.equal(capabilities.includes('scene.patchAtomic'),process.env.AXIOM_EXPECT_ATOMIC==='1');
  const controllerRead=(await request('scene.read')).result;assert.equal(controllerRead.scene.objects.length,0);
  const controllerWrite=await request('scene.import',{basis:controllerRead.basis,scene:{version:1,objects:[shape]}});assert.equal(controllerWrite.result?.status,'applied');
  if(process.env.AXIOM_EXPECT_ATOMIC==='1') {
    const current=(await request('scene.read')).result;
    const atomic=await request('scene.patchAtomic',{basis:current.basis,changes:[{action:'add',after:shape}]});assert.equal(atomic.result?.status,'noChange');
  }
  const controllerImage=(await request('scene.screenshot')).result;assert.deepEqual([...Buffer.from(controllerImage.data,'base64').subarray(0,8)],[137,80,78,71,13,10,26,10]);
  await fixture.evaluate(async()=>{window.agent.stop();await window.controller.close();});await fixture.close();console.log('PUBLIC_CONTROLLER',JSON.stringify(build));
  assert.deepEqual(errors,[]);console.log('PASS HTTPS loopback, keyboard, SDK scene and board isolation');
} catch(e) {console.error('FAIL',e.stack);process.exitCode=1;} finally {for(const ws of wss.clients)ws.terminate();await browser.close();await new Promise(resolve=>wss.close(resolve));await new Promise(resolve=>server.close(resolve));}

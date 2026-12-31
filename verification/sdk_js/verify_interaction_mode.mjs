// Real public SDK, browser input, WASM and external operation replay.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';
import {stageWebConsumer} from './web_consumer_files.mjs';

const root=path.resolve(process.argv[3]);
await stageWebConsumer(path.resolve(process.argv[2]),root);
await fs.writeFile(path.join(root,'interaction-test.html'),`<!doctype html><style>body{margin:0}#board,#source{width:800px;height:600px}#source{position:absolute;left:1000px;top:0}</style><div id="board"></div><div id="source"></div><script type="module">const sdk=await import('./axiom.mjs');window.createRuntime=sdk.createRuntime;window.createController=sdk.createController;window.ready=true;</script>`);
const server=http.createServer(async(req,res)=>{try{const file=path.resolve(root,'.'+new URL(req.url,'http://localhost').pathname);if(!file.startsWith(root+path.sep))throw Error('path');res.setHeader('Cross-Origin-Opener-Policy','same-origin');res.setHeader('Cross-Origin-Embedder-Policy','require-corp');res.setHeader('Content-Type',file.endsWith('.wasm')?'application/wasm':file.endsWith('.mjs')?'text/javascript':file.endsWith('.html')?'text/html':'application/octet-stream');res.end(await fs.readFile(file));}catch{res.writeHead(404).end();}});
let browser;
try {
 await new Promise(r=>server.listen(0,'127.0.0.1',r));
 browser=await chromium.launch({executablePath:process.env.CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',headless:true,args:['--enable-unsafe-swiftshader']});
 const page=await browser.newPage({viewport:{width:800,height:600}});
 await page.goto(`http://127.0.0.1:${server.address().port}/interaction-test.html`);await page.waitForFunction(()=>window.ready);
 const initial=await page.evaluate(async()=>{
   const invalid=await createRuntime({mount:document.querySelector('#board'),interactionMode:'nope'}).then(()=>null,e=>e.code);
   window.src=await createRuntime({mount:document.querySelector('#source'),documentId:'b'.repeat(32),permission:'localSingleUser'});src.data.attach();
   window.shape=(await src.createShape({kind:'ellipse',bounds:{x:100,y:100,width:120,height:80}})).objectId;
   await src.transformObjects({objectIds:[shape],matrix:[.8660254,.5,-.5,.8660254,90,-40],generation:src.readState().generation});
   window.lowerShape=(await src.createShape({kind:'rectangle',bounds:{x:300,y:100,width:100,height:100}})).objectId;
   window.upperShape=(await src.createShape({kind:'ellipse',bounds:{x:320,y:120,width:70,height:70}})).objectId;
   window.ink=(await src.submitStroke({brush:{size:8,color:[0,0,0,1],pressureSource:1},samples:[{x:100,y:350,tMs:0},{x:200,y:350,tMs:20}]})).objectId;
   window.rotRect=(await src.createShape({kind:'rectangle',bounds:{x:100,y:220,width:80,height:40}})).objectId;
   await src.transformObjects({objectIds:[rotRect],matrix:[.70710678,.70710678,-.70710678,.70710678,210.710678,-28.700577],generation:src.readState().generation});
   window.outline=(await src.createShape({kind:'rectangle',bounds:{x:600,y:200,width:80,height:80},style:{fillEnabled:false}})).objectId;
   if(src.readShape(outline).style.fillEnabled)throw Error('outline fixture has a fill');
   const a=(await src.createShape({kind:'rectangle',bounds:{x:450,y:350,width:50,height:40}})).objectId;
   const b=(await src.createShape({kind:'rectangle',bounds:{x:530,y:350,width:50,height:40}})).objectId;
   const inner=(await src.groupObjects({objectIds:[a,b],generation:src.readState().generation})).objectId;
   const c=(await src.createShape({kind:'rectangle',bounds:{x:650,y:350,width:50,height:40}})).objectId;
   window.group=(await src.groupObjects({objectIds:[inner,c],generation:src.readState().generation})).objectId;
   window.textId=(await src.createTextObject({x:50,y:450,width:140,content:'Review text'})).objectId;
   const recoveryFrontier=[8,1,16,1,24,1],documentRevision='1';
   const snapshot=await src.captureSnapshot({generation:src.readState().generation,documentRevision,recoveryFrontier});
   window.checkpoint={bytes:snapshot.bytes,metadata:{documentRevision,recoveryFrontier,checkpointDigest:snapshot.checkpointDigest,resourceBinding:'55'}};
   window.drain=()=>{let p,c=null,out=[];while((p=src.data.readNext(c))){out.push({operationId:p.operationId,bytes:p.bytes});c=p;}if(c)src.data.release(c);return out;};
   window.seed=drain();return {invalid,shape,bottom:lowerShape,top:upperShape,ink,rotRect,outline,group,textId,seed:seed.length};
 });
 assert.equal(initial.invalid,'INVALID_ARGUMENT');assert.equal(initial.seed,14);
 const open=async (mode,restore=false)=>page.evaluate(async ({mode,restore})=>{
   if(window.r) {const latest=r.data.status().latest;if(latest)r.data.release(latest);await r.close();if(window.probe.set({id:'stale',type:'cursor',position:{x:1,y:1}}).status!=='inactive')throw Error('stale overlay');}window.ops=[];window.states=[];
   const opts={mount:document.querySelector('#board'),documentId:'b'.repeat(32),permission:'localSingleUser',onOperation:b=>ops.push([...b])};
   if(mode!==null)opts.interactionMode=mode;
   if(restore)opts.restore=checkpoint;
   window.r=await createRuntime(opts);r.data.attach();r.subscribeState(s=>states.push(s));
   if(!restore){const applied=await r.applyReplayOperations(seed);if(applied.some(x=>!x.ok))throw Error(JSON.stringify(applied));}
   if(mode!=='view')await r.selectTool('select');
   const before=r.readState();window.probe=r.overlays.createLayer();
   for(const mark of [{id:'range',type:'bounds',color:'#ee1122',bounds:{left:20,top:20,right:70,bottom:70}},{id:'cursor',type:'cursor',color:'#ee1122',position:{x:158,y:161},label:'cursor'},{id:'object',type:'highlight',ids:[shape],color:'#ee1122',label:'object'}])
     if(probe.set(mark).status!=='accepted')throw Error(`overlay ${mode} ${mark.type}`);
   const after=r.readState();if(after.generation!==before.generation||after.selectionRevision!==before.selectionRevision||ops.length)throw Error('overlay changed document or selection');
   const g=r.canvas.getContext('webgl2');let visible=false;
   for(let i=0;i<100&&!visible;i++){await new Promise(requestAnimationFrame);const d=devicePixelRatio||1,p=new Uint8Array(4);g.readPixels(Math.round(20*d),r.canvas.height-Math.round(40*d),1,1,g.RGBA,g.UNSIGNED_BYTE,p);visible=p[0]>150&&p[1]<100&&p[2]<100;}
   if(!visible)throw Error(`overlay pixels ${mode}`);
   if(probe.remove('range').status!=='accepted')throw Error(`overlay remove ${mode}`);
   let removed=false;for(let i=0;i<100&&!removed;i++){await new Promise(requestAnimationFrame);const d=devicePixelRatio||1,p=new Uint8Array(4);g.readPixels(Math.round(20*d),r.canvas.height-Math.round(40*d),1,1,g.RGBA,g.UNSIGNED_BYTE,p);removed=!(p[0]>150&&p[1]<100&&p[2]<100);}
   if(!removed)throw Error(`overlay removal pixels ${mode}`);
   if(probe.set({id:'range',type:'bounds',color:'#ee1122',bounds:{left:20,top:20,right:70,bottom:70}}).status!=='accepted')throw Error(`overlay restore ${mode}`);
   return after;
 },{mode,restore});
 const edit=await open(null);assert.equal(edit.interactionMode,'edit');
 const points=[[158,161],[350,155],[324,124],[302,102],[150,350],[470,370],[140,240],[102,202],[640,240]];
 const capturePoints=async()=>{const result=[];for(const [x,y] of points){await page.mouse.click(20,20);await page.waitForFunction(()=>r.readSelection().count===0);await page.mouse.click(x,y);await page.waitForTimeout(80);result.push(await page.evaluate(()=>{const s=r.readSelection();return {roots:s.roots,bounds:s.bounds};}));}return result;};
 const captureRegion=async()=>{await page.evaluate(()=>r.setSelectionMode('rectangle'));await page.mouse.move(80,80);await page.mouse.down();await page.mouse.move(410,230,{steps:8});await page.mouse.up();await page.waitForTimeout(100);const value=await page.evaluate(()=>{const s=r.readSelection();return {roots:s.roots,bounds:s.bounds};});await page.evaluate(()=>r.setSelectionMode('point'));return value;};
 const editHits=await capturePoints();
 assert.deepEqual(editHits.map(x=>x.roots),[[initial.shape],[initial.top],[initial.bottom],[initial.bottom],[initial.ink],[initial.group],[initial.rotRect],[],[initial.outline]]);
 const editRegion=await captureRegion();
 await page.mouse.click(158,161);await page.waitForFunction(()=>r.readSelection().roots.length===1&&r.readSelection().roots[0]===shape);
 await page.evaluate(()=>r.multi.setPermission('contextUnavailable'));
 const editBefore=await page.evaluate(()=>({shape:r.readShape(shape),generation:r.readState().generation}));
 await page.mouse.move(158,161);await page.mouse.down();await page.mouse.move(190,190,{steps:8});await page.mouse.up();
 await page.waitForFunction(()=>{const s=r.readState();return !s.activeContacts&&!s.pending?.intents.length&&s.generation===s.lastCommit.presentedGeneration;});
 const editAfter=await page.evaluate(()=>({shape:r.readShape(shape),generation:r.readState().generation}));
 assert.notDeepEqual(editAfter.shape.transform,editBefore.shape.transform);assert.notEqual(editAfter.generation,editBefore.generation);
 await page.evaluate(async()=>{await r.multi.setPermission('localSingleUser');await r.undo();});assert.deepEqual((await page.evaluate(()=>r.readShape(shape))).transform,editBefore.shape.transform);
 await open('inspect',true);const inspectHits=await capturePoints();assert.deepEqual(inspectHits,editHits);assert.deepEqual(await captureRegion(),editRegion);
 await page.evaluate(async()=>{await src.orderObjects({objectIds:[lowerShape],placement:'front',generation:src.readState().generation});await r.applyRemoteOperations(drain());});
 await page.mouse.click(20,20);await page.waitForFunction(()=>r.readSelection().count===0);await page.mouse.click(350,155);await page.waitForFunction(()=>r.readSelection().roots[0]===lowerShape);
 await page.evaluate(async()=>{await src.orderObjects({objectIds:[lowerShape],placement:'back',generation:src.readState().generation});await r.applyRemoteOperations(drain());});
 await page.mouse.click(158,161);await page.waitForFunction(()=>r.readSelection().roots[0]===shape);
 const editSelection=editHits[0];
 const inspected=await page.evaluate(()=>({selection:r.readSelection(),shape:r.readShape(shape),state:r.readState()}));
 assert.deepEqual(inspected.selection.roots,editSelection.roots);assert.deepEqual(inspected.selection.bounds,editSelection.bounds);
 assert.equal(inspected.state.canUndo,false);assert.equal(inspected.state.canRedo,false);
 await page.mouse.move(158,161);await page.mouse.down();await page.mouse.move(215,205,{steps:8});await page.mouse.up();
 await page.keyboard.press('Delete');await page.mouse.dblclick(158,161);await page.waitForTimeout(150);
 const textBefore=await page.evaluate(()=>r.readTextObject(textId).content);
 await page.mouse.click(60,458);await page.waitForFunction(()=>r.readSelection().roots[0]===textId);await page.mouse.dblclick(60,458);
 await page.evaluate(()=>{const ime=document.querySelector('#board textarea');ime.dispatchEvent(new CompositionEvent('compositionstart',{data:''}));ime.dispatchEvent(new CompositionEvent('compositionupdate',{data:'测试'}));ime.dispatchEvent(new CompositionEvent('compositionend',{data:'测试'}));ime.dispatchEvent(new InputEvent('beforeinput',{inputType:'insertText',data:'x',cancelable:true}));});
 assert.equal(await page.evaluate(()=>r.readTextObject(textId).content),textBefore);assert.equal(await page.evaluate(()=>r.readState().text.phase),0);
 await page.mouse.click(158,161);await page.waitForFunction(()=>r.readSelection().roots[0]===shape);
 const denied=await page.evaluate(async()=>{
   const reject=p=>p.then(()=>null,e=>e.code);const s=r.readState();
   const copied=r.copySelection();
   const codes=await Promise.all([
     reject(r.undo()),reject(r.redo()),reject(r.deleteObjects({objectIds:[shape],generation:s.generation})),
     reject(r.transformObjects({objectIds:[shape],matrix:[1,0,0,1,5,0],generation:s.generation})),
     reject(r.createShape({kind:'rectangle',bounds:{x:1,y:1,width:5,height:5}})),
     reject(r.pasteObjects(copied.bytes)),reject(r.cutSelection(copied.stamp)),reject(r.text.edit(shape)),
     reject(r.groupObjects({objectIds:[lowerShape,upperShape],generation:s.generation})),
     reject(r.styleObjects({objectIds:[shape],generation:s.generation,patch:{opacity:.5}})),
     reject(r.submitStroke({brush:{size:4,color:[0,0,0,1]},samples:[{x:10,y:10,tMs:0},{x:20,y:20,tMs:10}]})),
     reject(r.importImage(new Uint8Array([1,2,3]),'image/png')),
     reject(r.createVectorPath({commands:[{op:'move',point:[0,0]},{op:'line',point:[10,10]}]})),
     reject(r.updateTextObject({objectId:shape,content:'blocked',generation:s.generation})),
     reject(r.clearInk()),reject(r.text.replace('blocked'))
   ]);await r.multi.setPermission('contextUnavailable');await r.multi.setPermission('localSingleUser');
   codes.push(await reject(r.deleteObjects({objectIds:[shape],generation:s.generation})));
   return {codes,state:r.readState(),shape:r.readShape(shape),ops:ops.length};
 });
 assert.deepEqual(denied.codes,Array(17).fill('PERMISSION_DENIED'));assert.equal(denied.state.generation,inspected.state.generation);assert.deepEqual(denied.shape,inspected.shape);assert.equal(denied.ops,0);
 const cameraBeforeEscape=await page.evaluate(()=>r.readState().camera);await page.keyboard.press('Escape');await page.waitForFunction(()=>r.readSelection().count===0);assert.deepEqual(await page.evaluate(()=>r.readState().camera),cameraBeforeEscape);
 await page.mouse.click(158,161);await page.waitForFunction(()=>r.readSelection().roots[0]===shape);
 const moved=await page.evaluate(async()=>{await r.dispatchEvents();const count=states.length,before=r.readSelection().bounds;await src.transformObjects({objectIds:[shape],matrix:[1,0,0,1,25,0],generation:src.readState().generation});const results=await r.applyRemoteOperations(drain());await r.dispatchEvents();return {before,after:r.readSelection().bounds,roots:r.readSelection().roots,results,ops:ops.length,notified:states.length>count};});
 assert.ok(moved.results.every(x=>x.ok));assert.deepEqual(moved.roots,[initial.shape]);assert.ok(Math.abs(moved.after[0]-moved.before[0]-25)<.01);assert.equal(moved.ops,0);assert.equal(moved.notified,true);
 await page.keyboard.down('Shift');await page.mouse.click(302,102);await page.keyboard.up('Shift');
 await page.waitForFunction(()=>r.readSelection().count===2);
 const removed=await page.evaluate(async()=>{await r.dispatchEvents();const count=states.length;await src.deleteObjects({objectIds:[shape],generation:src.readState().generation});const results=await r.applyRemoteOperations(drain());await r.dispatchEvents();return {results,selection:r.readSelection(),ops:ops.length,notified:states.length>count};});
 assert.ok(removed.results.every(x=>x.ok));assert.deepEqual(removed.selection.roots,[initial.bottom]);assert.equal(removed.ops,0);assert.equal(removed.notified,true);
 const finalDelete=await page.evaluate(async()=>{await src.deleteObjects({objectIds:[lowerShape],generation:src.readState().generation});await r.applyRemoteOperations(drain());return r.readSelection().count;});assert.equal(finalDelete,0);
 const view=await open('view');assert.equal(view.interactionMode,'view');assert.equal(view.tool,3);
 const viewDenied=await page.evaluate(async()=>Promise.all([r.selectSection(shape).then(()=>null,e=>e.code),r.setSelectionMode('rectangle').then(()=>null,e=>e.code)]));
 assert.deepEqual(viewDenied,['PERMISSION_DENIED','PERMISSION_DENIED']);
 await page.mouse.click(158,161);await page.mouse.move(158,161);await page.mouse.down();await page.mouse.move(200,180,{steps:5});await page.mouse.up();
 assert.equal(await page.evaluate(()=>r.readSelection().count),0);
 const cdp=await page.context().newCDPSession(page);
 await cdp.send('Emulation.setTouchEmulationEnabled',{enabled:true,maxTouchPoints:5});
 const pt=(id,x,y)=>({id,x,y,radiusX:1,radiusY:1,force:.5});
 const touch=async(type,...touchPoints)=>{await cdp.send('Input.dispatchTouchEvent',{type,touchPoints});await page.waitForTimeout(60);};
 for(const mode of ['view','inspect']){
   await open(mode);await page.evaluate(()=>r.selectTool('hand'));
   const before=await page.evaluate(()=>r.readState());
   await touch('touchStart',pt(1,150,160));await touch('touchMove',pt(1,180,180));await touch('touchEnd');
   const panned=await page.evaluate(()=>r.readState());assert.ok(Math.abs(panned.camera.x-before.camera.x)>10,`${mode} single finger`);
   await touch('touchStart',pt(1,100,300),pt(2,200,300));await touch('touchMove',pt(1,70,300),pt(2,230,300));await touch('touchEnd');
   const zoomed=await page.evaluate(()=>r.readState());assert.ok(zoomed.camera.scale>panned.camera.scale,`${mode} pinch`);
   await page.mouse.move(250,250);await page.mouse.wheel(0,60);await page.waitForTimeout(100);
   const after=await page.evaluate(()=>({state:r.readState(),ops:ops.length}));
   assert.notEqual(after.state.camera.y,zoomed.camera.y,`${mode} wheel`);assert.equal(after.state.generation,before.generation);assert.equal(after.ops,0);
 }
 const controller=await page.evaluate(async()=>{await r.close();const latest=src.data.status().latest;if(latest)src.data.release(latest);await src.close();const c=await createController({mount:document.querySelector('#board'),interactionMode:'inspect'});try{return (await c.readState()).interactionMode;}finally{await c.close();}});
 assert.equal(controller,'inspect');
 console.log('interaction mode Web/WASM regression passed');
} finally {await browser?.close();await new Promise(r=>server.close(r));}

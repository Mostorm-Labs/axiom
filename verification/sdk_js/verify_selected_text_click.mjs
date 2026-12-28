// Root public SDK in a temporary external consumer; all editing entry uses
// real Chrome pointer/keyboard facts. No private Runtime or bridge imports.
import {stageWebConsumer} from './web_consumer_files.mjs';
import {chromium} from '../node_modules/playwright/index.mjs';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import http from 'node:http';
const sdkRoot=path.resolve(process.argv[2]),output=path.resolve(process.argv[3]);
const root=await fs.mkdtemp(path.join(os.tmpdir(),'axiom-text-click-'));
const html=`<!doctype html><style>body{margin:0}#board{position:fixed;inset:0}</style><div id="board"></div><script type="module">import{createRuntime}from'./axiom.mjs';window.createRuntime=createRuntime;window.packets=[];window.sdk=await createRuntime({mount:document.getElementById('board'),documentId:'ba730000000000000000000000000001',permission:'localSingleUser',onOperation:b=>packets.push([...b])});</script>`;
const result={checks:{},observations:{},errors:[]};let server,browser;
try {
 await stageWebConsumer(sdkRoot,root);await fs.writeFile(path.join(root,'index.html'),html);const demo=await fs.readFile(path.join(root,'example.html'),'utf8');await fs.writeFile(path.join(root,'example.html'),demo.replace('sdk = await openDemoRuntime(','sdk = window.sdk = await openDemoRuntime('));await fs.mkdir(path.dirname(output),{recursive:true});
 server=http.createServer(async(req,res)=>{try{const p=path.resolve(root,'.'+new URL(req.url,'http://local').pathname.replace(/\/$/,'/index.html'));if(!p.startsWith(root+path.sep))throw Error('path');res.setHeader('Content-Type',p.endsWith('.mjs')?'text/javascript':p.endsWith('.wasm')?'application/wasm':p.endsWith('.html')?'text/html':'application/octet-stream');res.end(await fs.readFile(p));}catch{res.statusCode=404;res.end();}});await new Promise(r=>server.listen(0,'127.0.0.1',r));
 browser=await chromium.launch({executablePath:process.argv[4]??'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',headless:true});const page=await browser.newPage({viewport:{width:1000,height:750},deviceScaleFactor:2});page.on('pageerror',e=>result.errors.push(String(e)));
 const pause=()=>page.waitForTimeout(120);
 const open=async(name='/')=>{await page.goto('http://127.0.0.1:'+server.address().port+name);await page.waitForFunction(()=>window.sdk);await pause();};
 const read=()=>page.evaluate(()=>({state:sdk.readState(),text:sdk.text.read(),selection:sdk.readSelection(),table:sdk.table.read(),operations:window.packets?.length??null}));
 const drag=async(x,y,right,bottom)=>{await page.mouse.move(x,y);await page.mouse.down();await page.mouse.move(right,bottom,{steps:8});await page.mouse.up();await pause();};
 const shape=async(name='rectangle')=>{await page.evaluate(n=>sdk.selectShape(n),name);await drag(200,200,440,360);};
 for(const name of ['rectangle','ellipse','triangle']) {
  await open();await shape(name);const before=await read();const x=320,y=name==='triangle'?310:280;
  // Deliberately exceed any double-click interval.
  await page.waitForTimeout(550);await page.mouse.move(x,y);await page.mouse.down();let a=await read();result.checks[name+'DownPreservesDragOpportunity']=a.text.phase===0;await page.mouse.up();await pause();a=await read();
  result.checks[name+'SingleClickEntersEmptyLabel']=a.text.phase===1&&a.text.token.object===before.state.primary;
  result.checks[name+'EntryDoesNotPublish']=a.operations===before.operations&&a.state.generation===before.state.generation;
  if(a.text.phase!==1)continue;
  await page.keyboard.insertText('Hello label');await page.keyboard.press('Control+Enter');await pause();const saved=await read();await page.mouse.click(x,y);await pause();a=await read();result.checks[name+'ExistingLabelReopens']=a.text.phase===1&&String.fromCharCode(...a.text.projection)==='Hello label'&&a.text.token.object===saved.state.primary;
  const session=a.text.token.session;await page.mouse.dblclick(x,y);await pause();a=await read();result.checks[name+'DoubleClickKeepsSession']=a.text.phase===1&&a.text.token.session===session;
 }
 for(const name of ['rectangle','ellipse','triangle']) {await open();await page.evaluate(()=>sdk.setAppearance({selected:false,fillEnabled:false}));await shape(name);await page.mouse.click(320,name==='triangle'?310:280);await pause();result.checks[name+'OutlineOnlyBodyClickEdits']=(await read()).text.phase===1;}
 await open();await shape();await page.mouse.click(700,500);await pause();await page.mouse.click(320,280);await pause();let a=await read();result.checks.firstClickOnlySelects=a.text.phase===0&&a.selection.count===1;await page.waitForTimeout(550);await page.mouse.click(320,280);await pause();result.checks.secondClickNeedsNoDoubleClickTiming=(await read()).text.phase===1;
 // Read an empty span on the right side of the text box, away from all glyphs.
 // An editing outline is dashed, a selected outline is solid, idle text has neither.
 const textEdges=async()=>{
   const clip={x:380,y:180,width:100,height:64};
   const png=await page.screenshot({clip});
   return page.evaluate(async({data,clip})=>{
     const img=new Image();img.src='data:image/png;base64,'+data;await img.decode();
     const ctx=document.createElement('canvas').getContext('2d');
     const w=ctx.canvas.width=img.width,h=ctx.canvas.height=img.height;
     ctx.drawImage(img,0,0);
     const pixels=ctx.getImageData(0,0,w,h).data;
     const rows=[];
     for(let y=0;y<h;y++){
       let count=0;
       for(let x=0;x<w;x++){
         const i=4*(y*w+x);
         if(Math.abs(pixels[i]-pixels[0])>8||Math.abs(pixels[i+1]-pixels[1])>8)count++;
       }
       if(count>w/4)rows.push({y:clip.y+(y+.5)*clip.height/h,coverage:count/w});
     }
     return rows;
   },{data:png.toString('base64'),clip});
 };
 const centered=async()=>{
   const rows=await textEdges(),q=(await read()).text.geometry.caret;
   return rows.length>=2&&rows.every(row=>row.coverage<.9)&&
     Math.abs((rows[0].y+rows.at(-1).y-q[1]-q[5])/2)<1;
 };
 await open();await page.evaluate(()=>sdk.selectTool('text'));await page.mouse.click(200,200);await pause();
 result.checks.emptyCaretCenteredInsideDashedOutline=await centered();
 await page.keyboard.insertText('232323232');await pause();
 result.checks.typedCaretCenteredInsideDashedOutline=await centered();
 await page.keyboard.press('Control+Enter');await pause();
 result.checks.selectedTextHasOutline=(await textEdges()).some(row=>row.coverage>.9);
 await page.mouse.click(700,500);await pause();
 result.checks.idleTextHasNoOutline=(await read()).selection.count===0&&(await textEdges()).length===0;
 await open();await page.evaluate(()=>sdk.selectTool('text'));await page.mouse.click(200,200);await pause();await page.keyboard.insertText('Editable text');await page.keyboard.press('Control+Enter');await pause();const rich=await read();result.observations.richTextFixture=rich;await page.mouse.click(220,215);await pause();a=await read();result.observations.richTextClick=a;result.checks.richTextSingleClickEdits=a.text.phase===1&&a.text.token.object===rich.state.primary;result.checks.richTextClickPositionsCaret=a.text.selection[0]<13;
 await open();await page.evaluate(()=>sdk.selectShape('sticky'));await drag(200,200,400,400);await page.keyboard.press('Control+Enter');await pause();const sticky=await read();result.observations.stickyFixture=sticky;await page.mouse.click(240,240);await pause();a=await read();result.observations.stickyClick=a;result.checks.emptyStickySingleClickEdits=a.text.phase===1&&a.state.objects===1&&a.operations===sticky.operations;
 if(a.text.phase===1){await page.keyboard.insertText('Sticky label');await page.keyboard.press('Control+Enter');await pause();const child=await read();result.observations.stickyChildFixture=child;await page.mouse.click(222,222);await pause();a=await read();result.observations.stickyChildClick=a;result.checks.stickyExistingChildUsesOneRoot=a.text.phase===1&&a.state.primary===child.state.primary&&a.state.objects===2&&String.fromCharCode(...a.text.projection)==='Sticky label';result.checks.stickyEntryPreservesPoseAndHistory=a.operations===child.operations&&a.state.generation===child.state.generation&&JSON.stringify(a.selection.transform)===JSON.stringify(child.selection.transform);}
 await open();await page.evaluate(async()=>{await sdk.table.create({x:200,y:200});await sdk.text.finish();});await pause();const table=await read();await page.mouse.click(370,275);await pause();a=await read();result.checks.differentTableCellClickSelectsOnly=a.text.phase===0&&a.state.table.rowId===table.table.rows[1].id&&a.state.table.columnId===table.table.columns[1].id;await page.mouse.click(370,275);await pause();a=await read();result.checks.selectedTableCellClickEdits=a.text.phase===1&&a.text.token.row===table.table.rows[1].id&&a.text.token.column===table.table.columns[1].id;
 if(a.text.phase===1){await page.keyboard.insertText('Cell two');await page.mouse.click(250,220);await pause();a=await read();result.checks.editingTableClickSelectsAnotherCellWithoutEditing=a.text.phase===0&&a.state.table.rowId===table.table.rows[0].id&&a.state.table.columnId===table.table.columns[0].id;const selectedCell=a;await page.mouse.click(250,220);await pause();a=await read();result.checks.nextClickEntersSelectedTableCell=a.text.phase===1&&a.text.token.row===table.table.rows[0].id&&a.operations===selectedCell.operations;}
 await open();await shape();const jitter=await read();await drag(300,270,302,271);a=await read();result.checks.smallClickJitterEntersWithoutTransform=a.text.phase===1&&a.operations===jitter.operations&&a.state.generation===jitter.state.generation;
 await open();await shape();const pose=await read();await drag(300,270,350,310);a=await read();result.checks.selectedShapeDragDoesNotEdit=a.text.phase===0&&a.selection.transform[4]!==pose.selection.transform[4];
 await open();await shape();await page.mouse.move(300,270);await page.mouse.down();await page.mouse.move(340,300,{steps:4});await page.mouse.move(300,270,{steps:4});await page.mouse.up();await pause();result.checks.dragOutAndBackDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();await page.mouse.move(300,270);await page.mouse.down();await page.evaluate(()=>sdk.canvas.dispatchEvent(new PointerEvent('pointercancel',{pointerId:1,pointerType:'mouse',bubbles:true})));await page.mouse.up();await pause();result.checks.cancelDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();await page.evaluate(()=>sdk.lockSelection(true));await page.mouse.click(300,270);await pause();result.checks.lockedObjectDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();const s=await read();const b=s.selection.bounds;await drag(b[2],b[3],b[2]+40,b[3]+30);result.checks.resizeHandleDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();await page.keyboard.down('Shift');await page.mouse.click(300,270);await page.keyboard.up('Shift');await pause();result.checks.shiftClickDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();await page.evaluate(()=>sdk.selectShape('rectangle'));await drag(560,200,800,360);await page.keyboard.down('Shift');await page.mouse.click(300,270);await page.keyboard.up('Shift');await pause();a=await read();result.checks.multiSelectionDoesNotEdit=a.selection.count===2&&a.text.phase===0;await page.mouse.click(300,270);await pause();a=await read();result.checks.multiClickCollapsesSelectionBeforeEditing=a.selection.count===1&&a.text.phase===0;
 await open();await shape();await page.evaluate(()=>sdk.setSelectionMode('lasso'));await page.mouse.click(300,270);await pause();result.checks.lassoDoesNotEdit=(await read()).text.phase===0;
 await open();await shape();const touch=await page.context().newCDPSession(page);await touch.send('Emulation.setTouchEmulationEnabled',{enabled:true,maxTouchPoints:5});await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{id:11,x:300,y:270}]});await touch.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{id:11,x:300,y:270},{id:12,x:370,y:270}]});await touch.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});await pause();result.checks.twoFingerNavigationDoesNotEdit=(await read()).text.phase===0;await touch.detach();
 // The first finger is over a different selectable root. A navigation
 // chord must not publish that temporary hit, even between the two Downs.
 for (const zoom of [false,true]) {
  await open();await shape();await page.evaluate(()=>sdk.selectShape('rectangle'));await drag(560,200,800,360);
  const initial=await read(),session=await page.context().newCDPSession(page);
  await session.send('Emulation.setTouchEmulationEnabled',{enabled:true,maxTouchPoints:5});
  const send=(type,...touchPoints)=>session.send('Input.dispatchTouchEvent',{type,touchPoints});
  const left={id:41,x:300,y:270},right={id:42,x:530,y:270};
  await send('touchStart',left);
  const pending=await read();
  await send('touchStart',left,right);
  await send('touchMove',{...left,x:245},{...right,x:zoom?585:475});
  await send('touchEnd');await pause();
  const last=await read();
  result.checks[zoom?'pinchPreservesPointSelection':'panPreservesPointSelection']=
    initial.selection.count===1 && initial.selection.bounds[0]>500 &&
    [pending,last].every(r=>r.selection.primary===initial.selection.primary &&
      r.selection.selectionRevision===initial.selection.selectionRevision &&
      r.state.generation===initial.state.generation && r.text.phase===0) &&
    (zoom?last.state.camera.scale>initial.state.camera.scale:last.state.camera.x<initial.state.camera.x);
  await session.detach();
 }
 await open();await shape();await page.mouse.move(300,270);await page.mouse.down();await page.evaluate(()=>sdk.panBy(30,0));await page.mouse.up();await pause();result.checks.cameraChangeInvalidatesClick=(await read()).text.phase===0;
 await open();await shape();const finger=await page.context().newCDPSession(page);await finger.send('Emulation.setTouchEmulationEnabled',{enabled:true,maxTouchPoints:5});await finger.send('Input.dispatchTouchEvent',{type:'touchStart',touchPoints:[{id:31,x:300,y:270}]});await finger.send('Input.dispatchTouchEvent',{type:'touchEnd',touchPoints:[]});await pause();result.checks.singleFingerTapEntersEditor=(await read()).text.phase===1;await finger.detach();
 await open();await shape();await page.mouse.move(300,270);await page.mouse.down();await page.evaluate(async()=>{const mount=document.createElement('div');mount.style.cssText='position:absolute;left:1100px;width:100px;height:100px';document.body.append(mount);const ops=[];const remote=await createRuntime({mount,documentId:sdk.readState().documentId,builtinFonts:false,permission:'localSingleUser',onOperation:b=>ops.push([...b])});await remote.createSticky({size:40,x:800,y:500});await sdk.applyRemoteOperation(new Uint8Array(ops[0]));await remote.close();mount.remove();});await page.mouse.up();await pause();result.checks.semanticChangeInvalidatesClick=(await read()).text.phase===0;
 await open();await shape();await page.evaluate(()=>sdk.selectShape('rectangle'));await drag(560,200,800,360);await page.keyboard.down('Shift');await page.mouse.click(300,270);await page.keyboard.up('Shift');await page.evaluate(()=>sdk.group());await pause();const group=await read();await page.mouse.click(300,270);await pause();result.checks.groupSingleClickDoesNotEdit=(await read()).text.phase===0;await page.mouse.dblclick(300,270);await pause();a=await read();result.checks.doubleClickStillEntersGroup=a.selection.groupScope===group.state.primary&&a.text.phase===0;await page.mouse.click(300,270);await pause();a=await read();result.checks.scopedChildSingleClickEdits=a.text.phase===1&&a.selection.groupScope===group.state.primary;
 await open();await page.evaluate(async()=>{await sdk.table.create({x:200,y:200});await sdk.text.finish();});await page.mouse.click(320,225);await pause();result.checks.tableGridResizeRetainsPriority=(await read()).text.phase===0;
 await page.setViewportSize({width:1280,height:850});
 await open('/example.html');await page.locator('#tools[aria-busy="false"]').waitFor();await page.locator('#shape-tool').click();await drag(200,300,440,460);const demoShape=await read();await page.mouse.click(320,380);await pause();a=await read();result.checks.demoSelectedShapeClickOpensEditor=a.text.phase===1&&a.text.token.object===demoShape.state.primary;await page.keyboard.insertText('Single click');await page.keyboard.press('Control+Enter');await pause();a=await read();result.checks.demoNativeTextInputAndFinish=a.text.phase===0&&String.fromCharCode(...a.text.projection)==='Single click'&&a.state.selected.length===1;await page.screenshot({path:output.replace(/\.json$/,'-demo.png')});
 result.status=result.errors.length===0&&Object.values(result.checks).every(Boolean)?'PASS':'FAIL';if(result.status!=='PASS')process.exitCode=1;
}catch(e){result.status='ERROR';result.error=String(e.stack??e);process.exitCode=1;}finally{if(browser)await browser.close();if(server)await new Promise(r=>server.close(r));await fs.rm(root,{recursive:true,force:true});await fs.writeFile(output,JSON.stringify(result,null,2));console.log(JSON.stringify(result));}

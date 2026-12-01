import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {parseArgs} from 'node:util';
import {gunzipSync} from 'node:zlib';

const {values} = parseArgs({options: {
  url: {type:'string'},
  revision: {type:'string'},
  output: {type:'string'},
  counts: {type:'string', default:'0,1000'},
  brushes: {type:'string', default:'round,chalk,crayon'},
  gestures: {type:'string', default:'zoomIn,zoomOut,panX,panY,drag'},
  repeats: {type:'string', default:'1'},
  dpr: {type:'string', default:'2'},
  settle: {type:'string', default:'1200'},
  layout: {type:'string', default:'dense'},
  fixtureRoot: {type:'string'},
  fixture: {type:'string'},
  transition: {type:'string', default:'immediate'},
  append: {type:'boolean', default:false},
}});
assert(values.url && values.revision && values.output, 'Specify --url, --revision and --output');
const brushes = {round:['round-handdrawn',4,1], chalk:['chalk-compact-v1',3,3], crayon:['crayon-wax-v1',3,4]};
const list = key => values[key].split(',');
const counts = list('counts').map(Number);
const dpr = Number(values.dpr), repeats = Number(values.repeats), settle = Number(values.settle);
assert(['immediate','settled'].includes(values.transition));
assert(['dense','mixed'].includes(values.layout));
assert(counts.every(n=>Number.isSafeInteger(n) && (values.layout==='mixed' ? n>0 : [0,1000,10000].includes(n))));
if(values.fixture) assert(counts.length===1 && counts[0]>0 && !values.fixtureRoot,
  '--fixture requires a single nonempty board count and an unambiguous fixture directory');
assert(list('brushes').every(key=>Object.hasOwn(brushes,key)));
assert(list('gestures').every(key=>['zoomIn','zoomOut','panX','panY','drag','pinchIn','pinchOut'].includes(key)));
assert(Number.isInteger(repeats) && repeats>0 && Number.isFinite(dpr) && dpr>0 && Number.isFinite(settle) && settle>=0);
const {chromium} = await import(process.env.PLAYWRIGHT_ENTRY ? pathToFileURL(path.resolve(process.env.PLAYWRIGHT_ENTRY)) : 'playwright');
const browser = await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE,headless:true,
  args:['--no-proxy-server',...(process.platform==='darwin'?['--use-angle=metal']:[])]});
const width=960, height=640;
const defaultReport = {suite:'ink-navigation-v1',revision:values.revision,browser:browser.version(),width,height,rows:[]};
const report = values.append ? JSON.parse(await fs.readFile(values.output)) : defaultReport;
for(const key of ['suite','revision','browser','width','height']) assert.equal(report[key],defaultReport[key]);
const fixtures = new Map();
const baseURL = new URL(values.url);
if(!baseURL.pathname.endsWith('/'))baseURL.pathname+='/';
const root = values.fixtureRoot || fileURLToPath(new URL(
  values.layout === 'mixed' ? './fixtures/' : '../g5-complex-scale/matrix/', import.meta.url));

async function fixture(n) {
  if (!n) return null;
  if (!fixtures.has(n)) {
    const folder=values.fixture ?? path.join(root, values.layout==='mixed'?'mixed-'+n:'objects-'+n+'-dense');
    const meta=JSON.parse(await fs.readFile(path.join(folder,'fixture.json')));
    assert.equal(meta.objects,n,'requested count differs from fixture metadata');
    const bytes=gunzipSync(await fs.readFile(path.join(folder,'fixture.axsnap.gz')));
    assert.equal(createHash('sha256').update(bytes).digest('hex'),meta.snapshot_sha256);
    fixtures.set(n,{meta,bytes,folder});
  }
  return fixtures.get(n);
}

async function markerCenters(images) {
    const canvas=document.createElement('canvas'), c=canvas.getContext('2d',{willReadFrequently:true});
    const points=[];
    for(const encoded of images){
      const data=Uint8Array.from(atob(encoded),ch=>ch.charCodeAt(0));
      const bitmap=await createImageBitmap(new Blob([data],{type:'image/png'}));
      canvas.width=bitmap.width;canvas.height=bitmap.height;c.drawImage(bitmap,0,0);bitmap.close();
      const pixels=c.getImageData(0,0,canvas.width,canvas.height).data;
      let count=0,x=0,y=0;
      for(let i=0;i<pixels.length;i+=4){
        if(pixels[i]<180 || pixels[i+1]>80 || pixels[i+2]<180)continue;
        count++;x+=(i/4)%canvas.width;y+=Math.floor(i/4/canvas.width);
      }
      points.push(count>=8?[x/count,y/count]:null);
    }
    return {points,w:canvas.width,h:canvas.height};
}

async function exercise(ctx, n, brush, gesture) {
  const page=await ctx.newPage(), cdp=await ctx.newCDPSession(page), errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const source=await fixture(n);
  await page.route('**/ink-workflow.html',route=>route.fulfill({contentType:'text/html',
    body:'<style>*{margin:0}main{position:absolute;inset:0}</style><main></main>'}));
  if(source) {
    await page.route('**/ink-fixture.axsnap',route=>route.fulfill({body:source.bytes}));
    for(const resource of source.meta.resources??[]) {
      const data = await fs.readFile(path.join(source.folder,resource.file));
      assert.equal(createHash('sha256').update(data).digest('hex'),resource.sha256);
      await page.route('**/ink-resource-'+resource.id,route=>route.fulfill({body:data}));
    }
  }
  await page.goto(new URL('ink-workflow.html',baseURL).href);
  const init=await page.evaluate(async meta=>{
    const {createRuntime,createAnchorLayer}=await import('./axiom.mjs');
    const fixtureArgs=meta?{...(meta.resources?.length?{builtinFonts:false}:{}),documentId:meta.documentId,restore:{
      bytes:new Uint8Array(await (await fetch('./ink-fixture.axsnap')).arrayBuffer()), metadata:{
        documentRevision:meta.documentRevision,recoveryFrontier:meta.recoveryFrontier,
        checkpointDigest:meta.checkpointDigest,resourceBinding:meta.resourceBinding,
      }}}:{};
    window.sdk=await createRuntime({...fixtureArgs,mount:document.querySelector('main'),permission:'localSingleUser',
      onError:error=>(window.sdkErrors??=[]).push(String(error))});
    for(const r of meta?.resources??[]){
      const token=sdk.resources.token(r.id);
      if(!token)throw new Error('Missing restored resource token for '+r.id);
      const bytes = new Uint8Array(await (await fetch('./ink-resource-'+r.id)).arrayBuffer());
      await sdk.resources.publish(token,bytes);
      if(sdk.resources.readBytes(token).length!==bytes.length)throw Error('Resource publication mismatch');
    }
    window.anchor=createAnchorLayer({runtime:sdk});
    window.now=()=>performance.timeOrigin+performance.now();
    window.matches=(v,c)=>v && Math.abs(v[0]-c.scale)<.0001 && Math.abs(v[4]-c.x)<.05 && Math.abs(v[5]-c.y)<.05;
    const build=sdk.readBuildInfo(), s=sdk.readState();
    await sdk.selectShape('rectangle');
    await sdk.setAppearance({selected:false,fillEnabled:true,strokeEnabled:true,fill:[1,0,1,1],stroke:[1,0,1,1]});
    return {build,objects:s.objects,w:sdk.canvas.width,h:sdk.canvas.height};
  },source?.meta??null);
  assert.equal(init.build.sourceRevision,values.revision);
  assert.equal(init.build.dirty,false);
  assert.equal(init.objects,n);
  assert.equal(init.w,width*dpr);
  assert.equal(init.h,height*dpr);
  await page.mouse.move(620,205);await page.mouse.down();await page.mouse.move(691,266,{steps:3});await page.mouse.up();
  await page.waitForFunction(expected=>sdk.readState().objects===expected,n+1,{timeout:45000});
  const preset=await page.evaluate(async ([profile,rev])=>{
    await sdk.selectBrush(profile,rev);await sdk.selectTool('ink');
    return sdk.readBrushConfig();
  },brushes[brush]);
  assert.equal(preset.family,brushes[brush][2]);
  await page.waitForFunction(()=>{const s=sdk.readState();return s.lastCommit.presentedGeneration===s.generation && matches(anchor.readTransform(),s.camera);},null,{timeout:45000});
  await page.waitForTimeout(settle);
  const shots=[];
  const onShot=({data,metadata,sessionId})=>{
    shots.push({at:metadata.timestamp*1000,data});
    void cdp.send('Page.screencastFrameAck',{sessionId}).catch(()=>{});
  };
  cdp.on('Page.screencastFrame',onShot);
  await cdp.send('Page.startScreencast',{format:'png',everyNthFrame:1,maxWidth:240,maxHeight:160});
  for(let i=0;!shots.length && i<100;i++) await page.waitForTimeout(20);
  assert(shots.length,'Missing compositor baseline');
  await page.evaluate(({gesture,transition})=>{
    const start=sdk.readState();
    const trace=window.trace={baseline:start.camera,generation:start.generation,inputs:[],raf:[],penMoves:0,stop:false};
    const sample=()=>{trace.raf.push([now(),anchor.readTransform()]);if(!trace.stop)requestAnimationFrame(sample);};
    requestAnimationFrame(sample);
    const canvas=sdk.canvas;
    for(const name of ['pointerdown','pointermove','pointerup']) canvas.addEventListener(name,e=>{
      if(e.pointerType==='pen' && e.isTrusted){
        if(name==='pointerdown')trace.penDown=now();
        if(name==='pointermove' && e.buttons)trace.penMoves++;
        if(name==='pointerup')trace.penUp=now();
      }
      if(e.pointerType==='touch' && e.isPrimary && e.isTrusted && gesture.startsWith('pinch')){
        if(name==='pointermove' && e.buttons)trace.inputs.push(now());
        if(name==='pointerup')trace.touchUp=now();
      }
      if(e.pointerType==='mouse' && e.isTrusted && gesture==='drag'){
        if(name==='pointermove' && e.buttons)trace.inputs.push(now());
        if(name==='pointerup')trace.handUp=now();
      }
    },true);
    canvas.addEventListener('pointerup',async e=>{
      if(!e.isTrusted || e.pointerType!=='pen')return;
      trace.upHandled=now();
      if(transition==='settled'){
        const deadline=now()+45000;
        while(now()<deadline){
          const s=sdk.readState();
          if(s.objects===start.objects+1 && s.generation===s.lastCommit.presentedGeneration)break;
          await new Promise(resolve=>setTimeout(resolve,25));
        }
        const settled=sdk.readState();
        if(settled.objects!==start.objects+1||settled.generation!==settled.lastCommit.presentedGeneration)
          throw Error('new stroke did not settle before the control gesture');
        await new Promise(resolve=>setTimeout(resolve,350));
      }
      if(gesture.startsWith('pinch')){trace.touchReady=true;return;}
      if(gesture==='drag'){
        await sdk.selectTool('hand');trace.handReady=true;return;
      }
      for(let k=0;k<6;k++){
        if(k)await new Promise(r=>setTimeout(r, Math.max(0,trace.inputs[0]+40*k-now())));
        trace.inputs.push(now());
        canvas.dispatchEvent(new WheelEvent('wheel',{bubbles:true,cancelable:true,clientX:480,clientY:320,
          ctrlKey:gesture.startsWith('zoom'),deltaY:gesture==='zoomIn'?-12:gesture==='zoomOut'?12:gesture==='panY'?20:0,
          deltaX:gesture==='panX'?20:0}));
      }
      trace.wheelsDone=now();
    });
  },{gesture,transition:values.transition});
  const pen=(type,x,y,force)=>cdp.send('Input.dispatchMouseEvent',{type,x,y,pointerType:'pen',
    button:type==='mouseMoved'?'none':'left',buttons:type==='mouseReleased'?0:1,force,clickCount:type==='mouseMoved'?0:1});
  await pen('mousePressed',300,470,.5);
  for(let i=1;i<=18;i++) await pen('mouseMoved',300+i*16,470+Math.round(20*Math.sin(i/3)),.55);
  await pen('mouseReleased',588,470+Math.round(20*Math.sin(6)),0);
  if(gesture==='drag'){
    await page.waitForFunction(()=>trace.handReady,null,{polling:5,timeout:20000});
    await page.mouse.move(480,315);await page.mouse.down();
    const begin=Date.now();
    for(let i=1;i<=6;i++){
      if(i>1) await new Promise(r=>setTimeout(r,Math.max(0,begin+40*(i-1)-Date.now())));
      await page.mouse.move(480+16*i,315+9*i);
    }
    await page.mouse.up();
  } else if(gesture.startsWith('pinch')){
    await page.waitForFunction(()=>trace.touchReady,null,{polling:5,timeout:45000});
    const dispatch=(type,extent=80)=>cdp.send('Input.dispatchTouchEvent',{type,touchPoints:type==='touchEnd'?[]:
      [-1,1].map((sign,index)=>({x:480+sign*extent,y:320,id:index+1,force:1,radiusX:3,radiusY:3}))});
    await dispatch('touchStart');
    const begin=Date.now();
    for(let i=1;i<=6;i++){
      if(i>1)await new Promise(r=>setTimeout(r,Math.max(0,begin+40*(i-1)-Date.now())));
      await dispatch('touchMove',80+i*(gesture==='pinchIn'?9:-5));
    }
    await dispatch('touchEnd');
  }
  await page.waitForFunction(expected=>{
    const s=sdk.readState();
    return (trace.wheelsDone || trace.handUp || trace.touchUp) && s.objects===expected && s.lastCommit.presentedGeneration===s.generation &&
      !matches(anchor.readTransform(),trace.baseline) && matches(anchor.readTransform(),s.camera);
  },n+2,{timeout:45000,polling:100});
  await page.waitForTimeout(200);
  // A submitted camera can precede its composited pixels on a heavy board.
  // Decode only the CDP samples, never read back the SDK canvas in the gesture.
  const poses=await page.evaluate(()=>({before:trace.baseline,after:sdk.readState().camera,first:trace.inputs[0]}));
  const before=shots.findLast(s=>s.at<=poses.first);
  const reference=await page.evaluate(markerCenters,[before.data]);
  const [cx,cy]=reference.points[0];
  const expectedX=(cx*width/reference.w-poses.before.x)/poses.before.scale*poses.after.scale+poses.after.x;
  const expectedY=(cy*height/reference.h-poses.before.y)/poses.before.scale*poses.after.scale+poses.after.y;
  const deadline=Date.now()+8000;
  let lastIndex=-1;
  while(Date.now()<deadline){
    if(lastIndex!==shots.length-1){
      lastIndex=shots.length-1;
      const last=await page.evaluate(markerCenters,[shots[lastIndex].data]);
      const point=last.points[0];
      if(point && Math.hypot(point[0]-expectedX*last.w/width,point[1]-expectedY*last.h/height)<3.5)break;
    }
    await page.waitForTimeout(120);
  }
  const state=await page.evaluate(()=>{
    trace.stop=true;
    const s=sdk.readState();return {...trace,final:s.camera,objects:s.objects,finalGeneration:s.generation,errors:window.sdkErrors??[]};
  });
  assert.deepEqual([...errors,...state.errors],[]);
  assert(state.penMoves>0 && state.penDown<state.penUp && state.upHandled>=state.penUp);
  assert(BigInt(state.finalGeneration)===BigInt(state.generation)+1n,'exactly one stroke must commit');
  if(gesture.startsWith('pinch'))assert(state.inputs.length>=3,'missing primary touch moves');
  else assert.equal(state.inputs.length,6);
  const expectedScale=state.baseline.scale*Math.exp(gesture==='zoomIn'?.72:gesture==='zoomOut'?-.72:0);
  if(gesture==='pinchIn')assert(state.final.scale>state.baseline.scale*1.25,'pinch did not zoom in');
  else if(gesture==='pinchOut')assert(state.final.scale<state.baseline.scale*.85,'pinch did not zoom out');
  else assert(Math.abs(state.final.scale-expectedScale)<.002,'wrong final zoom');
  if(gesture==='drag') assert(state.final.x>state.baseline.x+50 && state.final.y>state.baseline.y+20,'hand drag did not move both axes');
  if(gesture==='panX') assert(Math.abs(state.final.x-state.baseline.x+120)<.05);
  if(gesture==='panY') assert(Math.abs(state.final.y-state.baseline.y+120)<.05);
  await cdp.send('Page.stopScreencast');cdp.off('Page.screencastFrame',onShot);
  const marker=await page.evaluate(markerCenters,shots.map(s=>s.data));
  await page.evaluate(()=>sdk.close());
  const first=state.inputs[0],last=state.inputs.at(-1);
  const baselineIndex=shots.findLastIndex(s=>s.at<=first);
  const base=marker.points[baselineIndex];
  assert(base,'Missing reference marker');
  const round=n=>Math.round(n*10)/10;
  const pixels=[];
  let previous=base;
  for(let i=baselineIndex+1;i<shots.length;i++){
    const p=marker.points[i];
    if(p && Math.hypot(p[0]-previous[0],p[1]-previous[1])>1.5){
      pixels.push(round(shots[i].at-first));previous=p;
    }
  }
  const predicted=[(base[0]*width/marker.w-state.baseline.x)/state.baseline.scale*state.final.scale+state.final.x,
    (base[1]*height/marker.h-state.baseline.y)/state.baseline.scale*state.final.scale+state.final.y];
  const lastMarker=marker.points.at(-1);
  assert(lastMarker && Math.hypot(lastMarker[0]-predicted[0]*marker.w/width,lastMarker[1]-predicted[1]*marker.h/height)<3.5,
    `final marker ${lastMarker} diverged from expected ${predicted[0]*marker.w/width},${predicted[1]*marker.h/height}`);
  assert(pixels.length,'camera changed without any measured marker movement');
  const r=state.raf.map(x=>x[0]);
  const gaps=(from,to)=>r.slice(1).map((at,i)=>[r[i],at]).filter(([a,b])=>b>from&&a<to).map(([a,b])=>b-a);
  const navGaps=gaps(first,Math.max(last,first+pixels.at(-1)));
  const changedAnchor=state.raf.find(([t,v])=>t>=first && v &&
    (Math.abs(v[0]-state.baseline.scale)>.0001 || Math.abs(v[4]-state.baseline.x)>.05 || Math.abs(v[5]-state.baseline.y)>.05));
  return {count:n,layout:n?values.layout:'light',transition:values.transition,fixtureSha256:source?.meta.snapshot_sha256??null,brush,gesture,dpr,settle,penMoves:state.penMoves,
    penDurationMs:round(state.penUp-state.penDown),upHandlerMs:round(state.upHandled-state.penUp),
    upToNavigationMs:round(first-state.penUp),inputOffsetsMs:state.inputs.map(t=>round(t-first)),
    firstAnchorMs:changedAnchor?round(changedAnchor[0]-first):null,firstVisibleMs:pixels[0],
    markerMovementMs:pixels,movementsBeforeLastInput:pixels.filter(t=>t<=last-first).length,
    navigationMaxRafGapMs:round(Math.max(0,...navGaps)),finalCamera:state.final,finalObjectCount:state.objects};
}

try {
  await fs.mkdir(path.dirname(path.resolve(values.output)),{recursive:true});
  for(const count of counts)for(const brush of list('brushes'))for(const gesture of list('gestures'))for(let i=0;i<repeats;i++){
    const ctx=await browser.newContext({viewport:{width,height},hasTouch:gesture.startsWith('pinch'),deviceScaleFactor:dpr,ignoreHTTPSErrors:true});
    let timer;
    try {
      const timeout=new Promise((_,reject)=>{timer=setTimeout(()=>reject(Error('case exceeded 120 seconds')),120000);});
      const row=await Promise.race([exercise(ctx,count,brush,gesture),timeout]);
      report.rows.push(row);
      console.log(count,brush,gesture,row.upToNavigationMs,row.firstVisibleMs,row.movementsBeforeLastInput);
    } catch(error) {
      report.rows.push({count,layout:count?values.layout:'light',fixtureSha256:fixtures.get(count)?.meta.snapshot_sha256??null,transition:values.transition,brush,gesture,dpr,settle,error:String(error)});
      console.error(count,brush,gesture,String(error));process.exitCode=1;
    } finally {
      clearTimeout(timer);await ctx.close();
      await fs.writeFile(values.output,JSON.stringify(report,null,2)+'\n');
    }
  }
} finally {await browser.close();}

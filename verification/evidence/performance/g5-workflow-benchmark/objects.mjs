// Public Web SDK object interaction benchmark. Run from the repository root.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {createHash} from 'node:crypto';
import {gunzipSync} from 'node:zlib';
import {pathToFileURL} from 'node:url';
import {setTimeout as sleep} from 'node:timers/promises';

const [base, output, ...fixtures] = process.argv.slice(2);
assert(base && output && fixtures.length, 'Usage: node objects.mjs SDK_URL OUTPUT FIXTURE_DIR ...');
const {chromium} = await import(process.env.PLAYWRIGHT_ENTRY
  ? pathToFileURL(path.resolve(process.env.PLAYWRIGHT_ENTRY)).href : 'playwright');
const revision = process.env.AXIOM_EXPECTED_REVISION;
assert(revision, 'Set AXIOM_EXPECTED_REVISION to the full clean SDK revision');
const repeats = Number(process.env.OBJECT_REPEATS ?? 2);
assert(Number.isInteger(repeats) && repeats > 0);
const cases = (process.env.OBJECT_CASES || 'shape,image,table,text,connector,multi,marquee,bulk').split(',');
const width = 1120, height = 800, dpr = Number(process.env.OBJECT_DPR ?? 2);
const captureCompositor = process.env.OBJECT_CAPTURE !== '0';
const interval = 25, steps = 10;
const hash = bytes => createHash('sha256').update(bytes).digest('hex');
const round = n => Math.round(n * 10) / 10;
const browser = await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE, headless:true,
  args:[...(process.platform==='darwin'?['--use-angle=metal']:[]),
    '--no-proxy-server','--disable-renderer-backgrounding','--disable-background-timer-throttling']});
const report = {revision,browser:browser.version(),width,height,dpr,captureCompositor,intervalMs:interval,steps,repeats,fixtures:[],rows:[]};

async function open(page, dir, meta) {
  const snapshot = gunzipSync(await fs.readFile(path.join(dir, 'fixture.axsnap.gz')));
  assert.equal(hash(snapshot), meta.snapshot_sha256);
  await page.route('**/objects-bench.html', route => route.fulfill({contentType:'text/html',
    body:'<!doctype html><style>*{margin:0}#mount{position:fixed;inset:0}</style><div id="mount"></div>'}));
  await page.route('**/objects-bench.snapshot', route => route.fulfill({body:snapshot}));
  for (const resource of meta.resources || []) {
    const bytes=await fs.readFile(path.join(dir,resource.file));
    assert.equal(hash(bytes),resource.sha256);
    await page.route('**/objects-bench-resource-' + resource.id, route => route.fulfill({body:bytes}));
  }
  await page.goto(new URL('objects-bench.html', base).href);
  const build = await page.evaluate(async meta => {
    const {createRuntime,createAnchorLayer} = await import('./axiom.mjs');
    const {documentId,documentRevision,recoveryFrontier,checkpointDigest,resourceBinding} = meta;
    window.benchErrors = [];
    window.sdk = await createRuntime({mount:document.querySelector('#mount'),documentId,permission:'localSingleUser',
      builtinFonts:false,restore:{bytes:new Uint8Array(await (await fetch('./objects-bench.snapshot')).arrayBuffer()),
        metadata:{documentRevision,recoveryFrontier,checkpointDigest,resourceBinding}},
      onError:error => benchErrors.push(String(error))});
    window.anchors = createAnchorLayer({runtime:sdk});
    for (const resource of meta.resources || []) {
      const bytes = new Uint8Array(await (await fetch('./objects-bench-resource-' + resource.id)).arrayBuffer());
      await sdk.resources.publish(sdk.resources.token(resource.id),bytes);
    }
    await sdk.selectTool('select');
    await sdk.setSelectionMode('point');
    const cam = sdk.readState().camera;
    if (cam.scale !== 1) await sdk.zoomAt(0,0,1);
    const orig = sdk.readState().camera;
    await sdk.panBy(orig.x, orig.y);
    window.benchTrace = {events:[],rafs:[]};
    const now = () => performance.timeOrigin + performance.now();
    for (const type of ['pointerdown','pointermove','pointerup']) {
      sdk.canvas.addEventListener(type, e => {
        if (e.isTrusted && (e.buttons || type !== 'pointermove')) benchTrace.events.push({type,t:now(),x:e.clientX,y:e.clientY});
      },true);
    }
    const tick = () => { benchTrace.rafs.push(now()); requestAnimationFrame(tick); };
    requestAnimationFrame(tick);
    return sdk.readBuildInfo();
  },meta);
  assert.equal(build.sourceRevision,revision);
  assert.equal(build.dirty,false);
  await page.waitForFunction(n=>{
    const state=sdk.readState(), m=anchors.readTransform();
    return state.objects===n && state.generation===state.lastCommit.presentedGeneration && m &&
      Math.abs(m[0]-1)<.001 && Math.abs(m[4])<.1 && Math.abs(m[5])<.1;
  },meta.objects,{timeout:90000});
}

const selection = page => page.evaluate(()=>{
  const state=sdk.readState(), s=sdk.readSelection();
  return {roots:s.roots,bounds:s.bounds,kind:s.kind,generation:state.generation,objects:state.objects,
    presented:state.lastCommit.presentedGeneration,camera:state.camera};
});
const equalIds = (a,b) => a.length===b.length && [...a].sort().join() === [...b].sort().join();
async function selected(page, ids) {
  await page.waitForFunction(ids=>{
    const roots=sdk.readSelection().roots;
    return roots.length===ids.length && ids.every(id=>roots.includes(id));
  },ids,{timeout:8000});
}

async function prepare(page, type, meta) {
  const {targets, marquee} = meta;
  await page.evaluate(async()=>{await sdk.text.finish();await sdk.selectTool('select');await sdk.setSelectionMode('point');});
  await page.mouse.click(width-15,height-15);
  await selected(page,[]);
  if(type==='marquee' || type==='bulk'){
    assert(marquee,'Missing marquee geometry');
    await page.evaluate(()=>sdk.setSelectionMode('rectangle'));
    if(type==='marquee')return {from:marquee.start,to:marquee.end};
    await page.mouse.move(...marquee.start);await page.mouse.down();
    await page.mouse.move(...marquee.end,{steps:6});await page.mouse.up();
    await page.waitForFunction(()=>sdk.readSelection().count>1);
    await page.evaluate(()=>sdk.setSelectionMode('point'));
    const acquired=await selection(page);
    assert(equalIds(acquired.roots,marquee.ids),'Bulk drag must start with all expected roots selected');
    return {from:marquee.dragPoint,to:marquee.dragPoint.map((v,i)=>v+[52,26][i])};
  }
  const names=type==='multi'?['shape','image']:[type];
  for(let i=0;i<names.length;i++){
    const t=targets[names[i]];
    assert(t, 'Missing target '+names[i]);
    if(i) await page.keyboard.down('Shift');
    try{await page.mouse.click(...t.point);}finally{if(i)await page.keyboard.up('Shift');}
  }
  await selected(page,names.map(n=>targets[n].id));
  if (type === 'text') {
    await page.evaluate(()=>sdk.text.finish());
    await selected(page,[targets.text.id]);
  }
  const p=targets[names[0]].point;
  return {from:p,to:p.map((v,i)=>v+[56,28][i])};
}

// Decode after timing. Count changed pixels in the viewport, excluding tiny (<4 pixel) noise.
// The captured image contains the selection chrome and the object body together.
async function pixelChanges(page, frames) {
  return page.evaluate(async frames => {
    let last;const changes=[];
    for (const {t,data} of frames) {
      const bytes=Uint8Array.from(atob(data),c=>c.charCodeAt(0));
      const bitmap=await createImageBitmap(new Blob([bytes],{type:'image/png'}));
      const ctx=new OffscreenCanvas(bitmap.width,bitmap.height).getContext('2d');
      ctx.drawImage(bitmap,0,0);bitmap.close();
      const pix=ctx.getImageData(0,0,ctx.canvas.width,ctx.canvas.height).data;
      let changed=0;
      if(last)for(let i=0;i<pix.length;i+=4){
        if(Math.max(Math.abs(pix[i]-last[i]),Math.abs(pix[i+1]-last[i+1]),Math.abs(pix[i+2]-last[i+2]))>12)changed++;
      }
      changes.push({t,changed});last=pix;
    }
    return changes;
  },frames);
}

async function measure(page, cdp, type, meta, from, to) {
  const before=await selection(page);
  await page.mouse.move(...from);
  await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
  await page.waitForTimeout(300);
  const shots=[];
  const capture=({data,metadata,sessionId})=>{
    void cdp.send('Page.screencastFrameAck',{sessionId}).catch(()=>{});
    shots.push({data,t:metadata.timestamp*1000});
  };
  if(captureCompositor){
    cdp.on('Page.screencastFrame',capture);
    await cdp.send('Page.startScreencast',{format:'png',maxWidth:336,maxHeight:240,everyNthFrame:1});
  }
  const send=(type,x,y)=>cdp.send('Input.dispatchMouseEvent',{type,x,y,
    button:type==='mouseMoved'?'none':'left',buttons:type==='mouseReleased'?0:1,
    clickCount:type==='mouseMoved'?0:1});
  let trace,after,ready,sendStartEpochMs;
  const sent=[];
  try {
    if(captureCompositor){
      for(let i=0;i<100&&!shots.length;i++)await sleep(25);
      assert(shots.length,'Missing baseline compositor frame');
    }
    await page.evaluate(()=>{benchTrace.events=[];benchTrace.rafs=benchTrace.rafs.slice(-1);});
    const start=performance.now();
    sendStartEpochMs=Date.now();
    const requests=[];
    for(let i=0;i<=steps+1;i++){
      await sleep(Math.max(0,start+interval*i-performance.now()));
      const fraction=Math.min(i/steps,1);
      const x=from[0]+fraction*(to[0]-from[0]),y=from[1]+fraction*(to[1]-from[1]);
      sent.push(round(performance.now()-start));
      requests.push(send(i===0?'mousePressed':i===steps+1?'mouseReleased':'mouseMoved',x,y));
    }
    await Promise.all(requests);
    await page.waitForFunction(({type,gen})=>{
      const s=sdk.readState();
      return !s.activeContacts && (type==='marquee' ? s.selected.length>1 :
        BigInt(s.generation)>BigInt(gen)) && s.generation===s.lastCommit.presentedGeneration;
    },{type,gen:before.generation},{timeout:10000,polling:80});
    ready=await page.evaluate(()=>performance.timeOrigin+performance.now());
    after=await selection(page);
    await page.waitForTimeout(250);
    trace=await page.evaluate(()=>structuredClone(benchTrace));
  } finally {
    if(captureCompositor){
      await cdp.send('Page.stopScreencast');cdp.off('Page.screencastFrame',capture);
    }
  }
  const down=trace.events.find(e=>e.type==='pointerdown'), up=trace.events.find(e=>e.type==='pointerup');
  const moves=trace.events.filter(e=>e.type==='pointermove');
  assert(down&&up&&moves.length,'Expected real pointer events');
  const first=moves[0].t;
  const frames=await pixelChanges(page,shots);
  if(captureCompositor)assert(frames.some(f=>f.t<down.t) && frames.some(f=>f.changed>=4 && f.t>=first),'Missing board image transition');
  assert.equal(after.objects,before.objects);
  assert.deepEqual(after.camera,before.camera);
  let distance;
  if(type==='marquee'){
    assert.equal(after.generation,before.generation);
    if(meta.marquee.ids)assert(equalIds(meta.marquee.ids,after.roots),'Marquee membership mismatch');
    if(meta.marquee.count)assert.equal(after.roots.length,meta.marquee.count);
  }else{
    assert(equalIds(before.roots,after.roots),'Drag changed the selected roots');
    const [l,t,r,b]=before.bounds;
    distance=after.bounds.map((v,i)=>round(v-[l,t,r,b][i]));
    assert(distance.every((v,i)=>Math.abs(v-(to[i%2]-from[i%2]))<=12),'Unexpected world displacement '+distance);
  }
  const rafs=trace.rafs, endRaf=rafs.find(t=>t>up.t);
  assert(endRaf,'No rAF after release');
  const gaps=rafs.slice(1).map((b,i)=>({a:rafs[i],b})).filter(({a,b})=>a<=up.t&&b>=down.t);
  const visible=frames.filter(f=>f.t>=first && f.changed>=4);
  const motionFrames=visible.filter(f=>f.t<up.t).map(f=>f.t);
  const segments=[first,...motionFrames,up.t];
  return {selected:after.roots.length,selectionDigest:hash([...after.roots].sort().join(',')),generation:[before.generation,after.generation],
    displacement:distance,deliveredMoves:moves.length,inputSpanMs:round(up.t-down.t),sendOffsetsMs:sent,
    upDeliveryDelayMs:round(up.t-sendStartEpochMs-sent.at(-1)),
    firstMoveToImageMs:captureCompositor?round(visible[0].t-first):null,
    imageChangesBeforeUp:captureCompositor?motionFrames.length:null,
    lastImageChangeAfterUpMs:captureCompositor?round(Math.max(0,visible.at(-1).t-up.t)):null,
    longestImageHoldDuringDragMs:captureCompositor?round(Math.max(...segments.slice(1).map((t,i)=>t-segments[i]))):null,
    maxRafGapMs:round(Math.max(...gaps.map(({a,b})=>b-a))),upToNextRafMs:round(endRaf-up.t),
    upToObservedResultMs:round(ready-up.t),
    events:trace.events.map(e=>[e.type,round(e.t-down.t),round(e.x),round(e.y)]),
    frames:frames.map(f=>[round(f.t-down.t),f.changed])};
}

try{
  for(const dir of fixtures){
    const meta=JSON.parse(await fs.readFile(path.join(dir,'fixture.json')));
    report.fixtures.push({name:path.basename(dir),objects:meta.objects,sha256:meta.snapshot_sha256,targets:meta.targets});
    for(let trial=1;trial<=repeats;trial++){
      let ctx,page,cdp,errors;
      const reopen=async()=>{
        await ctx?.close();
        ctx=await browser.newContext({viewport:{width,height},deviceScaleFactor:dpr,ignoreHTTPSErrors:true});
        page=await ctx.newPage();errors=[];
        page.on('pageerror',error=>errors.push(String(error)));
        await open(page,dir,meta);
        cdp=await ctx.newCDPSession(page);
      };
      try{
        for(const type of cases){
          const row={fixture:path.basename(dir),trial,type};report.rows.push(row);
          let stage='restore';
          try {
            if(!page)await reopen();
            stage='target acquisition';
            const {from,to}=await prepare(page,type,meta);
            assert([from,to].every(([x,y])=>x>=0&&x<width&&y>=0&&y<height),'Drag outside viewport');
            stage='gesture verification';
            Object.assign(row,await measure(page,cdp,type,meta,from,to),{status:'ok'});
            if(type!=='marquee'){
              stage='undo';
              await page.evaluate(()=>sdk.undo());
              await page.waitForFunction(()=>{const s=sdk.readState();return s.generation===s.lastCommit.presentedGeneration;});
            }
            assert.deepEqual([...errors,...await page.evaluate(()=>benchErrors)],[]);
          }catch(error){
            row.status='invalid';row.stage=stage;row.error=String(error);
            row.lastState=stage!=='restore'&&page?await selection(page).then(s=>({...s,roots:s.roots.slice(0,6)})).catch(()=>null):null;
            console.error(JSON.stringify(row));process.exitCode=1;
            if(stage==='restore')break;
            // Restart from the pinned snapshot after any unverified mutation.
            page=null;
          }finally{
            await fs.writeFile(output,JSON.stringify(report,null,2)+'\n');
          }
          if(row.status==='ok')console.log(row.fixture,trial,type,row.firstMoveToImageMs,row.imageChangesBeforeUp,row.maxRafGapMs,row.upToNextRafMs);
        }
      }finally{await ctx?.close();}
    }
  }
}finally{await browser.close();}

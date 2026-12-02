// Exercise the Web SDK through Chrome's mouse and multi-touch input paths.
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import {gunzipSync} from 'node:zlib';
import {pathToFileURL, fileURLToPath} from 'node:url';
import {execFileSync} from 'node:child_process';
import {parseArgs} from 'node:util';

const {values: options} = parseArgs({options: {
  base: {type:'string'}, fixture: {type:'string'}, out: {type:'string'},
  gesture: {type:'string'}, repeats: {type:'string', default:'2'}, dpr: {type:'string', default:'2'},
  revision: {type:'string'}, 'camera-only': {type:'boolean',default:false},
  'return-and-repeat': {type:'boolean',default:false},
}});
const {base, fixture, out, gesture, revision} = options;
assert(base && fixture && out && revision, 'Pass --base --fixture --out --gesture --revision');
assert(['hand-reverse','pinch-in','pinch-out','two-finger-pan'].includes(gesture));
assert(!options['return-and-repeat'] || gesture==='pinch-out', 'Paired visits require pinch-out');
const repeats = Number(options.repeats), dpr = Number(options.dpr);
assert(Number.isSafeInteger(repeats) && repeats > 0 && dpr > 0 && Number.isFinite(dpr));
const {chromium} = await import(process.env.PLAYWRIGHT_ENTRY
  ? pathToFileURL(path.resolve(process.env.PLAYWRIGHT_ENTRY)) : 'playwright');
const spec = JSON.parse(await fs.readFile(path.join(fixture,'fixture.json'),'utf8'));
const bytes = gunzipSync(await fs.readFile(path.join(fixture,'fixture.axsnap.gz')));
assert.equal(crypto.createHash('sha256').update(bytes).digest('hex'), spec.snapshot_sha256);
await fs.mkdir(out,{recursive:true});
const browser = await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE,headless:true,
  args:['--no-proxy-server',...(process.platform==='darwin'?['--use-angle=metal']:[])]});
const report = {revision,browser:browser.version(),fixture:path.basename(fixture),sha256:spec.snapshot_sha256,
  objects:spec.objects,points:spec.points,dpr,viewport:[800,500],gesture,
  cameraOnly:options['camera-only'],rows:[]};
const sleep = ms => new Promise(r=>setTimeout(r,ms));
async function dispatchGesture(page, cdp, motion, half=100, pinchStep=(motion==='pinch-in'?8:-5)) {
  const mouse=motion==='hand-reverse';
  const touch=(type,extent=half,dx=0,dy=0)=>cdp.send('Input.dispatchTouchEvent',{type,
    touchPoints:type==='touchEnd'?[]:[-1,1].map((sign,i)=>({x:380+dx+sign*extent,
      y:225+dy,id:i+1,force:1,radiusX:3,radiusY:3}))});
  if(mouse){await page.mouse.move(280,220);await page.mouse.down();}
  else await touch('touchStart');
  const start=Date.now(), sends=[];
  for(let i=1;i<=10;i++){
    await sleep(Math.max(0,start+(i-1)*32-Date.now()));
    const sent=Date.now(), travel=i<=6?i:6-(i-6)*.65;
    if(mouse) await page.mouse.move(280+travel*24,220+travel*8);
    else if(motion==='two-finger-pan')await touch('touchMove',half,i*9,i*5);
    else await touch('touchMove',half+i*pinchStep);
    sends.push({sent,ack:Date.now()});
  }
  const release=Date.now();
  if(mouse) await page.mouse.up();
  else await touch('touchEnd');
  return {sends,release};
}

async function sample(run) {
  const context = await browser.newContext({viewport:{width:800,height:500},deviceScaleFactor:dpr,
    ignoreHTTPSErrors:true,hasTouch:true});
  try {
    const page = await context.newPage(), cdp = await context.newCDPSession(page), errors = [];
    page.on('pageerror',e=>errors.push(String(e)));
    await page.route('**/g5-viewport.html',r=>r.fulfill({contentType:'text/html',
      body:'<!doctype html><meta name="viewport" content="width=device-width, initial-scale=1"><style>*{margin:0}#board{position:fixed;inset:0}</style><div id="board"></div>'}));
    await page.route('**/g5-snapshot',r=>r.fulfill({body:bytes,contentType:'application/octet-stream'}));
    for (const asset of spec.resources || []) {
      await page.route('**/g5-asset-'+asset.id,r=>r.fulfill({path:path.join(fixture,asset.file)}));
    }
    await page.goto(new URL('g5-viewport.html',base).href);
    const initial = await page.evaluate(async({spec,gesture})=>{
      const {createRuntime,createAnchorLayer} = await import('./axiom.mjs');
      const bytes = new Uint8Array(await (await fetch('./g5-snapshot')).arrayBuffer());
      window.problems = [];
      const {documentRevision,recoveryFrontier,checkpointDigest,resourceBinding} = spec;
      window.sdk = await createRuntime({mount:document.getElementById('board'),permission:'localSingleUser',
        builtinFonts:Boolean(spec.resources?.length),documentId:spec.documentId,
        restore:{bytes,metadata:{documentRevision,recoveryFrontier,checkpointDigest,resourceBinding}},
        onError:e=>problems.push(String(e))});
      for (const asset of spec.resources || []) {
        const content = await (await fetch('./g5-asset-'+asset.id)).arrayBuffer();
        await sdk.resources.publish(sdk.resources.token(asset.id),new Uint8Array(content));
      }
      window.anchors = createAnchorLayer({runtime:sdk});
      await sdk.selectTool(gesture === 'hand-reverse' ? 'hand' : 'ink');
      window.matches = () => {
        const s=sdk.readState(),v=anchors.readTransform(),c=s.camera;
        return s.objects===spec.objects && s.generation===s.lastCommit.presentedGeneration &&
          !s.activeContacts && v && Math.abs(v[0]-c.scale)<.0002 && Math.abs(v[4]-c.x)<.08 && Math.abs(v[5]-c.y)<.08;
      };
      return sdk.readBuildInfo();
    },{spec,gesture});
    assert.equal(initial.sourceRevision,revision); assert.equal(initial.dirty,false);
    await page.waitForFunction(()=>matches(),null,{timeout:60000,polling:120});
    await page.waitForTimeout(1200);
    const paired = options['return-and-repeat'];
    const first = await measure(page,cdp,errors,run,paired?'first':undefined);
    const rows = [first];
    if (paired) {
      // The inverse pinch returns to the same camera in the same document.
      await dispatchGesture(page,cdp,'pinch-in',50,5);
      await page.waitForFunction(expected=>{
        const camera=sdk.readState().camera;
        return matches() && Math.abs(camera.scale-expected.scale)<.0002 &&
          Math.abs(camera.x-expected.x)<.08 && Math.abs(camera.y-expected.y)<.08;
      },first.pre.camera,{timeout:60000,polling:100});
      await page.waitForTimeout(400);
      const revisit = await measure(page,cdp,errors,run,'revisit');
      const a=first.observed.camera,b=revisit.observed.camera;
      assert(Math.abs(a.scale-b.scale)<.0002 && Math.abs(a.x-b.x)<.08 && Math.abs(a.y-b.y)<.08,
        'paired visits ended at different cameras');
      rows.push(revisit);
    }
    await page.evaluate(()=>sdk.close());
    return rows;
  } finally {await context.close();}
}

async function measure(page,cdp,errors,run,visit){
  const pre = await page.evaluate(()=> {
    window.inputs=[];window.rafs=[];window.observing=true;
    const now=()=>performance.timeOrigin+performance.now();
    window.observeMove=e=>{if(observing&&e.buttons)inputs.push(now());};
    sdk.canvas.addEventListener('pointermove',observeMove,true);
    const frame=()=>{if(observing){rafs.push([now(),anchors.readTransform()]);requestAnimationFrame(frame);}};
    requestAnimationFrame(frame);
    const s=sdk.readState();return {camera:s.camera,view:anchors.readTransform(),generation:s.generation,selected:s.selected};
  });
  const shots=[], writes=[];
  const onFrame=({data,metadata,sessionId})=>{
    writes.push(cdp.send('Page.screencastFrameAck',{sessionId}));
    const name='frame-'+[run,visit,shots.length].filter(part=>part!==undefined).join('-')+'.png';
    writes.push(fs.writeFile(path.join(out,name),Buffer.from(data,'base64')));
    shots.push({t:metadata.timestamp*1000,name});
  };
  cdp.on('Page.screencastFrame',onFrame);
  if (!report.cameraOnly) {
    await cdp.send('Page.startScreencast',{format:'png',maxWidth:240,maxHeight:150,everyNthFrame:1});
    for(let n=0;n<80&&!shots.length;n++)await sleep(25);
    assert(shots.length,'missing baseline compositor frame');
  }
  const {sends,release}=await dispatchGesture(page,cdp,gesture);
  await page.waitForFunction(()=>matches(),null,{timeout:60000,polling:100});
  await page.waitForTimeout(400);
  // Heavy boards may submit the final camera seconds before Chrome composites
  // its pixels. Keep the CDP stream open for that late presentation.
  const deadline = Date.now() + 8000;
  while (!report.cameraOnly && shots.at(-1).t < release && Date.now() < deadline) await sleep(50);
  const observed=await page.evaluate(()=>{
    observing=false;
    sdk.canvas.removeEventListener('pointermove',observeMove,true);
    const s=sdk.readState();return {camera:s.camera,view:anchors.readTransform(),generation:s.generation,
      objects:s.objects,selected:s.selected,contacts:s.activeContacts,inputs,rafs,problems};
  });
  if (!report.cameraOnly) await cdp.send('Page.stopScreencast');
  cdp.off('Page.screencastFrame',onFrame);
  await Promise.all(writes);
  assert.equal(observed.objects,spec.objects);assert.equal(observed.generation,pre.generation);
  assert.deepEqual(observed.selected,pre.selected);assert.equal(observed.contacts,0);
  assert.deepEqual([...errors,...observed.problems],[]);assert(observed.inputs.length>0);
  const a=pre.camera,b=observed.camera;
  if(gesture==='pinch-in')assert(b.scale>a.scale*1.3,JSON.stringify(b));
  else if(gesture==='pinch-out')assert(b.scale<a.scale*.8,JSON.stringify(b));
  else assert(Math.abs(b.x-a.x)>40 && Math.abs(b.y-a.y)>12 && Math.abs(b.scale-a.scale)<.01,JSON.stringify(b));
  return {run,visit,pre,observed,sends,release,shots};
}
try {
  for(let n=0;n<repeats;n++){
    report.rows.push(...await sample(n));
    await fs.writeFile(path.join(out,'capture.json'),JSON.stringify(report));
  }
} finally {await browser.close();}
execFileSync(process.env.PYTHON || 'python3',[fileURLToPath(new URL('viewport_metrics.py',import.meta.url)),out],{stdio:'inherit'});

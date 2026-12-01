import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [base, boardPath, boardHelper, playwrightPath, chrome, out, dprArg, gesture, repeatsArg, durationArg] = process.argv.slice(2);
const {chromium} = await import(pathToFileURL(path.resolve(playwrightPath)));
const dpr = Number(dprArg), repeats = Number(repeatsArg || 2), duration = Number(durationArg || 9000);
const idleBeforeZoomMs = Number(process.env.AXIOM_IDLE_BEFORE_ZOOM_MS ?? 1200);
assert(['pan','zoomOut','zoomIn'].includes(gesture));
assert(Number.isFinite(idleBeforeZoomMs) && idleBeforeZoomMs >= 0);
const board = await fs.readFile(boardPath);
const sha = data => createHash('sha256').update(data).digest('hex');
const browser = await chromium.launch({executablePath:chrome,headless:true,args:['--use-angle=metal','--no-proxy-server']});
await fs.mkdir(out,{recursive:true});
try {
  const context = await browser.newContext({viewport:{width:1000,height:800},deviceScaleFactor:dpr,ignoreHTTPSErrors:true});
  const page = await context.newPage(), cdp = await context.newCDPSession(page), errors=[];
  page.on('pageerror', e=>errors.push(String(e)));
  const revision = process.env.AXIOM_EXPECTED_REVISION || '39259d71d20b1048e0e4d86ccda1aa2a4b350abf';
  const report = {fixtureSha256:sha(board),revision,gesture,dpr,idleBeforeZoomMs,browser:browser.version(),runs:[],errors};
  await page.route('**/nav-probe.html', r=>r.fulfill({contentType:'text/html',body:'<style>*{margin:0}#mount{position:absolute;inset:0}</style><div id="mount"></div>'}));
  await page.route('**/probe-board-helper.mjs', r=>r.fulfill({contentType:'text/javascript',path:boardHelper}));
  await page.route('**/probe-test-board', r=>r.fulfill({contentType:'application/octet-stream',body:board}));
  await page.goto(new URL('/nav-probe.html',base).href);
  report.init=await page.evaluate(async()=>{
    const helper=await import('/probe-board-helper.mjs');
    const {createRuntime,createAnchorLayer}=await import('/axiom.mjs');
    const load=await helper.readBoardFile(await (await fetch('/probe-test-board')).blob());
    const {documentId,documentRevision,checkpointDigest,recoveryFrontier,camera}=load.header;
    window.sdk=await createRuntime({mount:document.getElementById('mount'),documentId,
      permission:'localSingleUser',builtinFonts:false,
      restore:{bytes:new Uint8Array(await load.snapshot.arrayBuffer()),metadata:{documentRevision,checkpointDigest,recoveryFrontier,resourceBinding:'1'}},
      onError:e=>(window.errors??=[]).push(String(e))});
    await helper.restoreBoardResources(sdk,load);
    window.probeHeader={snapshotBytes:load.header.snapshotBytes,savedCacheProfile:load.header.cacheProfile,resourceBytes:load.header.resources.map(r=>r.byteLength)};
    await helper.restoreBoardView(sdk,load.header);
    // For a repeated gesture restore the same saved pose within subpixel tolerance.
    // The SDK transports float translations and a round trip need not match bitwise.
    window.resetCamera=async()=>{
      if(sdk.readState().camera.scale!==camera.scale)await sdk.zoomAt(0,0,camera.scale);
      const old=sdk.readState().camera;
      if(old.x!==camera.x||old.y!==camera.y)await sdk.panBy(old.x-camera.x,old.y-camera.y);
      const c=sdk.readState().camera;
      if(Math.abs(c.scale-camera.scale)>1e-6||Math.abs(c.x-camera.x)>.001||Math.abs(c.y-camera.y)>.001)
        throw Error('could not restore the saved camera before repeat');
    };
    window.anchors=createAnchorLayer({runtime:sdk});
    window.same=(v,c)=>v&&Math.abs(v[0]-c.scale)<.0001&&Math.abs(v[4]-c.x)<.03&&Math.abs(v[5]-c.y)<.03;
    window.waitReady=async()=>{
      const limit=performance.now()+40000;
      while(performance.now()<limit){
        const s=sdk.readState();
        if(s.objects===42&&s.lastCommit.presentedGeneration===s.generation&&same(anchors.readTransform(),s.camera))return;
        await new Promise(r=>setTimeout(r,40));
      }
      throw Error('view did not become ready');
    };
    await waitReady();
    return {objects:sdk.readState().objects, camera, surface:{width:sdk.canvas.width,height:sdk.canvas.height,dpr:window.devicePixelRatio}, build:sdk.readBuildInfo(), resources:load.resources.size,fixture:window.probeHeader};
  });
  console.log('restored',gesture,dpr,report.init.objects);
  assert.equal(report.init.build.sourceRevision,report.revision);
  assert.equal(report.init.build.dirty,process.env.AXIOM_EXPECT_DIRTY==='1');
  assert.equal(report.init.surface.dpr,dpr);
  assert.equal(report.init.surface.width,1000*dpr);
  assert.equal(report.init.surface.height,800*dpr);
  assert.equal(report.init.resources,2);

  for(let pass=0;pass<repeats;++pass){
    if(pass) await page.evaluate(async()=>{await resetCamera();await waitReady();});
    await page.waitForTimeout(idleBeforeZoomMs);
    const shots=[];
    let inflight=[];
    const frame=({data,metadata,sessionId})=>{
      inflight.push(cdp.send('Page.screencastFrameAck',{sessionId}));
      const raw=Buffer.from(data,'base64');
      const index=shots.length;
      shots.push({timestampMs:metadata.timestamp*1000,sha256:sha(raw),index});
      inflight.push(fs.writeFile(path.join(out,`frame-${pass}-${index}.png`),raw));
    };
    cdp.on('Page.screencastFrame',frame);
    await cdp.send('Page.startScreencast',{format:'png',maxWidth:240,maxHeight:192,everyNthFrame:1});
    for(let n=0;n<80&&!shots.length;++n)await page.waitForTimeout(25);
    assert(shots.length,'no baseline compositor sample');
    const row=await page.evaluate(async({gesture,duration})=>{
      const now=()=>performance.timeOrigin+performance.now();
      const baseline=sdk.readState(),initial=anchors.readTransform();
      if(!same(initial,baseline.camera))throw Error('unqualified initial view');
      const rafs=[],inputs=[],sleep=ms=>new Promise(r=>setTimeout(r,ms));
      let recording=true, last;
      const sample=()=>{
        const v=anchors.readTransform();
        rafs.push({t:now(),view:v});
        if(recording)requestAnimationFrame(sample);
      };
      requestAnimationFrame(sample);
      const begin=now();
      for(let i=0;i<6;i++){
        if(i)await sleep(Math.max(0,begin+40*i-now()));
        const t=now();
        sdk.canvas.dispatchEvent(new WheelEvent('wheel',{bubbles:true,cancelable:true,clientX:500,clientY:400,
          ctrlKey:gesture!=='pan',deltaX:gesture==='pan'?24:0,deltaY:gesture==='pan'?12:gesture==='zoomOut'?16:-16}));
        last=sdk.readState();
        inputs.push({t,done:now(),camera:last.camera});
      }
      await sleep(duration);
      recording=false;
      const end=sdk.readState();
      return {initial,begin,inputs,rafs,finalView:anchors.readTransform(),finalCamera:end.camera,unchanged:end.generation===baseline.generation&&end.objects===42,errors:window.errors||[]};
    },{gesture,duration});
    await cdp.send('Page.stopScreencast');
    cdp.off('Page.screencastFrame',frame);
    await Promise.all(inflight);
    assert(row.unchanged);
    assert.deepEqual(row.errors,[]);
    report.runs.push({...row,shots});
    console.log('pass',pass,shots.length,'compositor samples');
    await fs.writeFile(path.join(out,'probe.json'),JSON.stringify(report));
  }
  await page.evaluate(()=>sdk.close());
  assert.deepEqual(errors,[]);
} finally {await browser.close();}

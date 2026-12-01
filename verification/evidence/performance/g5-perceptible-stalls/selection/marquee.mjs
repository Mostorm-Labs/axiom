import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {gunzipSync} from 'node:zlib';
import {createHash} from 'node:crypto';
import {pathToFileURL} from 'node:url';
const {chromium}=await import(pathToFileURL(process.env.PLAYWRIGHT_ENTRY));
const [url,fixtureDir,size,n,output]=process.argv.slice(2);
const extents={small:[84,5],medium:[84,30],large:[132,66]};
assert(Object.hasOwn(extents,size) && Number.isInteger(Number(n)) && Number(n)>0);
const meta=JSON.parse(await fs.readFile(path.join(fixtureDir,'fixture.json')));
const bytes=gunzipSync(await fs.readFile(path.join(fixtureDir,'fixture.axsnap.gz')));
assert.equal(createHash('sha256').update(bytes).digest('hex'),meta.snapshot_sha256);
const {documentRevision,recoveryFrontier,checkpointDigest,resourceBinding}=meta;
const browser=await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE,headless:true,
  args:['--no-proxy-server','--use-angle=metal','--disable-renderer-backgrounding','--disable-background-timer-throttling']});
const checkOverlay = process.env.CHECK_OVERLAY === '1';
const report={bridgeTiming:checkOverlay||process.env.TRACE_BRIDGE==='1',warmRepeat:process.env.WARM_REPEAT==='1',revision:process.env.AXIOM_EXPECTED_REVISION||'39259d71d20b1048e0e4d86ccda1aa2a4b350abf',browser:browser.version(),fixture:meta.snapshot_sha256,size,rows:[]};
try {
  for(let i=0;i<Number(n);i++){
    const ctx=await browser.newContext({viewport:{width:1000,height:650},deviceScaleFactor:2,ignoreHTTPSErrors:true});
    const page=await ctx.newPage(),errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    await page.route(url,async route=>{
      const res=await route.fetch(),src=await res.text(),bind='sdk = await createRuntime({',anchor='const anchors = createAnchorLayer({runtime: sdk});';
      assert(src.includes(bind)&&src.includes(anchor));
      const restored='documentId:'+JSON.stringify(meta.documentId)+',restore:{bytes:Uint8Array.from(atob('+JSON.stringify(bytes.toString('base64'))+'),c=>c.charCodeAt(0)),metadata:'+JSON.stringify({documentRevision,recoveryFrontier,checkpointDigest,resourceBinding})+'},';
      await route.fulfill({response:res,body:src.replace(bind,bind+restored).replace(anchor,anchor+'window.probe={sdk,anchors};')});
    });
    if(report.bridgeTiming) await page.route(new URL('axiom.mjs',url).href,async route=>{
      const res=await route.fetch(),src=await res.text();
      const call='const result = JSON.parse(module.UTF8ToString(module._axiom_js_call(input, data, bytes?.length || 0)));';
      assert(src.includes(call));
      await route.fulfill({response:res,body:src.replace(call,'trace.inUp=(command==="pointer"&&args.phase===2);const start=performance.now();'+call+'trace.inUp=false;'+
        'if(window.trace && performance.now()-start >= 8) trace.calls.push({command,phase:args.phase,start,end:performance.now()});')});
    });
    await page.addInitScript(()=>{
      window.trace={raf:[],tasks:[],inputs:[],status:[],calls:[],previewDuringUp:[]};
      const raf=()=>{trace.raf.push(performance.now());requestAnimationFrame(raf);};requestAnimationFrame(raf);
      new PerformanceObserver(list=>{for(const e of list.getEntries())trace.tasks.push([e.startTime,e.duration]);}).observe({type:'longtask'});
      addEventListener('pointerup',e=>{
        if(e.isTrusted)trace.inputs.push(performance.now());
      },true);
      addEventListener('DOMContentLoaded',()=>{
        const status=document.getElementById('status');
        new MutationObserver(()=>trace.status.push([performance.now(),status.textContent])).observe(status,{childList:true,subtree:true,characterData:true});
      });
    });
    if(report.bridgeTiming) await page.addInitScript(()=>{
      const proto=WebGL2RenderingContext.prototype;
      for(const name of ['flush','finish','getParameter','clientWaitSync','readPixels','deleteTexture','fenceSync','getBufferSubData','clear','clearBufferfv','drawElements','drawArrays','blitFramebuffer']){
        const original=proto[name];
        proto[name]=function(...args){
          if(!window.trace?.inUp)return original.apply(this,args);
          if(this.canvas.id.endsWith('-preview'))trace.previewDuringUp.push(name);
          const at=performance.now(),result=original.apply(this,args),ms=performance.now()-at;
          if(ms>=5)(trace.slowGL??=[]).push({name,ms,parameter:name==='getParameter'?args[0]:undefined,plane:this.canvas.id.split('-').at(-1),stack:new Error().stack});
          return result;
        };
      }
    });
    await page.goto(url);
    await page.locator('#tools[aria-busy="false"]').waitFor({timeout:45000});
    const initial=await page.evaluate(async()=>{
      const {sdk,anchors}=probe;
      const build=sdk.readBuildInfo(),state=sdk.readState();
      await sdk.selectTool('select');await sdk.setSelectionMode('rectangle');
      const m=anchors.readTransform();await sdk.panBy(m[4]-205,m[5]-220);
      return {build,objects:state.objects,camera:state.camera};
    });
    assert.equal(initial.build.sourceRevision,report.revision);
    assert.equal(initial.build.dirty,process.env.AXIOM_EXPECT_DIRTY === '1');
    await page.waitForFunction(()=>Math.abs(probe.anchors.readTransform()?.[4]-205)<1);
    await page.waitForTimeout(350);
    for(let attempt=1; attempt<=(report.warmRepeat?2:1); attempt++){
      const area = attempt === 1 ? size : (size === 'medium' ? 'large' : 'medium');
      const expected = {small:11,medium:55,large:187}[area];
      const coords=await page.evaluate(extent=>{
        const {sdk,anchors}=probe,m=anchors.readTransform(),rect=sdk.canvas.getBoundingClientRect();
        const toScreen=(x,y)=>[rect.x+m[0]*x+m[2]*y+m[4],rect.y+m[1]*x+m[3]*y+m[5]];
        const start=toScreen(-10,-10),end=toScreen(...extent);
        return {start,end,unobstructed:[start,end].every(xy=>document.elementFromPoint(...xy)===sdk.canvas)};
      },extents[area]);
      assert(coords.unobstructed,JSON.stringify(coords));
      await page.evaluate(()=>{trace.slowGL=[];trace.previewDuringUp=[];});
      await page.mouse.move(...coords.start);await page.mouse.down();
      await page.mouse.move(...coords.end,{steps:12});await page.waitForTimeout(80);
      const previewHidden = await page.evaluate(()=>
        getComputedStyle(document.querySelector('#canvas canvas[id$="-preview"]')).visibility==='hidden');
      await page.mouse.up();
      await page.waitForFunction(prefix=>document.querySelector('#status').textContent.startsWith(prefix),initial.objects+' objects · '+expected+' selected',{timeout:12000});
      // Give the browser a paint opportunity before any observer reads SDK state.
      await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
      await page.waitForTimeout(100);
      const traces=await page.evaluate(()=>{
        const {sdk}=probe,s=sdk.readState();
        return {...trace,objects:s.objects,selected:s.selected.length,generation:s.generation};
      });
      const {inputs,raf,status,tasks,calls,selected}=traces;
      assert.equal(selected,expected);
      assert(inputs.length>=1);
      const up=inputs.at(-1);
      const change=status.find(([t,s])=>t>=up&&s.startsWith(initial.objects+' objects · '+selected+' selected'));
      assert(change,JSON.stringify(status));
      const end=raf.find(t=>t>=change[0]);assert(end);
      const gaps=raf.slice(1).map((t,i)=>[raf[i],t]).filter(([a,b])=>a<end&&b>up);
      const selection={inputToDomMs:change[0]-up,inputToNextRafMs:end-up,previewHidden,
        previewDuringUp:traces.previewDuringUp,
        nearbyRafMs:raf.filter(t=>t>=up-600&&t<=end+100).map(t=>t-up),
        maxRafGapMs:Math.max(...gaps.map(([a,b])=>b-a)),longTasksMs:tasks.filter(([t,d])=>t<end&&t+d>up).map(x=>x[1]),
        slowGL:traces.slowGL??[],slowBridgeCalls:calls.filter(c=>c.start<end&&c.end>up).map(c=>({command:c.command,phase:c.phase,duration:c.end-c.start}))};
      report.rows.push({initial,attempt,area,coords,selection,selected,objects:traces.objects,errors});
      assert.equal(traces.objects,initial.objects);assert.deepEqual(errors,[]);
      console.log(i,selected,JSON.stringify(selection));
      await fs.writeFile(output,JSON.stringify(report,null,2)+'\n');
      if(checkOverlay){
        assert(previewHidden,'the marquee should be drawn on the canonical target');
        assert.deepEqual(traces.previewDuringUp,[],'marquee Up must not submit work to the hidden preview canvas');
        assert(!selection.slowBridgeCalls.some(call => call.command === 'pointer' && call.phase === 2 && call.duration >= 50),
          'marquee Up must return without blocking the input thread');
        assert(selection.inputToDomMs < 200, 'the selection UI must update promptly after marquee Up');
      }
    }
    await ctx.close();
  }
}finally{await browser.close();}

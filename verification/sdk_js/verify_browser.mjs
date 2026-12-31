import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import http from 'node:http';
import os from 'node:os';
import {createHash} from 'node:crypto';
import {launchChrome} from '../../tools/release/chrome_probe.mjs';
import {stageWebConsumer} from './web_consumer_files.mjs';
import {createStartupProgressFixture} from './startup_progress_fixture.mjs';
import {verifyPointerCapture} from './pointer_capture_browser.mjs';
import {createManagedFontFixture} from './managed_font_fixture.mjs';
const root=await fs.mkdtemp(path.join(os.tmpdir(),'axiom-js-sdk-'));
const profile=path.join(root,'profile'), files=path.join(root,'consumer');
let browser,server,socket;let failure;let observation;
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
try {
  await stageWebConsumer(process.argv[2], files);
  const mode = process.argv[5];
  const framesOnly = mode === 'frames', controllerOnly = mode === 'controller', workerOnly = mode === 'cpu-worker';
  const startupOnly = mode === 'startup-progress', fontsOnly = mode === 'fonts';
  const pointerOnly = mode === 'pointer-capture', managedOnly = mode === 'managed-fonts';
  const programmaticOnly = mode === 'programmatic-ink';
  const overlayOnly = mode === 'overlay-bounds' || mode === 'overlay-bounds-dpr2' || mode === 'overlay-contours' || mode === 'overlay-contours-dpr2' || mode === 'overlay-layout' || mode === 'overlay-layout-dpr2' || mode === 'overlay-layout-dpr-change';
  const overlayDemo = mode === 'overlay-demo';
  const overlayPerf = mode === 'overlay-performance';
  const startupFixture = startupOnly ? createStartupProgressFixture(await fs.readFile(path.join(files, 'axiom.wasm'))) : null;
  const fontFixture = managedOnly ? createManagedFontFixture(
    await fs.readFile(path.join(files,'fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf')),
    await fs.readFile(path.join(files,'fonts/Xiaolai/Xiaolai-Regular.ttf'))) : null;
  if (managedOnly)
    await fs.copyFile(new URL('./font-legacy-1.6.0.json',import.meta.url),path.join(files,'font-legacy-1.6.0.json'));
  const entry = {
    'startup-progress': './startup_progress.html',
    fonts: './external-fonts.html',
    'managed-fonts': './managed-fonts.html',
    'cpu-worker': './cpu_worker.html',
    controller: '../sdk_controller/browser.html',
    frames: './frame_handoff.html',
    'pointer-capture': './pointer_capture.html',
    'programmatic-ink': './programmatic_ink.html',
    'overlay-bounds': './overlay_bounds.html',
    'overlay-bounds-dpr2': './overlay_bounds.html',
    'overlay-contours': './overlay_contours.html',
    'overlay-contours-dpr2': './overlay_contours.html',
    'overlay-layout': './overlay_layout.html',
    'overlay-layout-dpr2': './overlay_layout.html',
    'overlay-layout-dpr-change': './overlay_layout.html',
    'overlay-demo': '../../demos/web/overlay.html',
    'overlay-performance': './overlay_performance.html',
  }[mode] ?? './browser.html';
  await fs.copyFile(new URL(entry, import.meta.url), path.join(files, 'index.html'));
  if(programmaticOnly && process.env.AXIOM_193_AXIS_BUNDLE)
    await fs.copyFile(process.env.AXIOM_193_AXIS_BUNDLE,path.join(files,'axis-probe.mjs'));
  if(programmaticOnly)
    await fs.copyFile(new URL('../../docs/planning/sdk/examples/scene-json-194-flow.json',import.meta.url),path.join(files,'scene-example.json'));
  await fs.copyFile(new URL('./frame_handoff.html',import.meta.url),path.join(files,'frame_handoff.html'));
  await fs.copyFile(new URL('./shell_axis.html',import.meta.url),path.join(files,'shell_axis.html'));
  await fs.copyFile(new URL('./pointer_capture.html',import.meta.url),path.join(files,'pointer_capture.html'));
  server=http.createServer(async(req,res)=>{try{const url=new URL(req.url,'http://localhost');
    if(startupFixture?.serve(url,res,req) || fontFixture?.serve(url,res))return;
    const pathname=url.pathname.replace(/^\/(startup|managed)\/[a-z-]+\//,'/');
    const p=path.resolve(files,'.'+pathname.replace(/\/$/,'/index.html'));
    if(!p.startsWith(files+path.sep))throw Error('path');
    if(pathname!==url.pathname)res.setHeader('Access-Control-Allow-Origin','*');
    res.setHeader('Content-Type',p.endsWith('.wasm')?'application/wasm':p.endsWith('.mjs')?'text/javascript':p.endsWith('.html')?'text/html':'application/octet-stream');res.end(await fs.readFile(p));
  }catch{res.statusCode=404;res.end();}});await new Promise(r=>server.listen(0,'127.0.0.1',r));
  const started=await launchChrome(process.argv[3],profile);browser=started.browser;const port=started.port;
  const page=await fetch(`http://127.0.0.1:${port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
  socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((r,j)=>{socket.addEventListener('open',r,{once:true});socket.addEventListener('error',j,{once:true});});
  let serial=0;const pending=new Map(),errors=[],consoleErrors=[],gcResults=[];
  socket.addEventListener('message',e=>{const m=JSON.parse(e.data);if(m.id){const p=pending.get(m.id);if(!p)return;pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(JSON.stringify(m.error))):p.resolve(m.result);}else if(m.method==='Runtime.exceptionThrown')errors.push(m.params);else if(m.method==='Runtime.consoleAPICalled'&&m.params.type==='error'){
    const line=m.params.args.map(a=>a.value??a.description).join(' ');consoleErrors.push(line);
    if(overlayPerf && line.startsWith('AXIOM_OVERLAY_GC ')) {
      const phase=line.slice('AXIOM_OVERLAY_GC '.length);
      send('HeapProfiler.collectGarbage').then(()=>send('Runtime.getHeapUsage')).then(value=>gcResults.push({phase,...value}),error=>gcResults.push({phase,error:String(error)}));
    }
  }});
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++serial;const timer=setTimeout(()=>{pending.delete(id);reject(Error(`CDP timeout: ${method}`));},method==='Page.navigate'?120000:90000);pending.set(id,{resolve,reject,timer});socket.send(JSON.stringify({id,method,params}));});
  // Browser.close may tear down this target socket before its response arrives.
  // Prove real process termination instead of waiting for a vanished transport.
  const closeBrowser=()=>new Promise((resolve,reject)=>{
    const done=(code,signal)=>{clearTimeout(timer);observation.browserExit={code,signal};code===0&&!signal?resolve():reject(Error(`Chrome exit: ${code}/${signal}`));};
    const timer=setTimeout(()=>{browser.removeListener('exit',done);reject(Error('Chrome exit timeout'));},30000);
    if(browser.exitCode!==null||browser.signalCode!==null){done(browser.exitCode,browser.signalCode);return;}
    browser.once('exit',done);socket.send(JSON.stringify({id:++serial,method:'Browser.close',params:{}}));
  });
  const browserVersion=await send('Browser.getVersion');
  observation={consumer:files,exceptions:errors,consoleErrors,browserVersion,startup:started.diagnostics()};
  await send('Runtime.enable');await send('Page.enable');
  if(programmaticOnly)await send('Emulation.setDeviceMetricsOverride',{width:900,height:700,deviceScaleFactor:1,mobile:false});
  if(mode==='overlay-bounds-dpr2'||mode==='overlay-contours-dpr2'||mode==='overlay-layout-dpr2')await send('Emulation.setDeviceMetricsOverride',{width:1200,height:800,deviceScaleFactor:2,mobile:false});
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/${programmaticOnly&&process.env.AXIOM_193_AXIS_BUNDLE?'?axis=1':mode==='overlay-layout-dpr-change'?'?dprChange=1':''}`});
  if(mode==='overlay-layout-dpr-change') {
    let ready=false;
    for(let i=0;i<600;i++) {
      const r=await send('Runtime.evaluate',{expression:'globalThis.overlayDprReady===true',returnByValue:true});
      if(r.result.value){ready=true;break;}await delay(100);
    }
    if(!ready)throw Error('overlay DPR-change fixture did not become ready');
    await send('Emulation.setDeviceMetricsOverride',{width:1200,height:800,deviceScaleFactor:2,mobile:false});
    // CDP's device-scale emulation does not emit the native display-change
    // notification on all headless platforms; simulate the window event.
    await send('Runtime.evaluate',{expression:"window.dispatchEvent(new Event('resize'))"});
  }
  let result;
  if(pointerOnly) result=await verifyPointerCapture(send);
  else if(overlayDemo) {
    for(let i=0;i<300;i++) {
      const r=await send('Runtime.evaluate',{expression:`document.getElementById('status')?.textContent`,returnByValue:true});
      if(r.result.value?.startsWith('Ready.')) {result={status:'PASS',results:['offline overlay demo initialized']};break;}
      await delay(100);
    }
  }
  else for(let i=0;i<(overlayPerf?6000:900);i++) {const r=await send('Runtime.evaluate',{expression:`document.getElementById('result')?.textContent`,returnByValue:true});
    if(r.result.value && r.result.value!=='PENDING'){result=JSON.parse(r.result.value);break;}await delay(100);}
  const hashes={};for(const name of ['axiom.mjs','axiom.d.mts','internal/axiom.mjs','axiom.wasm','pointer_input.mjs','text_input.mjs'])hashes[name]=createHash('sha256').update(await fs.readFile(path.join(files,name))).digest('hex');
  observation={consumer:files,result,exceptions:errors,consoleErrors,browserVersion,startup:started.diagnostics(),mode:programmaticOnly?'headless Chrome/WebGL2; SDK programmatic commands':'headless Chrome/WebGL2; CDP and synthetic DOM input',files:hashes};
  if(overlayPerf)observation.gcResults=gcResults;
  if(startupFixture)observation.wasmRequests=startupFixture.requests;
  if (fontFixture) observation.fontRequests = fontFixture.requests;
  console.log(JSON.stringify(observation));
  const validFrames=value=>value?.status==='PASS'&&['pending-input','no-duplicate-completion','pending-resize','native-loss-before-dom','context-recovery','short-stroke-pinch','superseded-preview-fence'].every(id=>value.scenarios?.includes(id))&&value.delayed>0;
  const minimumChecks = overlayDemo || overlayPerf ? 1 : overlayOnly ? 8 : programmaticOnly ? 14 : startupOnly ? 30 : managedOnly ? 25 : fontsOnly ? 10 : workerOnly ? 18 : controllerOnly ? 15 : pointerOnly ? 2 : 40;
  const passedChecks = framesOnly ? validFrames(result) : result?.results?.length >= minimumChecks;
  if(result?.status!=='PASS'||!Array.isArray(result.results)||!passedChecks||errors.length)throw Error('JS SDK browser acceptance failed'+(result?.error?': '+result.error:''));
  if(!fontsOnly&&!managedOnly&&!framesOnly&&process.env.AXIOM_EXPECTED_REVISION&&(result.buildInfo?.sourceRevision!==process.env.AXIOM_EXPECTED_REVISION||result.buildInfo?.dirty))throw Error('JS engine is not the frozen clean release revision');
  if(startupOnly){
    for(const scenario of ['identity','gzip','brotli','gzip-unmatched','chunked-gzip','cache','cross-origin','cross-origin-matched','cross-origin-tao','cross-origin-tao-cache','initialization','legacy','parallel-a','parallel-b','listener-error'])
      assert.equal(startupFixture.requests[scenario],1,scenario+' only requests the main WASM once');
    assert.equal(startupFixture.requests.revalidate,2,'revalidate hits server once for 200 and once for 304');
    assert.equal(startupFixture.revalidated.revalidate,1,'revalidate serves 304 Not Modified on second request');
    assert.equal(startupFixture.requests['parallel-same'],2,'two parallel startups on same URL each fetch once');
    assert.equal(startupFixture.requests.retry,2,'one fallback request recovers an interrupted transfer');
    await closeBrowser();
  }else if(managedOnly){
    const noto = 'noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf';
    const xiaolai = 'Xiaolai/Xiaolai-Regular.ttf';
    assert.deepEqual(fontFixture.requests, {
      ['progress/'+noto]:1, ['legacy-snapshot/'+noto]:1, ['legacy-log/'+noto]:1,
      ['retry/'+noto]:3, ['batch/'+noto]:2, ['controller/'+xiaolai]:1,
    }, 'Managed loads only request the needed files and reuse verified bytes');
    await closeBrowser();
  }else if(fontsOnly||framesOnly||controllerOnly||workerOnly||pointerOnly||programmaticOnly||overlayOnly||overlayDemo||overlayPerf){
    if(programmaticOnly && process.env.AXIOM_193_SCREENSHOT){
      const shot=await send('Page.captureScreenshot',{format:'png',clip:{x:8,y:8,width:400,height:300,scale:1}});
      await fs.writeFile(process.env.AXIOM_193_SCREENSHOT,Buffer.from(shot.data,'base64'));
    }
    if(programmaticOnly && process.env.AXIOM_193_FLOW_SCREENSHOT){
      const shot=await send('Page.captureScreenshot',{format:'png',clip:{x:420,y:8,width:400,height:200,scale:1}});
      await fs.writeFile(process.env.AXIOM_193_FLOW_SCREENSHOT,Buffer.from(shot.data,'base64'));
    }
    await closeBrowser();
  }
  else {
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/frame_handoff.html`});
  let handoff;
  for(let i=0;i<900;i++){const r=await send('Runtime.evaluate',{expression:`document.getElementById('result')?.textContent`,returnByValue:true});if(r.result.value&&r.result.value!=='PENDING'){handoff=JSON.parse(r.result.value);break;}await delay(100);}
  observation.frameRegression=handoff;
  console.log(JSON.stringify({frameRegression:handoff}));
  if(!validFrames(handoff))throw Error('JS SDK frame handoff regression failed');
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/shell_axis.html`});
  let bridge;
  for(let i=0;i<900;i++){const r=await send('Runtime.evaluate',{expression:`document.getElementById('result')?.textContent`,returnByValue:true});if(r.result.value&&r.result.value!=='PENDING'){bridge=JSON.parse(r.result.value);break;}await delay(100);}
  observation.shellAxis=bridge;
  console.log(JSON.stringify({shellAxis:bridge}));
  if(bridge?.status!=='PASS'||bridge.results?.length<10||bridge.errors?.length)throw Error('Shell/Axis SDK acceptance failed');
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/pointer_capture.html`});
  observation.pointerCapture=await verifyPointerCapture(send);
  console.log(JSON.stringify({pointerCapture:observation.pointerCapture}));
  await send('Emulation.setDeviceMetricsOverride',{width:1280,height:900,deviceScaleFactor:1,mobile:false});
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/example.html`});
  const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
  const until=async(expression,label)=>{for(let i=0;i<300;i++){if(await evaluate(expression))return;await delay(50);}throw Error('Example timeout: '+label);};
  const rectangleButton = `document.querySelector('#shape-options [data-tool="shape:0"]')`;
  await until(`document.querySelector('#tools[aria-busy="false"]') &&
    document.getElementById('status').dataset.objects==='0'`,'ready drawing toolbar');
  await evaluate(`document.getElementById('shape-tool').click()`);
  await until(`${rectangleButton}?.getClientRects().length>0`,'visible rectangle choice');
  await evaluate(`${rectangleButton}.click()`);
  await until(`document.getElementById('shape-tool').getAttribute('aria-pressed')==='true' &&
    ${rectangleButton}.getAttribute('aria-pressed')==='true'`,'tool receipt');
  const point=await evaluate(`(()=>{const r=document.getElementById('canvas').getBoundingClientRect();return {x:r.left+60,y:r.top+180}})()`);
  await send('Input.dispatchMouseEvent',{type:'mousePressed',...point,button:'left',buttons:1,clickCount:1});
  await send('Input.dispatchMouseEvent',{type:'mouseMoved',x:point.x+100,y:point.y+70,button:'left',buttons:1});
  await send('Input.dispatchMouseEvent',{type:'mouseReleased',x:point.x+100,y:point.y+70,button:'left',buttons:0,clickCount:1});
  await until(`document.getElementById('status').dataset.objects==='1'`,'rectangle');
  await until(`(()=>{const c=document.querySelector('#canvas canvas'),g=c.getContext('webgl2'),p=new Uint8Array(4),f=g.getParameter(g.FRAMEBUFFER_BINDING);g.bindFramebuffer(g.FRAMEBUFFER,null);g.readPixels(90,c.height-210,1,1,g.RGBA,g.UNSIGNED_BYTE,p);g.bindFramebuffer(g.FRAMEBUFFER,f);return p[2]>p[0]+20&&p[3]>0})()`,'visible rectangle');
  observation.example={versionTitle:await evaluate(`document.title`),status:await evaluate(`document.getElementById('status').textContent`),toolIndicated:true,visibleRectangle:true,input:'Chrome CDP mouse'};
  const pickers = await evaluate(`['text-font','table-cell-font'].map(id =>
    [...document.getElementById(id).options].filter(option=>!option.disabled).map(option=>option.textContent))`);
  observation.example.fontChoices = pickers;
  if(JSON.stringify(pickers)!==JSON.stringify(Array.from({length:2},()=>['Noto Sans CJK SC','NearHub 手绘'])))
    throw Error('Demo text and table must offer SC and NearHub handwriting');
  await evaluate(`document.querySelector('[data-tool="tool:4"]').click()`);
  await until(`document.querySelector('[data-tool="tool:4"]').getAttribute('aria-pressed')==='true'`,'text tool');
  const textPoint=await evaluate(`(()=>{const r=document.getElementById('canvas').getBoundingClientRect();return {x:r.left+220,y:r.top+310}})()`);
  await send('Input.dispatchMouseEvent',{type:'mousePressed',...textPoint,button:'left',buttons:1,clickCount:1});
  await send('Input.dispatchMouseEvent',{type:'mouseReleased',...textPoint,button:'left',buttons:0,clickCount:1});
  await until(`document.activeElement.matches('#canvas textarea')`,'text editor focus');
  const settingsPoint=await evaluate(`(()=>{const r=document.getElementById('parameters-toggle').getBoundingClientRect();return {x:r.left+r.width/2,y:r.top+r.height/2}})()`);
  await send('Input.dispatchMouseEvent',{type:'mousePressed',...settingsPoint,button:'left',buttons:1,clickCount:1});
  await send('Input.dispatchMouseEvent',{type:'mouseReleased',...settingsPoint,button:'left',buttons:0,clickCount:1});
  const [notoId, handId] = await evaluate(`[...document.getElementById('text-font').options]
    .filter(option => !option.disabled).map(option => option.value)`);
  await until(`!document.getElementById('properties').hidden &&
    document.getElementById('text-font').value === ${JSON.stringify(notoId)}`,
    'Demo opens with the host-selected default font');
  const selectFont = async id => {
    const point = await evaluate(`(() => {
      const rect = document.getElementById('text-font').getBoundingClientRect();
      return {x:rect.left+rect.width/2,y:rect.top+rect.height/2};
    })()`);
    await send('Input.dispatchMouseEvent',{type:'mousePressed',...point,button:'left',buttons:1,clickCount:1});
    await send('Input.dispatchMouseEvent',{type:'mouseReleased',...point,button:'left',buttons:0,clickCount:1});
    await until(`document.activeElement.id==='text-font'`, 'font picker focus');
    // The native select popup handles keyboard input differently across Chrome hosts.
    await evaluate(`(() => {
      const picker = document.getElementById('text-font');
      picker.value = ${JSON.stringify(id)};
      picker.dispatchEvent(new Event('change', {bubbles:true}));
    })()`);
    await until(`document.activeElement.matches('#canvas textarea') &&
      document.getElementById('text-font').value===${JSON.stringify(id)} &&
      !document.getElementById('canvas').dataset.textError`,'font selection returns focus to the text editor');
  };
  await selectFont(handId);
  const mixedText = 'Canvas 123 简体繁體 日本語かな Übergröße';
  await send('Input.insertText',{text:mixedText});
  await until(`document.getElementById('status').dataset.objects==='2' &&
    document.getElementById('status').dataset.error==='false' && !document.getElementById('canvas').dataset.textError &&
    document.querySelector('#canvas textarea').value===${JSON.stringify(mixedText)} &&
    document.getElementById('text-font').value===${JSON.stringify(handId)}`,'mixed handwriting text');
  await selectFont(notoId);
  observation.example.fontSwitch = true;
  if(observation.example.versionTitle!==`Axiom SDK ${observation.result.buildInfo.sdkVersion}`)throw Error('Demo version title mismatch');
  if(errors.length)throw Error('Example exception');
  console.log(JSON.stringify({example:observation.example}));
  await closeBrowser();
  }
}catch(error){failure=error;console.error(error.stack||error);}
finally{socket?.close();browser?.kill();if(server)await new Promise(r=>server.close(r));
  if(process.argv[4]){const output=path.resolve(process.argv[4]);await fs.mkdir(path.dirname(output),{recursive:true});await fs.writeFile(output,JSON.stringify({command:process.argv,...observation,exitCode:failure?1:0,error:failure?String(failure):undefined},null,2)+'\n');}
  const safe=await fs.realpath(os.tmpdir()),actual=await fs.realpath(root);if(!actual.startsWith(safe+path.sep)||!path.basename(actual).startsWith('axiom-js-sdk-'))throw Error('unsafe temporary path');
  await fs.rm(root,{recursive:true,force:true,maxRetries:6,retryDelay:100});}
process.exitCode=failure?1:0;

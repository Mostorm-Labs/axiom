import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {mkdtemp,readFile,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHash} from 'node:crypto';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';
import {diagnostics,localPath} from './diagnostics.mjs';

const sdk=process.env.AXIOM_W1_WEB_SDK;
const chrome=process.env.AXIOM_W2_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const delay=ms=>new Promise(r=>setTimeout(r,ms));
const within=(promise,ms)=>new Promise(resolve=>{const timer=setTimeout(()=>resolve(false),ms);promise.then(()=>{clearTimeout(timer);resolve(true);});});
const shape=(id,x)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,x,30],width:100,height:70,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});

test('playground UI against isolated Chrome, real W1 SDK and WASM', {skip:!sdk&&'set AXIOM_W1_WEB_SDK',timeout:300000},async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w2-browser-'));let server,browser,socket,primaryError,serverClosed,failed=false;
  const trace=diagnostics();
  const life=(event,fields={})=>trace.add('lifecycle',{time:Date.now(),event,...fields});
  try {
    life('server_start');
    server=spawn(process.env.PYTHON||'python3',['-u','verification/web-cli/traced_server.py','--web-sdk',sdk,'--port','0','--shutdown-on-stdin'],{stdio:['pipe','pipe','pipe'],env:{...process.env,TMPDIR:root,TMP:root,TEMP:root}});
    serverClosed=new Promise(resolve=>server.once('close',()=>{life('server_pipes_closed');resolve();}));
    let stdout='',stderr='',serverError;server.on('error',error=>{serverError=error;life('server_spawn_error',{kind:error.code||'unknown'});});
    server.on('exit',(code,signal)=>life('server_exit',{code,signal}));server.stdin.on('error',error=>life('server_stdin_error',{kind:error.code||'unknown'}));
    server.stdout.on('data',x=>stdout=(stdout+x).slice(-8192));
    server.stderr.on('data',x=>{stderr+=x;if(stderr.length>32768){stderr=stderr.slice(-32768);life('server_stderr_truncated');}let end;while((end=stderr.indexOf('\n'))>=0){const line=stderr.slice(0,end);stderr=stderr.slice(end+1);if(line.startsWith('AXIOM_TRACE ')){try{trace.add('server',JSON.parse(line.slice(12)));}catch{life('server_trace_invalid');}}}});
    for(let i=0;i<300&&!stdout.includes('Open http');i++){if(serverError)throw serverError;if(server.exitCode!==null||server.signalCode!==null)throw Error('Server exited before readiness');await delay(100);}
    const origin=stdout.match(/http:\/\/127\.0\.0\.1:\d+/)?.[0];assert.ok(origin,'server did not announce readiness');life('server_ready');
    life('browser_start');
    const launched=await launchChrome(chrome,path.join(root,'profile'));browser=launched.browser;
    browser.on('exit',(code,signal)=>life('browser_exit',{code,signal}));
    const version=await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r=>r.json());
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let id=0;const pending=new Map(),sdkRequests=new Map(),sdkFailures=[];
    socket.onmessage=event=>{const m=JSON.parse(event.data);if(pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);clearTimeout(p.timer);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}
      else if(m.method==='Network.requestWillBeSent' && m.params.request.url.startsWith(origin+'/sdk/')) {const url=m.params.request.url,p=localPath(url,origin)??'<other>';sdkRequests.set(m.params.requestId,{url,path:p});trace.add('client',{time:Date.now(),event:'request',id:m.params.requestId,path:p,type:m.params.type});}
      else if(m.method==='Network.loadingFailed' && sdkRequests.has(m.params.requestId)) {const failure={path:sdkRequests.get(m.params.requestId).path,error:/^net::ERR_[A-Z0-9_]{1,64}$/.test(m.params.errorText)?m.params.errorText:'other'};if(sdkFailures.length<64)sdkFailures.push(failure);trace.add('failures',{time:Date.now(),event:'loading_failed',id:m.params.requestId,...failure});}
      else if(m.method==='Network.responseReceived' && sdkRequests.has(m.params.requestId)) {const response=m.params.response;const item={time:Date.now(),event:'response',id:m.params.requestId,path:sdkRequests.get(m.params.requestId).path,status:response.status,connectionId:response.connectionId,reused:response.connectionReused,protocol:response.protocol};trace.add('client',item);if(response.status>=400){const failure={path:item.path,status:item.status};if(sdkFailures.length<64)sdkFailures.push(failure);trace.add('failures',item);}}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;const timer=setTimeout(()=>{pending.delete(n);reject(Error(`CDP timeout: ${method}`));},90000);pending.set(n,{resolve,reject,timer});socket.send(JSON.stringify({id:n,method,params}));});
    const evalJs=async expression=>{const x=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(x.exceptionDetails)throw Error(JSON.stringify(x.exceptionDetails));return x.result.value;};
    life('sdk_load');await send('Page.enable');await send('Runtime.enable');await send('Network.enable');await send('Page.setDownloadBehavior',{behavior:'allow',downloadPath:root});await send('Page.navigate',{url:origin+'/'});
    for(let i=0;i<600;i++){const status=await evalJs("document.getElementById('status')?.textContent");if(status?.startsWith('Ready'))break;if(status?.includes('failed'))throw Error(await evalJs("document.getElementById('output').textContent"));await delay(100);}
    assert.match(await evalJs("document.getElementById('status').textContent"),/^Ready/,JSON.stringify(sdkFailures));
    life('interactions');
    await evalJs("document.getElementById('help').click()");assert.match(await evalJs("document.getElementById('output').textContent"),/One command per line/);
    await evalJs("document.getElementById('example').click()");assert.match(await evalJs("document.getElementById('input').value"),/select A/);
    await evalJs("(()=>{const i=document.getElementById('input');i.value='rea';i.dispatchEvent(new KeyboardEvent('keydown',{key:'Tab',bubbles:true,cancelable:true}))})()");assert.equal(await evalJs("document.getElementById('input').value"),'read ');
    const run=async text=>evalJs(`(async()=>{const out=document.getElementById('output');out.textContent='';document.getElementById('input').value=${JSON.stringify(text)};const b=document.getElementById('run');b.click();while(b.disabled)await new Promise(r=>setTimeout(r,20));return out.textContent})()`);
    assert.match(await run('select A\nread'),/LIVE_ACCESS_DENIED/);
    await evalJs("document.getElementById('a-read').click();document.getElementById('a-write').click()");
    const a=shape('10000000000000000000000000000001',40), b=shape('10000000000000000000000000000002',180);
    assert.match(await run(`targets\nselect A\ncapabilities\nread\npatch ${JSON.stringify([{action:'add',after:a}])}\nread\npreview`),/"status": "applied"/);
    const preview=await evalJs("(async()=>{const i=document.getElementById('preview');await i.decode();return {width:i.naturalWidth,height:i.naturalHeight}})()");assert.ok(preview.width>0&&preview.height>0);
    await evalJs("document.getElementById('b-read').click();document.getElementById('b-write').click()");
    assert.match(await run(`select B\nread\natomic ${JSON.stringify([{action:'add',after:b}])}\nread`),/"status": "applied"/);
    assert.match(await run(`import ${JSON.stringify({version:1,objects:[shape('10000000000000000000000000000005',300)]})}\nread`),/"status": "applied"/);
    await evalJs("(()=>{const i=document.getElementById('input');i.value='';i.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowUp',bubbles:true,cancelable:true}))})()");assert.match(await evalJs("document.getElementById('input').value"),/^import /);
    const aRead=await run('select A\nread');assert.match(aRead,new RegExp(a.id));assert.doesNotMatch(aRead,new RegExp(b.id));
    const conflict=await run(`patch ${JSON.stringify([{action:'remove',before:{...a,width:a.width+1}}])}\nread`);
    assert.match(conflict,/CONFLICT|LIVE_WRITE_OUTCOME_UNKNOWN/);assert.match(await run('patch []'),/READ_REQUIRED/);
    const badText={id:'10000000000000000000000000000004',kind:'text',transform:[1,0,0,1,20,180],content:'text',width:100,fontId:'99999999999999999999999999999999'};
    const partial=await run(`read\npatch ${JSON.stringify([{action:'add',after:shape('10000000000000000000000000000003',270)},{action:'add',after:badText}])}\nread`);
    assert.match(partial,/"status": "failed"/);assert.match(partial,/"remainingFrom": 2/);assert.match(await run('patch []'),/READ_REQUIRED/);
    assert.match(await run('read'),/10000000000000000000000000000003/);
    await evalJs("document.getElementById('a-write').click()");assert.match(await run('read\npatch []'),/LIVE_ACCESS_DENIED/);
    assert.match(await run('export scene\nexport png'),/"exported": "png"/);
    let json,png;for(let i=0;i<100;i++){try{json=await readFile(path.join(root,'axiom-scene.json'));png=await readFile(path.join(root,'axiom-board.png'));break;}catch{await delay(50);}}
    assert.ok(JSON.parse(json).objects.some(x=>x.id===a.id));assert.deepEqual([...png.subarray(0,8)],[137,80,78,71,13,10,26,10]);
    assert([...sdkRequests.values()].some(request=>request.url.endsWith('/axiom.wasm')),'expected a real SDK WASM request');
    assert.deepEqual(sdkFailures,[],'SDK module requests must not fail');
    console.log(JSON.stringify({browser:version.Browser,wasm:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex'),sdkRequests:sdkRequests.size,sdkFailures,preview,conflict:'LIVE_WRITE_OUTCOME_UNKNOWN',partial:'one applied; failed index 1; remainingFrom 2'}));
  } catch(error) { primaryError=error;failed=true; }
  finally {
    life('cleanup_start');
    const cleanup=async(name,fn)=>{try{await fn();life(name+'_complete');}catch(error){life(name+'_failed',{kind:error?.code||error?.name||'Error'});if(!failed){primaryError=error;failed=true;}}};
    await cleanup('browser_close',()=>closeBrowser(browser,socket));
    await cleanup('socket_close',async()=>socket?.close());
    await cleanup('server_close',async()=>{if(!server)return;const done=new Promise(resolve=>server.exitCode!==null||server.signalCode!==null||!server.pid?resolve():server.once('exit',resolve));if(server.pid&&server.exitCode===null&&server.signalCode===null){life('server_stdin_end');server.stdin.end('\n');}await within(done,5000);if(server.pid&&server.exitCode===null&&server.signalCode===null){life('server_kill');server.kill();await within(done,5000);if(server.exitCode===null&&server.signalCode===null)throw Error('Server did not exit during cleanup');}if(!await within(serverClosed,5000))throw Error('Server pipes did not close during cleanup');});
    await cleanup('temporary_remove',()=>rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250}));
    if(failed)console.error('AXIOM_WEB_CLI_DIAGNOSTICS '+trace.dump());
  }
  if(failed)throw primaryError;
});

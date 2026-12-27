import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdir,mkdtemp,readdir,readFile,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {decodeProjectBundle,openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';

const outputPath=process.env.AXIOM_W6_EXPORT, inputPath=process.env.AXIOM_W6_IMPORT;
const demo=process.env.AXIOM_W6_DEMO_URL,sdk=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const chrome=process.env.AXIOM_W6_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));

test('Web Demo opens an AXMB in a new board, edits and downloads a restorable copy', {skip:(!inputPath&&(!demo||(!sdk&&!outputPath)||!sample))&&'set W6 demo URL, Native SDK and project sample',timeout:180000},async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w6-demo-'));let browser,socket,host,controller;
  try {
    if(inputPath) {
      assert(!outputPath && sdk);
      const data=await readFile(inputPath);
      assert(data.length>24);
      const count=data.readUInt32LE(0);
      assert(count>2);
      host=await createHeadlessHost({library:path.join(sdk,'lib/axiom.framework/axiom')});
      controller=(await openProjectBundle(host,new Uint8Array(data.subarray(4)))).controller;
      assert.equal((await controller.readState()).objects,count);
      assert.equal((await controller.resources.list()).entries.length,3);
      return;
    }
    const downloads=path.join(root,'downloads');await mkdir(downloads);
    const started=await launchChrome(chrome,path.join(root,'profile'),['--ignore-certificate-errors']);browser=started.browser;
    const page=await fetch(`http://127.0.0.1:${started.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let sequence=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++sequence;pending.set(id,{resolve,reject});socket.send(JSON.stringify({id,method,params}));});
    const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('DOM.enable');
    await send('Emulation.setDeviceMetricsOverride',{width:1280,height:900,deviceScaleFactor:1,mobile:false});
    await send('Page.setDownloadBehavior',{behavior:'allow',downloadPath:downloads});
    await send('Page.navigate',{url:demo});
    for(let n=0;n<1600&&!await evaluate('Boolean(document.querySelector("#project-file")?.onchange)');n++)await delay(50);
    assert(await evaluate('Boolean(document.querySelector("#project-file")?.onchange)'),'Demo initialized');
    const tree=await send('DOM.getDocument');const input=await send('DOM.querySelector',{nodeId:tree.root.nodeId,selector:'#project-file'});
    const source=new Uint8Array(await readFile(sample)),bad=source.slice();bad[7]=2;
    const badPath=path.join(root,'version.axiom');await writeFile(badPath,bad);
    await send('DOM.setFileInputFiles',{nodeId:input.nodeId,files:[badPath]});
    for(let n=0;n<400&&!await evaluate(`document.querySelector('#diagnostic-status').dataset.error==='true'`);n++)await delay(50);
    assert.match(await evaluate(`document.querySelector('#diagnostic-status').textContent`),/PROJECT_VERSION_UNSUPPORTED/);
    assert.equal(await evaluate(`document.querySelector('#status').dataset.objects`),'0');
    assert.equal(await evaluate(`document.querySelectorAll('iframe.axiom-demo-board-frame').length`),0);
    const parsed=await decodeProjectBundle(source),encoder=new TextEncoder();
    const header=encoder.encode(JSON.stringify({...parsed.manifest,blobs:[]})),missing=new Uint8Array(20+header.length+parsed.snapshot.length),view=new DataView(missing.buffer);
    let at=0;const part=x=>{missing.set(x,at);at+=x.length},u32=x=>{view.setUint32(at,x);at+=4};
    part(encoder.encode('AXMB'));u32(1);u32(header.length);part(header);u32(parsed.snapshot.length);part(parsed.snapshot);u32(0);
    const missingPath=path.join(root,'missing.axiom');await writeFile(missingPath,missing);
    await send('DOM.setFileInputFiles',{nodeId:input.nodeId,files:[missingPath]});
    for(let n=0;n<1600&&!await evaluate(`document.querySelector('#diagnostic-status').textContent.includes('PROJECT_RESOURCE_MISSING')`);n++)await delay(50);
    assert.match(await evaluate(`document.querySelector('#diagnostic-status').textContent`),/PROJECT_RESOURCE_MISSING/);
    assert.equal(await evaluate(`document.querySelector('#status').dataset.objects`),'0');
    assert.equal(await evaluate(`document.querySelectorAll('iframe.axiom-demo-board-frame').length`),0);
    await send('DOM.setFileInputFiles',{nodeId:input.nodeId,files:[path.resolve(sample)]});
    const opened=`(()=>{const f=document.querySelector('iframe.axiom-demo-board-frame');const d=f?.contentDocument;return d?.querySelector('#diagnostic-status')?.textContent?.includes('工程已在新画板打开')||false})()`;
    for(let n=0;n<1600&&!await evaluate(opened);n++)await delay(50);
    assert(await evaluate(opened),await evaluate('document.querySelector("#diagnostic-status")?.textContent'));
    assert.equal(await evaluate(`document.querySelector('iframe.axiom-demo-board-frame').contentDocument.querySelector('#status').dataset.objects`),'2');
    assert.equal(await evaluate(`document.querySelector('#status').dataset.objects`),'0');
    await evaluate(`(()=>{const d=document.querySelector('iframe.axiom-demo-board-frame').contentDocument;d.querySelector('#properties-close').click();d.querySelector('#shape-tool').click()})()`);
    await delay(500);
    const bounds=await evaluate(`(()=>{const f=document.querySelector('iframe.axiom-demo-board-frame'),a=f.getBoundingClientRect(),c=f.contentDocument.querySelector('canvas').getBoundingClientRect();return {x:a.left+c.left+c.width*0.5,y:a.top+c.top+c.height*0.5}})()`);
    await send('Input.dispatchMouseEvent',{type:'mousePressed',x:bounds.x,y:bounds.y,button:'left',buttons:1,clickCount:1});
    for(let i=1;i<=8;i++)await send('Input.dispatchMouseEvent',{type:'mouseMoved',x:bounds.x+i*4,y:bounds.y+i*2,button:'left',buttons:1});
    await send('Input.dispatchMouseEvent',{type:'mouseReleased',x:bounds.x+32,y:bounds.y+16,button:'left',buttons:0,clickCount:1});
    for(let n=0;n<200&&await evaluate(`document.querySelector('iframe.axiom-demo-board-frame').contentDocument.querySelector('#status').dataset.objects`)==='2';n++)await delay(50);
    const count=Number(await evaluate(`document.querySelector('iframe.axiom-demo-board-frame').contentDocument.querySelector('#status').dataset.objects`));
    assert(count>2,'canvas edit committed');
    await evaluate(`document.querySelector('iframe.axiom-demo-board-frame').contentDocument.querySelector('#project-export').click()`);
    let output;for(let n=0;n<1600;n++){const names=await readdir(downloads);output=names.find(x=>x.endsWith('.axiom'));if(output)break;await delay(50);}assert(output,'project copy downloaded');
    const copy=new Uint8Array(await readFile(path.join(downloads,output)));
    if(outputPath) {
      assert(!sdk && Number.isSafeInteger(count));
      const header=Buffer.alloc(4);
      header.writeUInt32LE(count);
      await writeFile(outputPath,Buffer.concat([header,copy]),{flag:'wx'});
      return;
    }
    host=await createHeadlessHost({library:path.join(sdk,'lib/axiom.framework/axiom')});controller=(await openProjectBundle(host,copy)).controller;
    assert.equal((await controller.readState()).objects,count);
    assert.equal((await controller.resources.list()).entries.length,3);
  } finally {
    if(controller)await controller.close();if(host)await host.close().catch(()=>{});
    if(browser)await closeBrowser(browser,socket);socket?.close();await rm(root,{recursive:true,force:true});
  }
});

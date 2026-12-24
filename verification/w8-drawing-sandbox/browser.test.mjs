import test from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,rm,writeFile} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import path from 'node:path';
import {tmpdir} from 'node:os';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';

const sdk=process.env.AXIOM_W8_WEB_SDK;
const chrome=process.env.AXIOM_W8_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
test('bounded scripts on actual Web Runtime and AXMB reopen',{skip:!sdk&&'set AXIOM_W8_WEB_SDK',timeout:180000},async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w8-'));let browser,socket;
  const server=createServer(async(req,res)=>{try {
    const url=new URL(req.url,'http://localhost').pathname;let file,data;
    if((url==='/copy'||url==='/resource-copy') && req.method==='POST'){const chunks=[];let size=0;for await(const part of req){size+=part.length;if(size>128*1024*1024)throw Error('limit');chunks.push(part);}await writeFile(path.join(root,url.slice(1)+'.axiom'),Buffer.concat(chunks),{flag:'wx'});data='saved';}
    else if((url==='/copy'||url==='/resource-copy') && req.method==='GET') data=await readFile(path.join(root,url.slice(1)+'.axiom'));
    else if(url==='/'){res.setHeader('content-type','text/html');data='<!doctype html><div id="a" style="width:400px;height:400px"></div><div id="b" style="width:400px;height:400px"></div><div id="c" style="width:400px;height:400px"></div><div id="d" style="width:400px;height:400px"></div><div id="e" style="width:400px;height:400px"></div><script type="module" src="/page.mjs"></script>';}
    else if(url==='/fixture')file=new URL('../w6-project/fixtures/axis-web.axiom',import.meta.url);
    else if(url==='/font')file=new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url);
    else if(url==='/font-exc')file=new URL('../../assets/fonts/imported/Excalifont/Excalifont-Regular.ttf',import.meta.url);
    else if(url==='/page.mjs')file=new URL('./browser-page.mjs',import.meta.url);
    else if(url==='/project-bundle.mjs'||url==='/checkpoint.mjs')file=new URL('../../sdk/native/node'+url,import.meta.url);
    else if(url==='/sandbox/index.mjs'||url==='/sandbox/example.mjs')file=new URL('../../packages/axiom-drawing-sandbox/'+url.split('/').at(-1),import.meta.url);
    else if(url.startsWith('/sdk/')){file=path.resolve(sdk,'.'+url.slice(4));if(!file.startsWith(path.resolve(sdk)+path.sep))throw Error('path');}
    else throw Error('missing');
    if(file){res.setHeader('content-type',String(file).endsWith('.wasm')?'application/wasm':'text/javascript');data=await readFile(file);}res.end(data);
  }catch{res.writeHead(404);res.end();}});
  try {
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const launched=await launchChrome(chrome,path.join(root,'profile'));browser=launched.browser;
    const version=await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r=>r.json());
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let id=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;pending.set(n,{resolve,reject});socket.send(JSON.stringify({id:n,method,params}));});
    const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
    await send('Runtime.enable');await send('Page.enable');await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
    for(let i=0;i<400&&!await evaluate('Boolean(window.run)');i++)await new Promise(r=>setTimeout(r,25));
    const revision=execFileSync('git',['rev-parse','HEAD'],{encoding:'utf8'}).trim();
    assert(await evaluate('Boolean(window.run)'));const result=await evaluate(`window.run(${JSON.stringify(revision)})`);assert.equal(result.objects,4);
    console.log(JSON.stringify({browser:version.Browser,wasm:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex'),...result}));
  } finally {if(browser)await closeBrowser(browser,socket);socket?.close();await new Promise(resolve=>server.close(resolve));await rm(root,{recursive:true,force:true});}
});

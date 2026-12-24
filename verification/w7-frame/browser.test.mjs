import test from 'node:test';
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';
import {execFileSync} from 'node:child_process';

const web=process.env.AXIOM_W7_WEB_SDK;
test('real nested Sections, layout and project round trip', {skip:!web&&'set AXIOM_W7_WEB_SDK to matching build',timeout:180000},async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w7-'));let browser,socket;
  const server=createServer(async(req,res)=>{try {
    const route=new URL(req.url,'http://localhost').pathname;let file;
    if(route==='/saved.axiom' && req.method==='POST') {const parts=[];let total=0;for await(const part of req){total+=part.length;if(total>128*1024*1024)throw Error('too large');parts.push(part);}await writeFile(path.join(root,'saved.axiom'),Buffer.concat(parts),{flag:'wx'});res.end('ok');return;}
    if(route==='/')file=new URL('./browser.html',import.meta.url);
    else if(route==='/saved.axiom')file=path.join(root,'saved.axiom');
    else if(route==='/layout.mjs')file=new URL('../../tools/axiom-cli/layout/index.mjs',import.meta.url);
    else if(route==='/checkpoint.mjs')file=new URL('../../sdk/native/node/checkpoint.mjs',import.meta.url);
    else if(route==='/project-bundle.mjs')file=new URL('../../sdk/native/node/project-bundle.mjs',import.meta.url);
    else if(route.startsWith('/sdk/')){file=path.resolve(web,'.'+route.slice(4));if(!file.startsWith(path.resolve(web)+path.sep))throw Error('bad path');}
    else if(route.startsWith('/api/')){const dir=path.resolve(web,'../api');file=path.resolve(dir,'.'+route.slice(4));if(!file.startsWith(dir+path.sep))throw Error('bad path');}
    else throw Error('missing');
    const data=await readFile(file);const pathname=typeof file==='string'?file:file.pathname;
    res.setHeader('content-type',pathname.endsWith('.wasm')?'application/wasm':pathname.endsWith('.html')?'text/html':'text/javascript');res.end(data);
  }catch{res.writeHead(404);res.end();}});
  try {
    await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
    const launched=await launchChrome(process.env.AXIOM_W7_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',path.join(root,'profile'));browser=launched.browser;
    const page=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let serial=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
    const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++serial;pending.set(id,{resolve,reject});socket.send(JSON.stringify({id,method,params}));});
    const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(r.exceptionDetails.exception?.description||r.exceptionDetails.text);return r.result.value;};
    await send('Page.enable');await send('Runtime.enable');await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
    for(let i=0;i<400&&!await evaluate('Boolean(window.run)');i++)await new Promise(r=>setTimeout(r,25));
    assert(await evaluate('Boolean(window.run)'),'browser fixture failed to load');
    const result=await evaluate('window.run()');assert(result.png && result.projectHash);
    assert.equal(result.build.sourceRevision,execFileSync('git',['rev-parse','HEAD'],{encoding:'utf8'}).trim());
    assert.equal(result.build.dirty,false);console.log(JSON.stringify(result));
  } finally {if(browser)await closeBrowser(browser,socket);socket?.close();await new Promise(resolve=>server.close(resolve));await rm(root,{recursive:true,force:true});}
});

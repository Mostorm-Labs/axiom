import {createServer} from 'node:http';
import {mkdtemp, readFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';

// Ephemeral localhost test page; no fixture or credential is written to disk.
export async function withBrowser({sdk, agent, html}, callback) {
  if (!sdk || !path.isAbsolute(sdk) || (agent && !path.isAbsolute(agent))) throw Error('Absolute SDK and Agent paths required');
  const http = createServer(async (req, res) => {
    try {
      const pathname = new URL(req.url,'http://127.0.0.1').pathname;
      if(pathname==='/') { res.writeHead(200,{'content-type':'text/html'}); res.end(html); return; }
      if(pathname==='/agent.mjs' && agent) { res.writeHead(200,{'content-type':'text/javascript'}); res.end(await readFile(agent)); return; }
      if(!pathname.startsWith('/sdk/')) throw Error('not found');
      const file=path.resolve(sdk,'.'+pathname.slice('/sdk'.length));
      if(!file.startsWith(path.resolve(sdk)+path.sep)) throw Error('not found');
      const data=await readFile(file);
      res.writeHead(200,{'content-type':file.endsWith('.wasm')?'application/wasm':file.endsWith('.js')||file.endsWith('.mjs')?'text/javascript':'application/octet-stream'});res.end(data);
    } catch {res.writeHead(404);res.end();}
  });
  const profile=await mkdtemp(path.join(tmpdir(),'axiom-p0-e2e-browser-'));
  let browser,socket;
  try {
    await new Promise(resolve=>http.listen(0,'127.0.0.1',resolve));
    const origin=`http://127.0.0.1:${http.address().port}`;
    const started=await launchChrome(process.env.AXIOM_P0_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',profile);browser=started.browser;
    const version=await fetch(`http://127.0.0.1:${started.port}/json/version`).then(r=>r.json());
    const page=await fetch(`http://127.0.0.1:${started.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
    socket=new WebSocket(page.webSocketDebuggerUrl);
    await new Promise((resolve,reject)=>{socket.addEventListener('open',resolve,{once:true});socket.addEventListener('error',reject,{once:true});});
    let id=0;const pending=new Map();
    socket.addEventListener('message',event=>{const m=JSON.parse(event.data);if(m.id&&pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}});
    const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;pending.set(n,{resolve,reject});socket.send(JSON.stringify({id:n,method,params}));});
    const evaluate=async expression=>{const out=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(out.exceptionDetails)throw Error(out.exceptionDetails.text);return out.result.value;};
    await send('Runtime.enable');await send('Page.enable');await send('Page.navigate',{url:origin+'/'});
    for(let i=0;i<600;i++){if(await evaluate('Boolean(window.p0 || window.p0error)'))break;await new Promise(resolve=>setTimeout(resolve,100));}
    const failure=await evaluate('window.p0error || null');if(failure)throw Error(`browser initialization: ${failure}`);
    if(!await evaluate('Boolean(window.p0)'))throw Error('browser initialization timeout');
    return await callback({origin,evaluate,browserVersion:version.Browser});
  } finally {
    if(socket && socket.readyState!==WebSocket.CLOSED){let timer;const closed=new Promise(resolve=>socket.addEventListener('close',resolve,{once:true}));socket.close();await Promise.race([closed,new Promise(resolve=>{timer=setTimeout(resolve,2000);})]);clearTimeout(timer);}
    if(browser){const exited=new Promise(resolve=>browser.exitCode!==null?resolve():browser.once('exit',resolve));browser.kill();let timer;await Promise.race([exited,new Promise(resolve=>{timer=setTimeout(resolve,5000);})]);clearTimeout(timer);}
    await new Promise(resolve=>http.close(resolve));await rm(profile,{recursive:true,force:true,maxRetries:5,retryDelay:100});
  }
}

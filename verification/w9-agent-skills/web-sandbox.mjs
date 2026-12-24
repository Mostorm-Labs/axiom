// Reproduction host. W7 and W8 are loaded directly from this checkout.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {createServer} from 'node:http';
import {mkdir,readFile,realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {twoStep} from '../../skills/axiom-scene/templates/two-step.mjs';
import {authorizeProjectDirectory} from '../../sdk/native/node/project-files.mjs';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';
import {closeBrowser} from '../web-test-cleanup.mjs';

const web=process.env.AXIOM_W9_WEB_SDK;
if (!web||process.argv.length!==3) throw Error('Set AXIOM_W9_WEB_SDK and pass one fresh output directory');
const w8=fileURLToPath(new URL('../../packages/axiom-drawing-sandbox/',import.meta.url));
const w7=fileURLToPath(new URL('../../tools/axiom-cli/layout/',import.meta.url));
const root=path.resolve(process.argv[2]);await mkdir(root);
const directory=await realpath(root), files=await authorizeProjectDirectory(directory), sdk=await realpath(web), sandbox=await realpath(w8), layout=await realpath(w7);
const revision=execFileSync('git',['rev-parse','HEAD'],{encoding:'utf8'}).trim();
const sha=b=>createHash('sha256').update(b).digest('hex');
for(const name of ['index.mjs','example.mjs']) {
  const expected=execFileSync('git',['show',`${revision}:packages/axiom-drawing-sandbox/${name}`]);
  assert.deepEqual(await readFile(path.join(sandbox,name)),expected,'checkout W8 file identity '+name);
}
assert.deepEqual(await readFile(path.join(layout,'index.mjs')),
  execFileSync('git',['show',`${revision}:tools/axiom-cli/layout/index.mjs`]),'checkout W7 file identity');
const cases={calm:twoStep({style:'calm',first:'Discover',second:'Deliver'}),warm:twoStep({style:'warm',first:'Sketch',second:'Review'})};
const outputs=new Set(['calm.axiom','warm.axiom','calm-sandbox.png','warm-sandbox.png','calm-preview.png','warm-preview.png','calm-before-layout.png','warm-before-layout.png']);
const page=fileURLToPath(new URL('./web-sandbox-page.mjs',import.meta.url));
const native=fileURLToPath(new URL('../../sdk/native/node/',import.meta.url));
let browser,socket;
const server=createServer(async(req,res)=>{try {
  const route=new URL(req.url,'http://localhost').pathname;let data,source;
  if(route==='/') {res.setHeader('content-type','text/html');data='<!doctype html><div id="a" style="width:512px;height:512px"></div><div id="b" style="width:512px;height:512px"></div><script type="module" src="/page.mjs"></script>';}
  else if(route==='/page.mjs')source=page;
  else if(route==='/project-bundle.mjs'||route==='/checkpoint.mjs')source=path.join(native,route.slice(1));
  else if(route==='/sandbox/index.mjs'||route==='/sandbox/example.mjs')source=path.join(sandbox,path.basename(route));
  else if(route==='/layout/index.mjs')source=path.join(layout,'index.mjs');
  else if(route.startsWith('/sdk/')) {source=path.resolve(sdk,'.'+route.slice(4));if(!source.startsWith(sdk+path.sep))throw Error('path');}
  else if(route==='/case/calm'||route==='/case/warm') {res.setHeader('content-type','application/json');data=JSON.stringify(cases[route.split('/').at(-1)]);}
  else if(route.startsWith('/output/')) {
    const name=route.slice('/output/'.length);if(!outputs.has(name))throw Error('output');
    if(req.method==='POST') {
      const parts=[];let size=0;for await(const p of req){size+=p.length;if(size>32*1024*1024)throw Error('limit');parts.push(p);}
      const bytes=Buffer.concat(parts);
      if(name.endsWith('.axiom'))await files.create(name,new Uint8Array(bytes));
      else await writeFile(path.join(directory,name),bytes,{flag:'wx'});
      data='saved';
    } else if(req.method==='GET' && name.endsWith('.axiom'))data=(await files.read(name)).bytes;
    else throw Error('method');
  } else throw Error('route');
  if(source) {res.setHeader('content-type',source.endsWith('.wasm')?'application/wasm':source.endsWith('.mjs')?'text/javascript':'application/octet-stream');data=await readFile(source);}
  res.end(data);
} catch(error){res.writeHead(404);res.end(String(error.message));}});
try {
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  const chrome=process.env.AXIOM_W9_CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
  const launched=await launchChrome(chrome,path.join(directory,'profile'));browser=launched.browser;
  const version=await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r=>r.json());
  const tab=await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());
  socket=new WebSocket(tab.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
  let id=0;const pending=new Map();socket.onmessage=e=>{const m=JSON.parse(e.data),p=pending.get(m.id);if(p){pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);}};
  const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;pending.set(n,{resolve,reject});socket.send(JSON.stringify({id:n,method,params}));});
  const evaluate=async expression=>{const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(r.exceptionDetails)throw Error(JSON.stringify(r.exceptionDetails));return r.result.value;};
  await send('Runtime.enable');await send('Page.enable');await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
  for(let i=0;i<400&&!await evaluate('Boolean(window.run)');i++)await new Promise(r=>setTimeout(r,25));
  assert(await evaluate('Boolean(window.run)'),'page ready');
  const result=await evaluate(`window.run(${JSON.stringify(revision)})`);assert.equal(result.length,2);
  const evidence={revision,wasmSha256:sha(await readFile(path.join(sdk,'axiom.wasm'))),browser:version.Browser,cases:result,
    artifacts:Object.fromEntries(await Promise.all([...outputs].map(async name=>[name,sha(await readFile(path.join(directory,name)))])))};
  await writeFile(path.join(directory,'evidence.json'),JSON.stringify(evidence,null,2)+'\n',{flag:'wx'});
  console.log(JSON.stringify(evidence,null,2));
} finally {
  if(browser)await closeBrowser(browser,socket);
  socket?.close();await new Promise(resolve=>server.close(resolve));
}

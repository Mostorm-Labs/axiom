// Real public Web SDK/WASM baseline, intentionally independent of RPC/Agent.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {createServer} from 'node:http';
import {mkdtemp, readFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../packages/axiom-mcp/test/chrome-probe.mjs';

const sdk = process.env.AXIOM_P0_WEB_SDK, fixture = process.env.AXIOM_P0_LOCAL_FIXTURE;
if (!sdk || !fixture || !path.isAbsolute(sdk) || !path.isAbsolute(fixture)) throw Error('Set absolute AXIOM_P0_WEB_SDK and AXIOM_P0_LOCAL_FIXTURE');
const original = await readFile(fixture), scene = JSON.parse(original);
assert.equal(scene.objects.length, 325);
const wasmHash = createHash('sha256').update(await readFile(path.join(sdk, 'axiom.wasm'))).digest('hex');
const html = `<!doctype html><meta charset="utf-8"><div id="mount" style="width:1200px;height:700px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs';
try {
 const scene = await (await fetch('/fixture')).json();
 const runtime = await createRuntime({mount:document.getElementById('mount'),documentId:'19700000000000000000000000000002',permission:'localSingleUser'});
 const start = performance.now();
 const basis = await runtime.readSceneBasis();
 const imported = await runtime.importSceneJson(scene,{basis});
 const importMs = performance.now()-start;
 if (imported.status !== 'applied' || imported.results.length !== scene.objects.length || imported.results.some(item=>item.status!=='applied')) throw Error('import did not apply every object');
 const exported = await runtime.exportSceneJson();
 if (exported.scene.objects.length !== scene.objects.length) throw Error('object count mismatch');
 const expected = scene.objects.map(o=>o.id).sort(), actual = exported.scene.objects.map(o=>o.id).sort();
 if (JSON.stringify(expected)!==JSON.stringify(actual)) throw Error('object identity mismatch');
 const stable = value => Array.isArray(value) ? value.map(stable) : value && typeof value === 'object' ? Object.fromEntries(Object.keys(value).sort().map(key=>[key,stable(value[key])])) : value;
 const byId = values => values.map(stable).sort((a,b)=>a.id.localeCompare(b.id));
 const exactContent = JSON.stringify(byId(scene.objects)) === JSON.stringify(byId(exported.scene.objects));
 const differences = {};
 function compare(a,b,key,strokeEnabled) {
   if (Object.is(a,b)) return;
   if (a && b && typeof a==='object' && typeof b==='object' && Array.isArray(a)===Array.isArray(b)) {
     for (const k of new Set([...Object.keys(a),...Object.keys(b)])) compare(a[k],b[k],key+(Array.isArray(a)?'[]':'.'+k),strokeEnabled);
   } else {
     const stats=differences[key] ||= {count:0,nonNumeric:0,maxAbs:0,strokeEnabled:0,strokeDisabled:0}; stats.count++;
     if(strokeEnabled===true) stats.strokeEnabled++; else if(strokeEnabled===false) stats.strokeDisabled++;
     if(typeof a==='number' && typeof b==='number') stats.maxAbs=Math.max(stats.maxAbs,Math.abs(a-b)); else stats.nonNumeric++;
   }
 }
 const originals=byId(scene.objects), output=byId(exported.scene.objects);
 for(let i=0;i<originals.length;i++) compare(originals[i],output[i],'object',originals[i].style?.strokeEnabled);
 for(const [key,stats] of Object.entries(differences)) {
   const disabledStroke=(key==='object.style.stroke[]' || key==='object.style.strokeWidth') && stats.strokeDisabled===stats.count;
   const floatRounding=(key==='object.style.fill[]' || key==='object.style.opacity') && !stats.nonNumeric && stats.maxAbs<1e-6;
   if(!disabledStroke && !floatRounding) throw Error('unexpected exported object differences at '+key);
 }
 const imageStart = performance.now();
 const png = await runtime.exportImage({format:'png',background:[1,1,1,1]});
 if (png.mimeType !== 'image/png') throw Error('wrong MIME type');
 const bitmap = await createImageBitmap(new Blob([png.bytes],{type:png.mimeType}));
 if (bitmap.width!==png.width || bitmap.height!==png.height || !bitmap.width || !bitmap.height) throw Error('decoded dimensions mismatch');
 const canvas = document.createElement('canvas'); canvas.width=bitmap.width; canvas.height=bitmap.height;
 const context=canvas.getContext('2d',{willReadFrequently:true}); context.drawImage(bitmap,0,0);
 const pixels=context.getImageData(0,0,canvas.width,canvas.height).data;
 let nonwhite=0; for(let i=0;i<pixels.length;i+=4) if(pixels[i]<245 || pixels[i+1]<245 || pixels[i+2]<245) nonwhite++;
 if(!nonwhite) throw Error('decoded PNG has no non-white pixels');
 window.probe={ok:true,count:actual.length,exactContent,differences,importMs,imageMs:performance.now()-imageStart,width:bitmap.width,height:bitmap.height,nonwhite,build:runtime.readBuildInfo()};
} catch (e) { window.probe={ok:false,error:'Web SDK probe failed',errorType:String(e?.name || 'Error')}; }
</script>`;
const http = createServer(async (req, res) => {
  try {
    const pathname = new URL(req.url, 'http://127.0.0.1').pathname;
    if (pathname === '/') { res.writeHead(200, {'content-type':'text/html'}); res.end(html); return; }
    if (pathname === '/fixture') { res.writeHead(200, {'content-type':'application/json', 'cache-control':'no-store'}); res.end(original); return; }
    if (!pathname.startsWith('/sdk/')) throw Error('not found');
    const file = path.resolve(sdk, '.' + pathname.slice('/sdk'.length));
    if (!file.startsWith(path.resolve(sdk) + path.sep)) throw Error('not found');
    const data = await readFile(file);
    res.writeHead(200, {'content-type':file.endsWith('.wasm') ? 'application/wasm' : file.endsWith('.mjs') || file.endsWith('.js') ? 'text/javascript' : 'application/octet-stream'}); res.end(data);
  } catch { res.writeHead(404); res.end(); }
});
const profile = await mkdtemp(path.join(tmpdir(), 'axiom-p0-web-'));
let browser, socket;
try {
  await new Promise(resolve => http.listen(0, '127.0.0.1', resolve));
  const launched = await launchChrome(process.env.AXIOM_P0_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome', profile);
  browser = launched.browser;
  const version = await fetch(`http://127.0.0.1:${launched.port}/json/version`).then(r => r.json());
  const page = await fetch(`http://127.0.0.1:${launched.port}/json/new?about:blank`, {method:'PUT'}).then(r => r.json());
  socket = new WebSocket(page.webSocketDebuggerUrl);
  await new Promise((resolve,reject) => {socket.addEventListener('open',resolve,{once:true});socket.addEventListener('error',reject,{once:true});});
  let id=0; const pending=new Map();
  socket.addEventListener('message', event => { const m=JSON.parse(event.data); if(m.id && pending.has(m.id)) {const p=pending.get(m.id);pending.delete(m.id);m.error?p.reject(Error(m.error.message)):p.resolve(m.result);} });
  const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;pending.set(n,{resolve,reject});socket.send(JSON.stringify({id:n,method,params}));});
  await send('Runtime.enable'); await send('Page.enable');
  await send('Page.navigate',{url:`http://127.0.0.1:${http.address().port}/`});
  let result;
  for (let i=0;i<600;i++) { result=(await send('Runtime.evaluate',{expression:'window.probe || null',returnByValue:true})).result.value; if(result) break; await new Promise(resolve=>setTimeout(resolve,100)); }
  assert.ok(result, 'Web SDK probe timed out');
  assert.equal(result.ok, true, result.error);
  assert.deepEqual(await readFile(fixture), original);
  console.log(JSON.stringify({browser:version.Browser,wasmSha256:wasmHash,...result}));
} finally {
  socket?.close();
  if (browser) { const exited = new Promise(resolve => browser.exitCode !== null ? resolve() : browser.once('exit',resolve)); browser.kill(); await Promise.race([exited,new Promise(resolve=>setTimeout(resolve,5000))]); }
  await new Promise(resolve=>http.close(resolve));
  await rm(profile,{recursive:true,force:true,maxRetries:5,retryDelay:100});
}

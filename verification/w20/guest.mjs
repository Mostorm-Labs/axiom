// Only run in the W14 guest after its sandbox and network preflight.
import assert from 'node:assert/strict';
import {createServer} from 'node:http';
import {mkdtemp,readFile,realpath} from 'node:fs/promises';
import {networkInterfaces,tmpdir} from 'node:os';
import path from 'node:path';
import {launchChrome} from '../../tools/release/chrome_probe.mjs';

const [web,input,revision,chrome,...extra] = process.argv.slice(2);
if (!chrome || extra.length || !/^[0-9a-f]{40}$/.test(revision))
  throw Error('usage: guest.mjs SDK_JS CASES_JSON REVISION CHROME');
if (process.platform !== 'linux' || process.arch !== 'arm64' || process.getuid() !== 1000 ||
    Object.values(networkInterfaces()).flat().some(address=>!address.internal))
  throw Error('requires offline W14 Linux ARM64 guest');
const sdk = await realpath(web);
const cases = await readFile(input);
assert.deepEqual(JSON.parse(cases).themes,[[1,0,0,1],[0,0,1,1]]);
assert.deepEqual(JSON.parse(cases).template,{kind:'rectangle',width:80,height:48});
const page = `<!doctype html><meta charset="utf-8"><body><script type="module">
try {
  const {run} = await import('/browser.mjs');
  const result = await run('${revision}');
  await fetch('/report',{method:'POST',body:JSON.stringify(result)});
} catch (error) {
  await fetch('/report',{method:'POST',body:JSON.stringify({error:String(error),stack:error.stack})});
}
</script>`;
const {promise,resolve,reject} = Promise.withResolvers();
const server = createServer(async (req,res)=>{
  try {
    const route = new URL(req.url,'http://127.0.0.1').pathname;
    if (req.method === 'POST' && route === '/report') {
      let body = '';
      for await (const chunk of req) {
        body += chunk;
        if (body.length > 65536) throw Error('oversized report');
      }
      res.end('ok');
      return resolve(JSON.parse(body));
    }
    if (req.method !== 'GET') throw Error('unsupported method');
    res.setHeader('Cross-Origin-Opener-Policy','same-origin');
    res.setHeader('Cross-Origin-Embedder-Policy','require-corp');
    const types = {'.mjs':'text/javascript','.js':'text/javascript','.wasm':'application/wasm','.json':'application/json'};
    res.setHeader('Content-Type',route==='/'?'text/html':types[path.extname(route)]??'application/octet-stream');
    if (route==='/') return res.end(page);
    if (route==='/cases.json') return res.end(cases);
    if (route==='/browser.mjs' || route==='/scenario.mjs')
      return res.end(await readFile(new URL('.'+route,import.meta.url)));
    if (!route.startsWith('/sdk/')) throw Error('unknown route');
    const file = await realpath(path.join(sdk,decodeURIComponent(route.slice(5))));
    if (!file.startsWith(sdk+path.sep)) throw Error('outside SDK');
    res.end(await readFile(file));
  } catch { res.writeHead(404).end(); }
});
let browser,timer;
try {
  await new Promise(ready=>server.listen(0,'127.0.0.1',ready));
  const profile = await mkdtemp(path.join(tmpdir(),'w20-'));
  const started = await launchChrome(chrome,profile);
  browser = started.browser;
  const url = 'http://127.0.0.1:'+server.address().port+'/';
  const opened = await fetch('http://127.0.0.1:'+started.port+'/json/new?'+encodeURIComponent(url),
    {method:'PUT',signal:AbortSignal.timeout(10000)});
  assert.ok(opened.ok);
  timer = setTimeout(()=>reject(Error('W20 browser timeout')),180000);
  const report = await promise;
  if (report.error) throw Error(report.error+' '+report.stack);
  assert.equal(report.revision,revision);
  assert.equal(report.contexts.length,4);
  assert.equal(report.pixels.length,5);
  assert.equal(report.reopened.length,2);
  assert.equal(report.packets.length,3);
  assert.equal(report.unchangedOnRejection,true);
  assert.equal(report.edited.opacity,0.25);
  assert.equal(report.rejected.regrant,'STALE');
  assert.equal(report.rejected.operation,'PERMISSION_DENIED');
  assert.equal(report.rejected.budget,'BUDGET_EXCEEDED');
  console.log(JSON.stringify(report));
} finally {
  clearTimeout(timer);
  browser?.kill();
  server.close();
  server.closeAllConnections();
}

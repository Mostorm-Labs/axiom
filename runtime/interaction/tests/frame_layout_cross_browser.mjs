import {execFileSync} from 'node:child_process';
import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import {launchChrome} from '../../../tools/release/chrome_probe.mjs';

const [nativeExecutable, webDirectory, chromePath, profileDirectory] = process.argv.slice(2);
if (!profileDirectory) throw Error('usage: node frame_layout_cross_browser.mjs native-executable web-directory chrome profile-directory');
const native = JSON.parse(execFileSync(nativeExecutable, {encoding: 'utf8'}));
const webRoot = path.resolve(webDirectory);
const server = http.createServer(async (req, res) => {
  try {
    const pathname = new URL(req.url, 'http://localhost').pathname;
    const file = path.resolve(webRoot, '.' + pathname);
    if (!file.startsWith(webRoot + path.sep)) throw Error('invalid path');
    res.setHeader('Content-Type', file.endsWith('.wasm') ? 'application/wasm' : file.endsWith('.js') ? 'text/javascript' : file.endsWith('.html') ? 'text/html' : 'application/octet-stream');
    res.end(await fs.readFile(file));
  } catch { res.statusCode = 404; res.end(); }
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
let browser, socket;
try {
  const started = await launchChrome(chromePath, profileDirectory); browser = started.browser;
  const tab = await fetch(`http://127.0.0.1:${started.port}/json/new?about:blank`, {method:'PUT'}).then(r => r.json());
  socket = new WebSocket(tab.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => { socket.addEventListener('open', resolve, {once:true}); socket.addEventListener('error', reject, {once:true}); });
  let serial = 0; const pending = new Map(), exceptions = [];
  socket.addEventListener('message', e => { const m = JSON.parse(e.data); if (m.id) { const p = pending.get(m.id); if (!p) return; pending.delete(m.id); clearTimeout(p.timer); m.error ? p.reject(Error(JSON.stringify(m.error))) : p.resolve(m.result); } else if (m.method === 'Runtime.exceptionThrown') exceptions.push(m.params); });
  const send = (method, params = {}) => new Promise((resolve, reject) => { const id = ++serial; const timer = setTimeout(() => { pending.delete(id); reject(Error(`CDP timeout: ${method}`)); }, 30000); pending.set(id, {resolve, reject, timer}); socket.send(JSON.stringify({id, method, params})); });
  const version = await send('Browser.getVersion'); await send('Runtime.enable'); await send('Page.enable');
  await send('Page.navigate', {url:`http://127.0.0.1:${server.address().port}/axiom_frame_layout_cross_test.html`});
  let text = 'PENDING';
  for (let i = 0; i < 600 && text === 'PENDING'; ++i) {
    const value = await send('Runtime.evaluate', {expression:"document.getElementById('result')?.textContent || 'PENDING'", returnByValue:true});
    text = value.result.value; if (text === 'PENDING') await new Promise(resolve => setTimeout(resolve, 100));
  }
  if (exceptions.length || text === 'PENDING' || text.startsWith('ERROR:')) throw Error(`browser execution failed: ${text}, ${JSON.stringify(exceptions)}`);
  const web = JSON.parse(text); const tolerance = 1 / 1024; let maxDifference = 0; const failures = [];
  if (native.zeroWidthFailed !== true || web.zeroWidthFailed !== true || native.scenarios.length !== 3 || web.scenarios.length !== 3) failures.push('missing scenario or zero-width failure');
  for (let i = 0; i < 3; ++i) {
    const a = native.scenarios[i], b = web.scenarios[i];
    if (a.lines !== b.lines || a.boxes.length !== b.boxes.length) failures.push(`scenario ${i}: lines or box count mismatch`);
    for (let j = 0; j < a.boxes.length; ++j) for (let k = 0; k < 4; ++k) {
      const delta = Math.abs(a.boxes[j][k] - b.boxes[j][k]);
      if (!Number.isFinite(delta) || delta > tolerance) failures.push(`scenario ${i} box ${j} coordinate ${k}: ${a.boxes[j][k]} vs ${b.boxes[j][k]}`);
      maxDifference = Math.max(maxDifference, delta);
    }
  }
  console.log(JSON.stringify({browser:version.product, tolerance, maxDifference, native, web, failures}));
  if (failures.length) throw Error('native/browser comparison failed');
} finally {
  if (socket) socket.close();
  if (browser) { const exited = new Promise(resolve => browser.exitCode !== null ? resolve() : browser.once('exit', resolve)); browser.kill(); await Promise.race([exited, new Promise(resolve => setTimeout(resolve, 5000))]); }
  await new Promise(resolve => server.close(resolve));
}

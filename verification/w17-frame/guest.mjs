// W14 guest only. W14 owns the VM, signed browser, sandbox preflight and logs.
import {createServer} from 'node:http';
import {mkdtemp, readFile, realpath} from 'node:fs/promises';
import {networkInterfaces, tmpdir} from 'node:os';
import path from 'node:path';
import {inventory, validateReport} from './browser.mjs';
import {launchChrome} from '../../tools/release/chrome_probe.mjs';

const [web, input, revision, chrome, flag, ...extra] = process.argv.slice(2);
const diagnostic = flag === '--diagnostic-four';
if (extra.length || (flag !== undefined && !diagnostic) || !chrome || !/^[0-9a-f]{40}$/.test(revision))
  throw Error('usage: guest.mjs SDK_JS CHECKPOINTS_JSON REVISION CHROME [--diagnostic-four]');
if (process.platform !== 'linux' || process.arch !== 'arm64' || process.getuid() !== 1000 ||
    Object.values(networkInterfaces()).flat().some(address => !address.internal))
  throw Error('requires the offline W14 Linux arm64 guest');

const sdk = await realpath(web);
const checkpoints = await readFile(input);
const inputs = JSON.parse(checkpoints);
inventory(inputs, diagnostic);
const script = await readFile(new URL('./browser.mjs', import.meta.url));
const page = `<!doctype html><meta charset="utf-8"><body><script type="module">
try {
  const {verify} = await import('/browser.mjs');
  const results = await verify('${revision}', ${diagnostic});
  await fetch('/result', {method:'POST',body:JSON.stringify({results})});
} catch (error) {
  await fetch('/result', {method:'POST',body:JSON.stringify({error:String(error),stack:error.stack})});
}
</script>`;
const {promise, resolve, reject} = Promise.withResolvers();
const server = createServer(async (req, res) => {
  try {
    const route = new URL(req.url, 'http://127.0.0.1').pathname;
    if (req.method === 'POST' && route === '/result') {
      let body = '';
      for await (const part of req) {
        body += part;
        if (body.length > 65536) throw Error('oversized result');
      }
      res.end('ok');
      resolve(JSON.parse(body));
      return;
    }
    if (req.method !== 'GET') throw Error('unsupported request');
    res.setHeader('Cross-Origin-Opener-Policy','same-origin');
    res.setHeader('Cross-Origin-Embedder-Policy','require-corp');
    const mime = {'.mjs':'text/javascript','.js':'text/javascript','.wasm':'application/wasm','.json':'application/json'};
    res.setHeader('Content-Type', route === '/' ? 'text/html' : mime[path.extname(route)] ?? 'application/octet-stream');
    if (route === '/') return res.end(page);
    if (route === '/checkpoints.json') return res.end(checkpoints);
    if (route === '/browser.mjs') return res.end(script);
    if (!route.startsWith('/sdk/')) throw Error('unknown route');
    const file = await realpath(path.join(sdk, decodeURIComponent(route.slice(5))));
    if (!file.startsWith(sdk + path.sep)) throw Error('outside SDK');
    res.end(await readFile(file));
  } catch {
    res.writeHead(404).end();
  }
});

let browser, timer;
try {
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const profile = await mkdtemp(path.join(tmpdir(), 'w17-'));
  const started = await launchChrome(chrome, profile);
  browser = started.browser;
  const url = `http://127.0.0.1:${server.address().port}/`;
  const response = await fetch(`http://127.0.0.1:${started.port}/json/new?${encodeURIComponent(url)}`,
                               {method:'PUT',signal:AbortSignal.timeout(10000)});
  if (!response.ok) throw Error('could not open test page');
  timer = setTimeout(() => reject(Error('W17 browser timeout')), 120000);
  const report = await promise;
  if ('error' in report) console.error(JSON.stringify(report));
  await validateReport(inputs, report, revision, diagnostic);
  console.log(JSON.stringify({mode:diagnostic ? 'diagnostic-four' : 'strict-six',
                              nestedAccepted:!diagnostic, results:report.results}));
} finally {
  clearTimeout(timer);
  browser?.kill();
  server.close();
  server.closeAllConnections();
}

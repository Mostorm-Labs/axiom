import {createHash} from 'node:crypto';
import {gzipSync} from 'node:zlib';

export function createStartupProgressFixture(wasm, data) {
  const gzip = gzipSync(wasm, {level: 1});
  const digest = createHash('sha256').update(wasm).digest('hex');
  const requests = {};
  return {
    requests,
    serve(url, response) {
      if (url.pathname === '/startup-info') {
        response.writeHead(200, {'Content-Type': 'application/json'});
        response.end(JSON.stringify({wasmBytes: wasm.byteLength}));
        return true;
      }
      const match = /^\/startup\/([a-z-]+)\/(axiom\.wasm|axiom\.data)$/.exec(url.pathname);
      if (!match) return false;
      const [, scenario, asset] = match;
      const headers = {'Access-Control-Allow-Origin': '*', 'Cache-Control': 'no-store'};
      if (asset === 'axiom.data') {
        response.writeHead(200, {...headers, 'Content-Length': data.byteLength});
        response.end(data);
        return true;
      }
      requests[scenario] = (requests[scenario] ?? 0) + 1;
      const interrupt = scenario === 'truncated' || (scenario === 'retry' && requests[scenario] === 1);
      const compressed = ['gzip', 'gzip-unmatched', 'cross-origin', 'cross-origin-matched'].includes(scenario);
      const bytes = compressed ? gzip : wasm;
      headers['Content-Type'] = scenario === 'fallback' ? 'application/octet-stream' : 'application/wasm';
      headers['Content-Length'] = bytes.byteLength;
      if (compressed) {
        headers['Content-Encoding'] = 'gzip';
        headers['X-Axiom-Wasm-SHA256'] = scenario === 'gzip-unmatched' ? '0'.repeat(64) : digest;
      }
      if (scenario === 'cross-origin-matched')
        headers['Access-Control-Expose-Headers'] = 'X-Axiom-Wasm-SHA256';
      response.writeHead(200, headers);
      response.flushHeaders();
      let offset = 0;
      const writeChunk = () => {
        if (response.destroyed) return;
        if (interrupt && offset >= 1024 * 1024) {
          response.destroy();
          return;
        }
        if (offset === bytes.byteLength) {
          response.end();
          return;
        }
        const end = Math.min(offset + 256 * 1024, bytes.byteLength);
        response.write(bytes.subarray(offset, end));
        offset = end;
        setTimeout(writeChunk, 15);
      };
      writeChunk();
      return true;
    },
  };
}

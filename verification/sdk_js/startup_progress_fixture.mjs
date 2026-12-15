import {createHash} from 'node:crypto';
import {brotliCompressSync, constants as zlibConstants, gzipSync} from 'node:zlib';

export function createStartupProgressFixture(wasm) {
  const gzip = gzipSync(wasm, {level: 1});
  const brotli = brotliCompressSync(wasm, {params: {[zlibConstants.BROTLI_PARAM_QUALITY]: 1}});
  const digest = createHash('sha256').update(wasm).digest('hex');
  const etag = `"${digest.slice(0, 16)}"`;
  const requests = {};
  const revalidated = {};
  return {
    requests,
    revalidated,
    serve(url, response, request) {
      if (url.pathname === '/startup-info') {
        response.writeHead(200, {'Content-Type': 'application/json', 'Cache-Control': 'no-store'});
        response.end(JSON.stringify({
          wasmBytes: wasm.byteLength,
          gzipBytes: gzip.byteLength,
          brotliBytes: brotli.byteLength,
        }));
        return true;
      }
      const match = /^\/startup\/([a-z-]+)\/axiom\.wasm$/.exec(url.pathname);
      if (!match) return false;
      const [, scenario] = match;
      requests[scenario] = (requests[scenario] ?? 0) + 1;
      const cacheable = scenario === 'cache' || scenario === 'cross-origin-tao-cache';
      const revalidating = scenario === 'revalidate';
      const headers = {
        'Access-Control-Allow-Origin': '*',
        'Cache-Control': cacheable ? 'public, max-age=3600' : revalidating ? 'no-cache' : 'no-store',
      };
      if (scenario === 'cross-origin-tao' || scenario === 'cross-origin-tao-cache')
        headers['Timing-Allow-Origin'] = '*';
      if (revalidating) {
        headers['ETag'] = etag;
        if (request?.headers?.['if-none-match'] === etag) {
          revalidated[scenario] = (revalidated[scenario] ?? 0) + 1;
          response.writeHead(304, headers);
          response.end();
          return true;
        }
      }
      const interrupt = scenario === 'truncated' || (scenario === 'retry' && requests[scenario] === 1);
      const isBrotli = scenario === 'brotli';
      const isGzip = [
        'gzip', 'gzip-unmatched', 'chunked-gzip', 'cache', 'revalidate',
        'cross-origin', 'cross-origin-matched', 'cross-origin-tao', 'cross-origin-tao-cache',
      ].includes(scenario);
      const bytes = isBrotli ? brotli : isGzip ? gzip : wasm;
      headers['Content-Type'] = scenario === 'fallback' ? 'application/octet-stream' : 'application/wasm';
      if (scenario !== 'chunked-gzip') headers['Content-Length'] = bytes.byteLength;
      if (isBrotli || isGzip) {
        headers['Content-Encoding'] = isBrotli ? 'br' : 'gzip';
        headers['X-Axiom-Wasm-SHA256'] = scenario === 'gzip-unmatched' ? '0'.repeat(64) : digest;
      }
      if (scenario === 'cross-origin-matched' || scenario === 'cross-origin-tao' || scenario === 'cross-origin-tao-cache')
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

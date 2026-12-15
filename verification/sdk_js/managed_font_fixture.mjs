import {gzipSync} from 'node:zlib';

export function createManagedFontFixture(noto, xiaolai) {
  const requests = {};
  const compressedNoto = gzipSync(noto);
  const files = {
    'noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf': noto,
    'Xiaolai/Xiaolai-Regular.ttf': xiaolai,
  };
  const serve = (url, response) => {
    const match = /^\/managed\/([^/]+)\/fonts\/(.+)$/.exec(url.pathname);
    if (!match) return false;
    const [, scenario, file] = match;
    const key = scenario + '/' + file;
    const count = requests[key] = (requests[key] ?? 0) + 1;
    let bytes = files[file];
    if (!bytes || (['retry','batch'].includes(scenario) && count === 1)) {
      response.writeHead(404, {'Cache-Control':'no-store'}).end();
      return true;
    }
    if (scenario === 'retry' && count === 2) {
      bytes = Buffer.from(bytes);
      bytes[bytes.length - 1] ^= 1;
    }
    if (scenario === 'batch' && bytes === noto) {
      bytes = compressedNoto;
      response.setHeader('Content-Encoding','gzip');
    }
    if (scenario !== 'legacy-snapshot') response.setHeader('Content-Length',bytes.length);
    response.setHeader('Content-Type','application/octet-stream');
    response.setHeader('Cache-Control','no-store');
    response.flushHeaders();
    let offset = 0;
    const write = () => {
      if (response.destroyed) return;
      const end = Math.min(offset + 512 * 1024, bytes.length);
      response.write(bytes.subarray(offset,end));
      offset = end;
      if (offset === bytes.length) response.end();
      else setTimeout(write, 18);
    };
    write();
    return true;
  };
  return {requests,serve};
}

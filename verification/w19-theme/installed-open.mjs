// Exercise the installed browser engine through createRuntime, stopping at
// WebPlatform::open. Session restores and validates before asking for WebGL2.
// Run in a disposable Node process. This cannot qualify rendering or readback.
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';

const [sdk, input] = process.argv.slice(2);
if (!input) throw Error('usage: node installed-open.mjs SDK_JS W19_SESSION_JSON');
const {bytes, restore} = JSON.parse(await readFile(input, 'utf8'));
const documentId = '9'.repeat(32);
const wasm = pathToFileURL(resolve(sdk, 'axiom.wasm'));
const {createRuntime} = await import(pathToFileURL(resolve(sdk, 'axiom.mjs')));

const nodes = new Map();
const requests = [];
class Element {
  children = [];
  style = {};
  append(...elements) {
    for (const element of elements) nodes.set('#' + element.id, element);
  }
  remove() { nodes.delete('#' + this.id); }
  getBoundingClientRect() { return {width:400, height:350}; }
  getContext(type) {
    requests.push(type);
    return null;
  }
}
Object.assign(globalThis, {
  HTMLElement:Element, window:globalThis, devicePixelRatio:1,
  WebGLRenderingContext:class {},
  document:{createElement:() => new Element(), querySelector:selector => nodes.get(selector)},
  getComputedStyle:element => element.style,
  cancelAnimationFrame() {},
  async fetch(url) {
    assert.equal(String(url), wasm.href);
    return new Response(await readFile(wasm), {headers:{'Content-Type':'application/wasm'}});
  }
});

async function probe(id, metadata, code) {
  requests.length = 0;
  await assert.rejects(createRuntime({
    mount:new Element(), documentId:id, restore:{metadata, bytes:Uint8Array.from(bytes)}
  }), {code});
  assert.deepEqual(requests, code === 'OPEN_REJECTED' ? [] : ['webgl2', 'webgl2']);
  assert.equal(nodes.size, 0);
}

await probe('8'.repeat(32), restore, 'OPEN_REJECTED');
const checkpointDigest = [...restore.checkpointDigest];
checkpointDigest[0] ^= 1;
await probe(documentId, {...restore, checkpointDigest}, 'OPEN_REJECTED');
await probe(documentId, restore, 'WEBGL_UNAVAILABLE');
console.log(input, 'wrong ID and digest rejected, original reached both WebGL2 requests');

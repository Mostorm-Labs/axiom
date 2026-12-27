// Synthetic protocol tests only. No SDK or browser is launched.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {checkRGBA, inventory, validateReport} from './browser.mjs';

const inputs = JSON.parse(readFileSync(process.argv[2]));
const revision = 'f'.repeat(40);
const results = ['fixed','hug','nested'].flatMap(sizing => inputs[sizing].map(f => ({
  sizing, revision, documentId:f.documentId, documentRevision:f.metadata.documentRevision,
  retired:f.retired, pngVerified:true, snapshotVerified:true,
  snapshotSha256:createHash('sha256').update(Buffer.from(f.bytes)).digest('hex'),
  ...(sizing === 'nested' ? {left:f.left, checked:2400} : {transparent:65536, solid:6500})
})));
await validateReport(inputs, {results}, revision);
const four = {fixed:inputs.fixed, hug:inputs.hug};
assert.throws(() => inventory(four));
await validateReport(four, {results:results.slice(0,4)}, revision, true);
for (const mutate of [
  x => x.hug.pop(),
  x => x.nested[1] = x.nested[0],
  x => x.nested[1].bytes = x.nested[0].bytes,
  x => delete x.nested[0].left,
  x => x.fixed[0].documentId = x.hug[0].documentId
]) {
  const x = structuredClone(inputs);
  mutate(x);
  assert.throws(() => inventory(x));
}
for (const mutate of [
  r => r.pop(), r => r[5] = r[4], r => r[0] = r[2],
  r => r[4].checked--, r => delete r[5].checked,
  r => r[4].left = 100, r => r[3].revision = 'bad',
  r => delete r[0].pngVerified, r => r[5].snapshotVerified = false,
  r => r[5].snapshotSha256 = r[4].snapshotSha256
]) {
  const r = structuredClone(results);
  mutate(r);
  await assert.rejects(validateReport(inputs, {results:r}, revision));
}
for (const left of [40,100]) {
  const data = new Uint8Array(9600);
  for (let y = 0; y < 20; y++)
    for (let x = left; x < left + 20; x++) data.set([255,0,0,255], (120*y+x)*4);
  assert.equal(checkRGBA(data,120,20,true,left),2400);
  assert.throws(() => checkRGBA(data.subarray(4),120,20,true,left));
  data[9599] ^= 1;
  assert.throws(() => checkRGBA(data,120,20,true,left));
}
console.log('Synthetic W17 protocol and RGBA checks passed. Browser execution pending.');

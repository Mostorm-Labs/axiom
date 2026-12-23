import test from 'node:test';
import assert from 'node:assert/strict';
import {readDemoProject, prepareDemoProject} from '../../demos/react-native/src/demo-project-file.mjs';

const imageId = '1'.repeat(32), fontId = '2'.repeat(32), digest = 'sha256:' + 'a'.repeat(64);
function fixture() {
  const text = new TextEncoder();
  const manifest = text.encode(JSON.stringify({format:'axiom-bundle-v1',version:'1.0.0',
    documentId:'3'.repeat(32),documentRevision:'1',generation:'2',recoveryFrontier:[1],
    checkpointDigest:Array(32).fill(0),blobs:[{hash:digest,byteLength:3,mimeType:'image/png'}]}));
  const key = text.encode(digest), mime = text.encode('image/png');
  const bytes = new Uint8Array(4+4+4+manifest.length+4+3+4+2+key.length+2+mime.length+4+3);
  const view = new DataView(bytes.buffer); let at = 0;
  const part = x => {bytes.set(x, at); at += x.length;};
  const u32 = x => {view.setUint32(at, x); at += 4;};
  const u16 = x => {view.setUint16(at, x); at += 2;};
  part(text.encode('AXMB')); u32(1); u32(manifest.length); part(manifest);
  u32(3); part(Uint8Array.of(1,2,3)); u32(1); u16(key.length); part(key);
  u16(mime.length); part(mime); u32(3); part(Uint8Array.of(4,5,6));
  return bytes;
}

test('AXMB v1 extracts checkpoint and resource with strict bounds', () => {
  const bytes = fixture(), project = readDemoProject(bytes);
  assert.deepEqual([...project.snapshot], [1,2,3]);
  assert.deepEqual([...project.blobs.get(digest)], [4,5,6]);
  for (let n = 0; n < bytes.length; n++) assert.throws(() => readDemoProject(bytes.subarray(0,n)));
  const trailing = new Uint8Array(bytes.length+1); trailing.set(bytes);
  assert.throws(() => readDemoProject(trailing));
  const badVersion = bytes.slice(); badVersion[7] = 2;
  assert.throws(() => readDemoProject(badVersion));
});

test('resources use current tokens, fonts can fall back, and nonempty content is fitted', async () => {
  const calls = [], project = readDemoProject(fixture());
  const controller = {
    fonts:{load:async()=>({failed:[{fontId}]})},
    resources:{list:async()=>({entries:[{resourceId:imageId,kind:1,sha256:digest,byteLength:'3'},
      {resourceId:fontId,kind:2,sha256:'sha256:'+'b'.repeat(64),byteLength:'5'}]}),
      receipt:async()=>null,token:async id=>({resourceId:id}),
      publish:async (token, bytes)=>calls.push([token.resourceId,...bytes])},
    readBoardOverview:async()=>({bounds:[0,0,1,1]}),fitContent:async()=>calls.push('fit'),
  };
  assert.equal(await prepareDemoProject(controller, project), 1);
  assert.deepEqual(calls, [[imageId,4,5,6], 'fit']);
  project.blobs.clear();
  await assert.rejects(prepareDemoProject(controller, project), /缺少资源/);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {captureProjectBundle,decodeProjectBundle,openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {validateCheckpoint} from '../../sdk/native/node/checkpoint.mjs';

const documentId='1234567890abcdef1234567890abcdef', resourceId='aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa';
const data=Uint8Array.of(1,2,3,4);
const digest='sha256:'+createHash('sha256').update(data).digest('hex');
function fixture() {
  const e=new TextEncoder(), key=e.encode(digest), mime=e.encode('image/png');
  const manifest=e.encode(JSON.stringify({format:'axiom-bundle-v1',version:'1.0.0',documentId,documentRevision:'3',generation:'2',
    recoveryFrontier:[8,1,16,1,24,3],checkpointDigest:Array(32).fill(1),exportedAt:1,
    blobs:[{hash:digest,byteLength:data.length,mimeType:'image/png'}]}));
  const bytes=new Uint8Array(20+manifest.length+3+2+key.length+2+mime.length+4+data.length);
  const view=new DataView(bytes.buffer);let at=0;
  const part=x=>{bytes.set(x,at);at+=x.length;}, u16=x=>{view.setUint16(at,x);at+=2;}, u32=x=>{view.setUint32(at,x);at+=4;};
  part(e.encode('AXMB'));u32(1);u32(manifest.length);part(manifest);u32(3);part(Uint8Array.of(5,6,7));u32(1);
  u16(key.length);part(key);u16(mime.length);part(mime);u32(data.length);part(data);return bytes;
}

test('validates AXMB bounds, version and blob contents', async()=>{
  const bytes=fixture(), bundle=await decodeProjectBundle(bytes);
  assert.deepEqual(bundle.blobs.get(digest),data);
  for(let i=0;i<bytes.length;i++) await assert.rejects(decodeProjectBundle(bytes.subarray(0,i)));
  const corrupt=bytes.slice();corrupt[corrupt.length-1]^=1;
  await assert.rejects(decodeProjectBundle(corrupt),/PROJECT_RESOURCE_CORRUPT/);
  const version=bytes.slice();version[7]=2;
  await assert.rejects(decodeProjectBundle(version),/PROJECT_VERSION_UNSUPPORTED/);
  const trailing=new Uint8Array(bytes.length+1);trailing.set(bytes);
  await assert.rejects(decodeProjectBundle(trailing),/PROJECT_INVALID/);
});

test('restores resources only in a fresh candidate and closes failures', async()=>{
  let closed=0,published=0; const token={resourceId};
  const controller={resources:{list:async()=>({entries:[{resourceId,sha256:digest,byteLength:'4',token}]}),token:async()=>token,
    publish:async(t,b)=>{assert.equal(t,token);assert.deepEqual(b,data);published++;},readBytes:async()=>{if(!published) throw Error('RESOURCE_BYTES_UNAVAILABLE');return data;}},
    close:async()=>{closed++;}};
  const host={open:async(opts,bytes)=>{assert.equal(opts.documentId,documentId);assert.deepEqual([...bytes],[5,6,7]);return controller;}};
  const opened=await openProjectBundle(host,fixture());assert.equal(opened.controller,controller);assert.equal(published,1);assert.equal(closed,0);
  controller.resources.list=async()=>({entries:[{resourceId,sha256:'sha256:'+'a'.repeat(64),byteLength:'4',token}]});
  controller.resources.readBytes=async()=>{throw Error('RESOURCE_BYTES_UNAVAILABLE');};
  await assert.rejects(openProjectBundle(host,fixture()),/PROJECT_RESOURCE_MISSING/);assert.equal(closed,1);
  await assert.rejects(openProjectBundle(host,fixture(),{resolveResource:async()=>data}),/PROJECT_RESOURCE_MISMATCH/);assert.equal(closed,2);
});

test('capture retains original blobs and creates an independently readable bundle', async()=>{
  const original=await decodeProjectBundle(fixture());
  original.manifest.extra={title:'example'};
  const state={documentId,generation:'4'};
  const catalog={revision:'1',binding:'1',entries:[{resourceId,sha256:digest,byteLength:'4',token:{resourceId}}]};
  const controller={readState:async()=>state,resources:{list:async()=>catalog,readBytes:async()=>data},
    captureSnapshot:async()=>({bytes:Uint8Array.of(9,8),checkpointDigest:Array(32).fill(2)})};
  const bytes=await captureProjectBundle(controller,documentId,'5',original);
  const result=await decodeProjectBundle(bytes);
  assert.deepEqual([...result.snapshot],[9,8]);assert.equal(result.manifest.generation,'4');
  assert.deepEqual(result.manifest.extra,{title:'example'});assert.equal(result.manifest.blobs[0].mimeType,'image/png');
  assert.deepEqual(result.blobs.get(digest),data);
});

test('checkpoint validates a large resource without recursive regexp and rejects malformed base64', async()=>{
  const large=Buffer.alloc(1024*1024,42);
  const c={version:1,documentId,snapshot:'AQ==',snapshotHash:'sha256:'+createHash('sha256').update(Buffer.from([1])).digest('hex'),
    restore:{documentRevision:'1',recoveryFrontier:[8,1,16,1,24,1],checkpointDigest:Array(32).fill(0),resourceBinding:'1'},
    resources:[{id:resourceId,sha256:'sha256:'+createHash('sha256').update(large).digest('hex'),bytes:large.toString('base64')}]};
  await validateCheckpoint(c,documentId);
  for(const bad of ['a===','AA=A','AAAA=','!!!!']) {
    const modified=structuredClone(c);modified.snapshot=bad;
    await assert.rejects(validateCheckpoint(modified,documentId),/CHECKPOINT_INVALID/);
  }
});

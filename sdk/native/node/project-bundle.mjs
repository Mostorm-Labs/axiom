// Source-profile AXMB adapter. Axis owns the container contract and the
// Runtime owns document state. A decoded bundle is not a live document.
import {captureCheckpoint, decodeCheckpointBytes} from './checkpoint.mjs';
const MAX_FILE = 128 * 1024 * 1024;
const MAX_HEADER = 1024 * 1024;
const fail = code => { throw Error(code); };
const id = x => typeof x === 'string' && /^[0-9a-f]{32}$/.test(x) && !/^0+$/.test(x);
const revision = x => typeof x === 'string' && /^(0|[1-9][0-9]{0,19})$/.test(x) && BigInt(x) <= 0xffffffffffffffffn;
const octets = x => Array.isArray(x) && x.every(n => Number.isInteger(n) && n >= 0 && n <= 255);
const hash = async data => 'sha256:' + Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', data)), x => x.toString(16).padStart(2, '0')).join('');

// Parsing is bounded and verifies every blob, including unreferenced blobs.
// It cannot establish snapshot validity or resource closure: only a fresh
// Runtime restore and manifest read can do that.
export async function decodeProjectBundle(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length < 20 || bytes.length > MAX_FILE) fail('PROJECT_INVALID');
  bytes=bytes.slice();
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const decoder = new TextDecoder('utf-8', {fatal:true});
  let at = 0;
  const take = n => { if (!Number.isSafeInteger(n) || n < 0 || n > bytes.length - at) fail('PROJECT_INVALID'); const v=bytes.slice(at,at+n); at+=n; return v; };
  const u16 = () => { if (bytes.length-at<2) fail('PROJECT_INVALID'); const n=view.getUint16(at); at+=2; return n; };
  const u32 = () => { if (bytes.length-at<4) fail('PROJECT_INVALID'); const n=view.getUint32(at); at+=4; return n; };
  const string = data => { try {return decoder.decode(data);} catch {return fail('PROJECT_INVALID');} };
  if (string(take(4)) !== 'AXMB') fail('PROJECT_INVALID');
  if (u32() !== 1) fail('PROJECT_VERSION_UNSUPPORTED');
  const size=u32(); if (!size || size>MAX_HEADER) fail('PROJECT_INVALID');
  let manifest; try {manifest=JSON.parse(string(take(size)));} catch {fail('PROJECT_INVALID');}
  if (!manifest || manifest.format!=='axiom-bundle-v1') fail('PROJECT_INVALID');
  if (manifest.version!=='1.0.0') fail('PROJECT_VERSION_UNSUPPORTED');
  if (!id(manifest.documentId) || !revision(manifest.documentRevision) || !revision(manifest.generation) ||
      !octets(manifest.recoveryFrontier) || !manifest.recoveryFrontier.length || !octets(manifest.checkpointDigest) ||
      manifest.checkpointDigest.length!==32 || !Array.isArray(manifest.blobs) || manifest.blobs.length>4096) fail('PROJECT_INVALID');
  const snapshot=take(u32()); if (!snapshot.length) fail('PROJECT_INVALID');
  const count=u32(); if (count!==manifest.blobs.length) fail('PROJECT_INVALID');
  const expected=new Map();
  for (const meta of manifest.blobs) {
    if (!meta || !/^sha256:[0-9a-f]{64}$/.test(meta.hash) || expected.has(meta.hash) ||
        !Number.isSafeInteger(meta.byteLength) || meta.byteLength<=0 || (meta.mimeType!==undefined && typeof meta.mimeType!=='string')) fail('PROJECT_INVALID');
    expected.set(meta.hash,meta);
  }
  const blobs=new Map();
  for (let i=0;i<count;i++) {
    const key=string(take(u16())), mime=string(take(u16())), data=take(u32()), meta=expected.get(key);
    if (!meta || data.length!==meta.byteLength || mime!==(meta.mimeType??'') || await hash(data)!==key) fail('PROJECT_RESOURCE_CORRUPT');
    expected.delete(key); blobs.set(key,data);
  }
  if (at!==bytes.length || expected.size) fail('PROJECT_INVALID');
  return {manifest,snapshot,blobs};
}

// A failed restore closes only the fresh candidate. It never changes an
// already-open controller or writes a project file.
export async function openProjectBundle(host, bytes, {resolveResource} = {}) {
  if (resolveResource!==undefined && typeof resolveResource!=='function') fail('PROJECT_INVALID');
  const project=await decodeProjectBundle(bytes), m=project.manifest;
  let controller;
  try {
    controller=await host.open({documentId:m.documentId,permission:'localSingleUser',restore:{
      documentRevision:m.documentRevision,recoveryFrontier:m.recoveryFrontier,
      checkpointDigest:m.checkpointDigest,resourceBinding:'1'}},project.snapshot);
  } catch(error) {
    if(error?.message==='OPEN_REJECTED') throw Error('PROJECT_SNAPSHOT_REJECTED',{cause:error});
    throw error;
  }
  try {
    const catalog=await controller.resources.list();
    for (const entry of catalog.entries) {
      let installed;
      const readToken=await controller.resources.token(entry.resourceId);
      if (readToken) try {installed=await controller.resources.readBytes(readToken);} catch {}
      if (installed && BigInt(entry.byteLength)===BigInt(installed.length) && await hash(installed)===entry.sha256) continue;
      let data=project.blobs.get(entry.sha256);
      if (!data && resolveResource) data=await resolveResource(entry);
      if (!data) fail('PROJECT_RESOURCE_MISSING');
      if (!(data instanceof Uint8Array)) fail('PROJECT_RESOURCE_MISMATCH');
      data=data.slice();
      if (BigInt(entry.byteLength)!==BigInt(data.length) || await hash(data)!==entry.sha256) fail('PROJECT_RESOURCE_MISMATCH');
      const token=await controller.resources.token(entry.resourceId);
      if (!token) fail('PROJECT_RESOURCE_MISMATCH');
      await controller.resources.publish(token,data);
      const current=await controller.resources.token(entry.resourceId);
      if (!current || await hash(await controller.resources.readBytes(current))!==entry.sha256) fail('PROJECT_RESOURCE_MISMATCH');
    }
    // Rebind referenced managed faces using only the host's authorized font
    // source. Unknown faces stay in the document and remain explicit to render.
    if(controller.fonts?.load)await controller.fonts.load();
    return {controller,project};
  } catch (error) {await controller.close().catch(()=>{}); throw error;}
}

// Capture through the W5 snapshot/resource fence. Carry original, unreferenced
// blobs and extension metadata forward instead of silently deleting them.
// The caller must fence other writers for the whole call and is responsible
// for safe filesystem publication and conflict detection.
export async function captureProjectBundle(controller, documentId, revision, original) {
  return (await captureProjectWithCheckpoint(controller,documentId,revision,original)).bytes;
}

// The exclusive owner persists this same validated checkpoint for recovery.
// Recapturing after serialization would read every resource a second time.
export async function captureProjectWithCheckpoint(controller, documentId, revision, original) {
  if (original) original=structuredClone(original);
  const before=await controller.readState();
  const checkpoint=await captureCheckpoint(controller,documentId,revision);
  const after=await controller.readState();
  if (before.documentId!==documentId || after.documentId!==documentId || before.generation!==after.generation) fail('PROJECT_CHANGED');
  const blobMap=new Map();
  if (original) {
    if (original.manifest.documentId!==documentId) fail('PROJECT_DOCUMENT_MISMATCH');
    for (const meta of original.manifest.blobs) {
      const data=original.blobs.get(meta.hash);
      if (!data || data.length!==meta.byteLength || await hash(data)!==meta.hash) fail('PROJECT_RESOURCE_CORRUPT');
      blobMap.set(meta.hash,{meta:{...meta},data:data.slice()});
    }
  }
  for (const entry of checkpoint.resources) {
    const data=decodeCheckpointBytes(entry.bytes), previous=blobMap.get(entry.sha256);
    if (previous && (previous.data.length!==data.length || await hash(previous.data)!==entry.sha256)) fail('PROJECT_RESOURCE_MISMATCH');
    if (!previous) blobMap.set(entry.sha256,{meta:{hash:entry.sha256,byteLength:data.length},data});
  }
  const manifest={...(original?.manifest??{}),format:'axiom-bundle-v1',version:'1.0.0',documentId,
    documentRevision:revision,generation:after.generation,recoveryFrontier:checkpoint.restore.recoveryFrontier,
    checkpointDigest:checkpoint.restore.checkpointDigest,exportedAt:Date.now(),blobs:[...blobMap.values()].map(x=>x.meta)};
  const encoder=new TextEncoder(), header=encoder.encode(JSON.stringify(manifest)), snapshot=decodeCheckpointBytes(checkpoint.snapshot);
  const blobs=[...blobMap.values()].map(({meta,data})=>({key:encoder.encode(meta.hash),mime:encoder.encode(meta.mimeType??''),data}));
  const size=20+header.length+snapshot.length+blobs.reduce((n,b)=>n+8+b.key.length+b.mime.length+b.data.length,0);
  if (header.length>MAX_HEADER || size>MAX_FILE || blobs.some(b=>b.key.length>65535 || b.mime.length>65535)) fail('PROJECT_TOO_LARGE');
  const bytes=new Uint8Array(size), view=new DataView(bytes.buffer);let at=0;
  const part=x=>{bytes.set(x,at);at+=x.length;}, u16=x=>{view.setUint16(at,x);at+=2;},u32=x=>{view.setUint32(at,x);at+=4;};
  part(encoder.encode('AXMB'));u32(1);u32(header.length);part(header);u32(snapshot.length);part(snapshot);u32(blobs.length);
  for (const blob of blobs) {u16(blob.key.length);part(blob.key);u16(blob.mime.length);part(blob.mime);u32(blob.data.length);part(blob.data);}
  await decodeProjectBundle(bytes);
  return {bytes,checkpoint};
}

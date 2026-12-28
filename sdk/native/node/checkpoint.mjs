// Host custody helper. It serializes the full SDK Snapshot and every manifest
// resource; Scene JSON is never used as a checkpoint.
const LIMIT = 32 * 1024 * 1024;
const max64 = (1n << 64n) - 1n;
const fail = code => {throw Error(code);};
const base64 = bytes => {let s=''; for(let i=0;i<bytes.length;i+=0x8000) s+=String.fromCharCode(...bytes.subarray(i,i+0x8000)); return btoa(s);};
// A repeated-group regexp can overflow the JS engine stack on large fonts.
// Validate the alphabet and terminal padding in bounded stack space instead.
const validBase64 = value => {
  if (value.length%4!==0) return false;
  const padding=value.endsWith('==')?2:value.endsWith('=')?1:0;
  for(let i=0;i<value.length-padding;i++) {
    const c=value.charCodeAt(i);
    if (!((c>=65&&c<=90)||(c>=97&&c<=122)||(c>=48&&c<=57)||c===43||c===47)) return false;
  }
  return true;
};
export function decodeCheckpointBytes(value) {
  if (typeof value !== 'string' || value.length > LIMIT * 4 / 3 + 4 || !validBase64(value)) return fail('CHECKPOINT_INVALID');
  // Uint8Array.from(string, map) materializes the string iterator before
  // mapping. Avoid a temporary element per byte for large fonts and images.
  const raw=atob(value), data=new Uint8Array(raw.length);
  for(let i=0;i<raw.length;i++) data[i]=raw.charCodeAt(i);
  return data;
}
const digest = async value => 'sha256:' + [...new Uint8Array(await crypto.subtle.digest('SHA-256', value))].map(v=>v.toString(16).padStart(2,'0')).join('');
const varint = value => {const out=[]; do {let v=Number(value & 127n); value >>= 7n; if(value) v|=128; out.push(v);} while(value); return out;};
function frontier(revision) {
  if (typeof revision !== 'string' || revision.length>20 || !/^[1-9][0-9]*$/.test(revision)) return fail('CHECKPOINT_INVALID');
  const n = BigInt(revision); if (n > max64) return fail('CHECKPOINT_INVALID');
  return [8,1,16,1,24,...varint(n)];
}
const manifest = c => JSON.stringify({revision:c.revision,binding:c.binding,entries:c.entries.map(({token,...e})=>e)});

export async function captureCheckpoint(controller, documentId, revision) {
  const recoveryFrontier=frontier(revision), state=await controller.readState();
  if (state.documentId !== documentId) return fail('CHECKPOINT_DOCUMENT_MISMATCH');
  const catalog=await controller.resources.list();
  const captured=await controller.captureSnapshot({generation:state.generation,documentRevision:revision,recoveryFrontier});
  const snapshot=new Uint8Array(captured.bytes); let total=snapshot.length;
  if (!snapshot.length || total>LIMIT) return fail('CHECKPOINT_TOO_LARGE');
  const resources=[];
  for (const entry of catalog.entries) {
    if (!entry.token) return fail('RESOURCE_UNAVAILABLE');
    const data=new Uint8Array(await controller.resources.readBytes(entry.token)); total+=data.length;
    if (total>LIMIT) return fail('CHECKPOINT_TOO_LARGE');
    if (BigInt(entry.byteLength)!==BigInt(data.length) || await digest(data)!==entry.sha256) return fail('RESOURCE_MISMATCH');
    resources.push({id:entry.resourceId,sha256:entry.sha256,bytes:base64(data)});
  }
  const after=await controller.readState(), finalCatalog=await controller.resources.list();
  if (after.documentId!==documentId || after.generation!==state.generation || manifest(catalog)!==manifest(finalCatalog)) return fail('CHECKPOINT_CHANGED');
  const result={version:1,documentId,snapshot:base64(snapshot),snapshotHash:await digest(snapshot),
    restore:{documentRevision:revision,recoveryFrontier,checkpointDigest:captured.checkpointDigest,resourceBinding:'1'},resources};
  await validateCheckpoint(result,documentId);
  return result;
}

export async function validateCheckpoint(value, documentId) {
  if (!value || value.version!==1 || value.documentId!==documentId || !/^[0-9a-f]{32}$/.test(documentId) || /^0+$/.test(documentId) ||
      !value.restore || value.restore.resourceBinding!=='1' || !Array.isArray(value.resources) || value.resources.length>4096 ||
      !Array.isArray(value.restore.checkpointDigest) || value.restore.checkpointDigest.length!==32 ||
      !value.restore.checkpointDigest.every(n=>Number.isInteger(n)&&n>=0&&n<=255) ||
      JSON.stringify(value.restore.recoveryFrontier)!==JSON.stringify(frontier(value.restore.documentRevision))) return fail('CHECKPOINT_INVALID');
  const snapshot=decodeCheckpointBytes(value.snapshot); let total=snapshot.length;
  if (!snapshot.length || total>LIMIT || await digest(snapshot)!==value.snapshotHash) return fail('CHECKPOINT_INVALID');
  const seen=new Set();
  for(const r of value.resources) {
    if (!r || !/^[0-9a-f]{32}$/.test(r.id) || seen.has(r.id) || !/^sha256:[0-9a-f]{64}$/.test(r.sha256)) return fail('CHECKPOINT_INVALID');
    seen.add(r.id); const data=decodeCheckpointBytes(r.bytes); total+=data.length;
    if(total>LIMIT || await digest(data)!==r.sha256) return fail('CHECKPOINT_INVALID');
  }
  return value;
}

export async function restoreCheckpoint(host, checkpoint, options) {
  await validateCheckpoint(checkpoint,options.documentId);
  const controller=await host.open({...options,restore:checkpoint.restore},decodeCheckpointBytes(checkpoint.snapshot));
  try {
    const catalog=await controller.resources.list();
    if(catalog.entries.length!==checkpoint.resources.length) return fail('RESOURCE_MISMATCH');
    const saved=new Map(checkpoint.resources.map(r=>[r.id,r]));
    for(const entry of catalog.entries) {
      const r=saved.get(entry.resourceId);
      if(!r || !entry.token || entry.sha256!==r.sha256) return fail('RESOURCE_MISMATCH');
      const data=decodeCheckpointBytes(r.bytes);
      if(BigInt(entry.byteLength)!==BigInt(data.length)) return fail('RESOURCE_MISMATCH');
      let installed;
      const readToken=await controller.resources.token(entry.resourceId);
      if(readToken) try {installed=new Uint8Array(await controller.resources.readBytes(readToken));} catch {}
      if(!installed || BigInt(installed.length)!==BigInt(data.length) || await digest(installed)!==r.sha256) {
        const token=await controller.resources.token(entry.resourceId);
        if(!token) return fail('RESOURCE_MISMATCH');
        await controller.resources.publish(token,data);
        const current=await controller.resources.token(entry.resourceId);
        if(!current || await digest(new Uint8Array(await controller.resources.readBytes(current)))!==r.sha256) return fail('RESOURCE_MISMATCH');
      }
    }
    if(controller.fonts?.load)await controller.fonts.load();
    return controller;
  } catch(error) {await controller.close().catch(()=>{}); throw error;}
}

// Host custody helper. It serializes the full SDK Snapshot and every manifest
// resource; Scene JSON is never used as a checkpoint.
const LIMIT = 32 * 1024 * 1024;
const max64 = (1n << 64n) - 1n;
const fail = code => {throw Error(code);};
const base64 = bytes => {let s=''; for(let i=0;i<bytes.length;i+=0x8000) s+=String.fromCharCode(...bytes.subarray(i,i+0x8000)); return btoa(s);};
const bytes = value => {
  if (typeof value !== 'string' || value.length > LIMIT * 4 / 3 + 4 || !/^(?:[A-Za-z0-9+/]{4})*(?:[A-Za-z0-9+/]{2}==|[A-Za-z0-9+/]{3}=)?$/.test(value)) return fail('CHECKPOINT_INVALID');
  return Uint8Array.from(atob(value), c=>c.charCodeAt(0));
};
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
  const snapshot=bytes(value.snapshot); let total=snapshot.length;
  if (!snapshot.length || total>LIMIT || await digest(snapshot)!==value.snapshotHash) return fail('CHECKPOINT_INVALID');
  const seen=new Set();
  for(const r of value.resources) {
    if (!r || !/^[0-9a-f]{32}$/.test(r.id) || seen.has(r.id) || !/^sha256:[0-9a-f]{64}$/.test(r.sha256)) return fail('CHECKPOINT_INVALID');
    seen.add(r.id); const data=bytes(r.bytes); total+=data.length;
    if(total>LIMIT || await digest(data)!==r.sha256) return fail('CHECKPOINT_INVALID');
  }
  return value;
}

export async function restoreCheckpoint(host, checkpoint, options) {
  await validateCheckpoint(checkpoint,options.documentId);
  const controller=await host.open({...options,restore:checkpoint.restore},bytes(checkpoint.snapshot));
  try {
    const catalog=await controller.resources.list();
    if(catalog.entries.length!==checkpoint.resources.length) return fail('RESOURCE_MISMATCH');
    const saved=new Map(checkpoint.resources.map(r=>[r.id,r]));
    for(const entry of catalog.entries) {
      const r=saved.get(entry.resourceId);
      if(!r || !entry.token || entry.sha256!==r.sha256) return fail('RESOURCE_MISMATCH');
      const data=bytes(r.bytes);
      if(BigInt(entry.byteLength)!==BigInt(data.length)) return fail('RESOURCE_MISMATCH');
      await controller.resources.publish(entry.token,data);
      if(await digest(new Uint8Array(await controller.resources.readBytes(entry.token)))!==r.sha256) return fail('RESOURCE_MISMATCH');
    }
    return controller;
  } catch(error) {await controller.close().catch(()=>{}); throw error;}
}

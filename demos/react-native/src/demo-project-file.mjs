// Demo adapter for the public AXMB v1 container. Axis remains the project owner.
const invalid = () => new Error('工程文件损坏、过大或格式不受支持。');
const maxFile = 128 * 1024 * 1024;
const maxHeader = 1024 * 1024;
const id = value => typeof value === 'string' && /^[0-9a-f]{32}$/.test(value) && !/^0+$/.test(value);
const revision = value => typeof value === 'string' && /^(0|[1-9][0-9]{0,19})$/.test(value) && BigInt(value) <= 0xffffffffffffffffn;
const bytesArray = value => Array.isArray(value) && value.every(n => Number.isInteger(n) && n >= 0 && n <= 255);
const hash = value => typeof value === 'string' && /^sha256:[0-9a-f]{64}$/.test(value);

export function readDemoProject(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length < 20 || bytes.length > maxFile) throw invalid();
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  let offset = 0;
  const part = size => {
    if (!Number.isSafeInteger(size) || size < 0 || size > bytes.length - offset) throw invalid();
    const result = bytes.subarray(offset, offset + size); offset += size; return result;
  };
  const u16 = () => { if (bytes.length - offset < 2) throw invalid(); const n = view.getUint16(offset); offset += 2; return n; };
  const u32 = () => { if (bytes.length - offset < 4) throw invalid(); const n = view.getUint32(offset); offset += 4; return n; };
  const string = data => {
    try { return decodeURIComponent(Array.from(data, b => '%' + b.toString(16).padStart(2, '0')).join('')); }
    catch { throw invalid(); }
  };
  if (string(part(4)) !== 'AXMB' || u32() !== 1) throw invalid();
  const size = u32();
  if (!size || size > maxHeader) throw invalid();
  let manifest;
  try { manifest = JSON.parse(string(part(size))); } catch { throw invalid(); }
  if (manifest?.format !== 'axiom-bundle-v1' || manifest.version !== '1.0.0' || !id(manifest.documentId) ||
      !revision(manifest.documentRevision) || !revision(manifest.generation) ||
      !bytesArray(manifest.recoveryFrontier) || !manifest.recoveryFrontier.length ||
      !bytesArray(manifest.checkpointDigest) || manifest.checkpointDigest.length !== 32 || !Array.isArray(manifest.blobs)) throw invalid();
  const snapshotSize = u32();
  if (!snapshotSize || snapshotSize > maxFile) throw invalid();
  const snapshot = part(snapshotSize);
  const count = u32();
  if (count !== manifest.blobs.length || count > (bytes.length - offset) / 8) throw invalid();
  const expected = new Map();
  for (const meta of manifest.blobs) {
    if (!hash(meta?.hash) || expected.has(meta.hash) || !Number.isSafeInteger(meta.byteLength) || meta.byteLength <= 0 ||
        (meta.mimeType !== undefined && typeof meta.mimeType !== 'string')) throw invalid();
    expected.set(meta.hash, meta);
  }
  const blobs = new Map();
  for (let i = 0; i < count; i++) {
    const key = string(part(u16())), mime = string(part(u16())), data = part(u32());
    const meta = expected.get(key);
    if (!meta || data.length !== meta.byteLength || mime !== (meta.mimeType ?? '')) throw invalid();
    expected.delete(key); blobs.set(key, data);
  }
  if (offset !== bytes.length || expected.size) throw invalid();
  return {manifest, snapshot, blobs};
}

export async function prepareDemoProject(controller, project) {
  // The managed font loader resolves bundled faces; unavailable custom faces retain their IDs.
  const fontResult = await controller.fonts.load();
  const missingFonts = new Set(fontResult.failed.map(item => item.fontId));
  const {entries} = await controller.resources.list();
  for (const entry of entries) {
    const receipt = await controller.resources.receipt(entry.resourceId);
    if (receipt && receipt.token.expectedSha256 === entry.sha256 && receipt.state >= 1 && receipt.state <= 3) {
      missingFonts.delete(entry.resourceId); continue;
    }
    const bytes = project.blobs.get(entry.sha256);
    if (!bytes) {
      if (entry.kind === 2) { missingFonts.add(entry.resourceId); continue; }
      throw new Error('工程缺少资源：' + entry.resourceId);
    }
    if (bytes.length !== Number(entry.byteLength)) throw new Error('工程资源长度不匹配：' + entry.resourceId);
    const token = await controller.resources.token(entry.resourceId);
    if (!token) throw new Error('工程资源绑定失效：' + entry.resourceId);
    await controller.resources.publish(token, bytes);
    missingFonts.delete(entry.resourceId);
  }
  const overview = await controller.readBoardOverview();
  if (overview.bounds) await controller.fitContent();
  return missingFonts.size;
}

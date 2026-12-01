// A diagnostic container around the existing opaque Snapshot and resource bytes.
const magic = Uint8Array.of(65, 88, 73, 79, 77, 68, 66, 71); // AXIOMDBG
const prefixSize = magic.length + 4;
const maxPartBytes = 128 * 1024 * 1024;
const maxFileBytes = 256 * 1024 * 1024;
const maxHeaderBytes = 1024 * 1024;
// Diagnostic-local checkpoint. This frontier carries no Axis durability claim.
const documentRevision = '1';
const recoveryFrontier = Object.freeze([8, 1, 16, 1, 24, 1]);
const validId = value => typeof value === 'string' && /^[0-9a-f]{32}$/.test(value) && !/^0+$/.test(value);
const validRevision = value => typeof value === 'string' && /^(0|[1-9][0-9]{0,19})$/.test(value) &&
  BigInt(value) <= 0xffffffffffffffffn;
const validLength = value => Number.isSafeInteger(value) && value > 0 && value <= maxPartBytes;
const validCamera = camera => camera && Number.isFinite(camera.scale) && camera.scale > 0 &&
  Number.isFinite(camera.x) && Number.isFinite(camera.y);
const validDigest = digest => Array.isArray(digest) && digest.length === 32 &&
  digest.every(byte => Number.isInteger(byte) && byte >= 0 && byte <= 255);
const failure = (code, message) => Object.assign(new Error(message), {code});
const invalidFile = message => failure('INVALID_DEBUG_FILE', message);
const boardBusy = () => failure('DEBUG_BOARD_BUSY', '请结束当前手势或编辑，待画板提交后重试。');

export async function readSettledBoard(runtime) {
  const state = await runtime.readState();
  if (state.activeContacts || state.text.phase || state.pending?.intents.length) throw boardBusy();
  return state;
}

async function captureParts(runtime, cacheProfile, dpr, packPart) {
  const before = await readSettledBoard(runtime);
  const catalog = await runtime.resources.list();
  const snapshot = await runtime.captureSnapshot({
    generation: before.generation, documentRevision, recoveryFrontier,
  });
  const after = await readSettledBoard(runtime);
  const currentCatalog = await runtime.resources.list();
  if (snapshot.generation !== before.generation || after.generation !== before.generation ||
      after.documentId !== before.documentId || currentCatalog.revision !== catalog.revision ||
      currentCatalog.binding !== catalog.binding) throw boardBusy();

  let payloadBytes = snapshot.bytes.byteLength;
  if (!validLength(payloadBytes)) throw failure('DEBUG_FILE_TOO_LARGE', '快照超出诊断文件的大小限制。');
  const parts = [snapshot.bytes];
  const resources = [];
  for (const entry of currentCatalog.entries) {
    const byteLength = Number(entry.byteLength);
    if (!entry.token) throw failure('DEBUG_RESOURCE_UNAVAILABLE', '资源尚未就绪。 ' + entry.resourceId);
    if (!validLength(byteLength) || payloadBytes + byteLength > maxFileBytes)
      throw failure('DEBUG_FILE_TOO_LARGE', '诊断文件超出 256 MiB。');
    const bytes = await runtime.resources.readBytes(entry.token);
    if (bytes.byteLength !== byteLength)
      throw failure('DEBUG_RESOURCE_MISMATCH', '资源长度与快照清单不符。 ' + entry.resourceId);
    resources.push({id: entry.resourceId, byteLength});
    parts.push(packPart(bytes));
    payloadBytes += byteLength;
  }

  // A platform transport may yield while reading the resources.
  const settled = await readSettledBoard(runtime);
  const finalCatalog = await runtime.resources.list();
  if (settled.generation !== after.generation || settled.documentId !== after.documentId ||
      finalCatalog.revision !== currentCatalog.revision || finalCatalog.binding !== currentCatalog.binding) throw boardBusy();
  const build = await runtime.readBuildInfo();
  const header = {
    version: 1,
    documentId: after.documentId,
    generation: after.generation,
    documentRevision,
    recoveryFrontier,
    checkpointDigest: snapshot.checkpointDigest,
    camera: settled.camera,
    surface: {...settled.surface, dpr},
    source: {sdkVersion: build.sdkVersion, revision: build.sourceRevision, platform: build.platform, dirty: build.dirty},
    cacheProfile,
    snapshotBytes: snapshot.bytes.byteLength,
    resources,
  };
  // JSON escapes keep the UTF-8 header directly writable in Hermes too.
  const json = JSON.stringify(header).replace(/[^\x00-\x7f]/g, char => '\\u' + char.charCodeAt(0).toString(16).padStart(4, '0'));
  const metadata = Uint8Array.from(json, char => char.charCodeAt(0));
  if (metadata.byteLength > maxHeaderBytes || prefixSize + metadata.byteLength + payloadBytes > maxFileBytes)
    throw failure('DEBUG_FILE_TOO_LARGE', '诊断文件的头部或总大小超出限制。');
  const prefix = new Uint8Array(prefixSize);
  prefix.set(magic);
  new DataView(prefix.buffer).setUint32(magic.length, metadata.byteLength, true);
  return [prefix, metadata, ...parts];
}

export async function captureBoardFile(runtime, cacheProfile) {
  const parts = await captureParts(runtime, cacheProfile, globalThis.devicePixelRatio || 1, bytes => new Blob([bytes]));
  return new Blob(parts, {type: 'application/octet-stream'});
}

export async function captureBoardBytes(runtime, cacheProfile, dpr) {
  const parts = await captureParts(runtime, cacheProfile, dpr, bytes => bytes);
  const result = new Uint8Array(parts.reduce((size, part) => size + part.byteLength, 0));
  let offset = 0;
  for (const part of parts) {
    result.set(part, offset);
    offset += part.byteLength;
  }
  return result;
}

// Typed array slices avoid a Blob polyfill in the RN Demo.
function bytePart(bytes) {
  return {
    size: bytes.byteLength,
    slice: (start, end) => bytePart(bytes.subarray(start, end)),
    arrayBuffer: async () => bytes.slice().buffer,
    text: async () => decodeURIComponent(Array.from(bytes, byte => '%' + byte.toString(16).padStart(2, '0')).join('')),
  };
}

export async function readBoardFile(file) {
  const type = Object.prototype.toString.call(file);
  if (type !== '[object Blob]' && type !== '[object File]') throw invalidFile('诊断文件类型无效。');
  return readParts(file);
}

export async function readBoardBytes(bytes) {
  if (!(bytes instanceof Uint8Array)) throw invalidFile('诊断文件类型无效。');
  return readParts(bytePart(bytes));
}

async function readParts(file) {
  if (file.size < prefixSize || file.size > maxFileBytes)
    throw invalidFile('诊断文件大小无效，最大为 256 MiB。');
  const prefix = new DataView(await file.slice(0, prefixSize).arrayBuffer());
  if (!magic.every((byte, index) => byte === prefix.getUint8(index)))
    throw invalidFile('无法识别 Axiom 诊断文件。');
  const headerSize = prefix.getUint32(magic.length, true);
  let offset = prefixSize + headerSize;
  if (!headerSize || headerSize > maxHeaderBytes || offset >= file.size)
    throw invalidFile('诊断文件头部不完整。');

  let header;
  try {
    header = JSON.parse(await file.slice(prefixSize, offset).text());
  } catch {
    throw invalidFile('诊断文件头部无法解析。');
  }
  if (header?.version !== 1) throw failure('UNSUPPORTED_DEBUG_FILE', '此诊断文件版本暂不受支持。');
  if (!validId(header.documentId) || !validRevision(header.generation) ||
      header.documentRevision !== documentRevision || !Array.isArray(header.recoveryFrontier) ||
      header.recoveryFrontier.length !== recoveryFrontier.length ||
      !recoveryFrontier.every((byte, index) => header.recoveryFrontier[index] === byte) ||
      !validDigest(header.checkpointDigest) || !validCamera(header.camera) ||
      !validLength(header.snapshotBytes) || !Array.isArray(header.resources) ||
      offset + header.snapshotBytes > file.size) throw invalidFile('快照或视口信息无效。');

  const snapshot = file.slice(offset, offset + header.snapshotBytes);
  offset += header.snapshotBytes;
  const resources = new Map();
  for (const resource of header.resources) {
    if (!validId(resource?.id) || !validLength(resource.byteLength) ||
        resources.has(resource.id) || offset + resource.byteLength > file.size)
      throw invalidFile('资源表不完整或包含重复项。');
    resources.set(resource.id, file.slice(offset, offset + resource.byteLength));
    offset += resource.byteLength;
  }
  if (offset !== file.size) throw invalidFile('诊断文件数据长度与头部不一致。');
  return {header, snapshot, resources};
}

export async function restoreBoardResources(runtime, board) {
  const {entries} = await runtime.resources.list();
  if (entries.length !== board.resources.size || entries.some(entry =>
    !entry.token || board.resources.get(entry.resourceId)?.size !== Number(entry.byteLength)))
    throw failure('DEBUG_RESOURCE_MISMATCH', '诊断文件的资源与快照清单不符。');
  for (const {resourceId} of entries) {
    const bytes = new Uint8Array(await board.resources.get(resourceId).arrayBuffer());
    const token = await runtime.resources.token(resourceId);
    if (!token) throw failure('DEBUG_RESOURCE_MISMATCH', '恢复时资源绑定已变化。 ' + resourceId);
    await runtime.resources.publish(token, bytes);
  }
}

export async function restoreBoardView(runtime, {camera}) {
  const initial = (await runtime.readState()).camera;
  if (initial.scale !== camera.scale) await runtime.zoomAt(0, 0, camera.scale);
  const current = (await runtime.readState()).camera;
  if (current.x !== camera.x || current.y !== camera.y)
    await runtime.panBy(current.x - camera.x, current.y - camera.y);
  const restored = (await runtime.readState()).camera;
  if (restored.scale !== camera.scale || restored.x !== camera.x || restored.y !== camera.y)
    throw invalidFile('当前 Runtime 无法还原文件中的视口。');
}

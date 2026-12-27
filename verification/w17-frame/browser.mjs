// The guest also imports the pure checks under Node.

function check(value, message) {
  if (!value) throw Error(message);
}

async function checkPixels(runtime, transparent, left) {
  const nested = left !== undefined;
  const width = nested ? 120 : transparent ? 256 : 130;
  const height = nested ? 20 : transparent ? 256 : 50;
  const image = await runtime.exportImage({
    generation:'0', format:'png', padding:0, scale:1,
    ...(nested ? {background:'transparent', bounds:[0,0,120,20]} : transparent ? {background:'transparent'} : {background:[1,0,1,1], bounds:[-5,-5,125,45]})
  });
  check(image.generation === '0' && image.mimeType === 'image/png' &&
        image.width === width && image.height === height, 'wrong export metadata');
  const bitmap = await createImageBitmap(new Blob([image.bytes], {type:image.mimeType}));
  try {
    check(bitmap.width === width && bitmap.height === height, 'wrong PNG size');
    const ctx = new OffscreenCanvas(width, height).getContext('2d');
    ctx.drawImage(bitmap, 0, 0);
    const {data} = ctx.getImageData(0, 0, width, height);
    return checkRGBA(data, width, height, transparent, left);
  } finally { bitmap.close(); }
}

export function checkRGBA(data, width, height, transparent, left) {
  check(data.length === width * height * 4, 'incomplete RGBA');
  const nested = left !== undefined;
  for (let i = 0; i < data.length; ++i) {
    const x = Math.floor(i / 4) % width;
    const red = x >= left && x < left + 20;
    const expected = nested ? (red && (i % 4 === 0 || i % 4 === 3) ? 255 : 0)
                            : (transparent || i % 4 === 1 ? 0 : 255);
    check(data[i] === expected, 'unexpected ink');
  }
  return data.length / 4;
}

async function digest(bytes) {
  const hash = await crypto.subtle.digest('SHA-256', Uint8Array.from(bytes));
  return Array.from(new Uint8Array(hash), b => b.toString(16).padStart(2,'0')).join('');
}

async function reopen({documentId, metadata, bytes, retired, left}, revision) {
  const {createRuntime} = await import('/sdk/axiom.mjs');
  const mount = document.createElement('div');
  mount.style.cssText = 'width:256px;height:256px';
  document.body.append(mount);
  let presented = false;
  const errors = [];
  const runtime = await createRuntime({
    mount, documentId, restore:{metadata, bytes:Uint8Array.from(bytes)},
    onFrame:frame => { if (BigInt(frame.presented) > 0n) presented = true; },
    onError:error => errors.push(String(error)), onOperation:() => errors.push('unexpected operation')
  });
  try {
    const info = runtime.readBuildInfo();
    check(info.sourceRevision === revision && info.dirty === false, 'SDK revision mismatch');
    for (let i = 0; !presented && i < 600; ++i) await new Promise(requestAnimationFrame);
    const contexts = [...mount.querySelectorAll('canvas')].map(c => c.getContext('webgl2'));
    check(presented && contexts.filter(gl => gl && !gl.isContextLost()).length >= 2, 'missing presentation or WebGL2');
    const state = runtime.readState();
    check(state.documentId === documentId && state.objects === (left !== undefined ? 3 : retired ? 0 : 1) &&
          state.generation === '0' && !state.canUndo && !state.canRedo, 'unexpected restored state');
    const pixels = left === undefined
      ? {transparent:await checkPixels(runtime, true), solid:await checkPixels(runtime, false)}
      : {left, checked:await checkPixels(runtime, true, left)};
    const {documentRevision, recoveryFrontier} = metadata;
    const saved = await runtime.captureSnapshot({generation:'0', documentRevision, recoveryFrontier});
    check(saved.throughCommit.ordinal === '0' && saved.bytes.length === bytes.length &&
          saved.bytes.every((b, i) => b === bytes[i]), 'checkpoint changed');
    return {documentId, documentRevision, retired, ...pixels, revision, version:info.sdkVersion,
            pngVerified:true, snapshotVerified:true, snapshotSha256:await digest(saved.bytes)};
  } finally {
    await runtime.close();
    mount.remove();
    check(!errors.length, errors.join(', '));
  }
}

// Independent of the supplied inventory. Order is part of the driver protocol.
const expected = [
  ['fixed','7','2',true], ['fixed','7','3',false],
  ['hug','6','2',true], ['hug','6','3',false],
  ['nested','8','1',false,40], ['nested','8','2',false,100]
];

function byteArray(value) {
  return Array.isArray(value) && value.length > 0 && value.every(b => Number.isInteger(b) && b >= 0 && b <= 255);
}

export function inventory(inputs, diagnostic = false) {
  const groups = diagnostic ? ['fixed','hug'] : ['fixed','hug','nested'];
  check(Object.keys(inputs).length === groups.length, 'wrong case groups');
  const seen = new Set();
  return groups.flatMap((sizing, group) => {
    const pair = inputs[sizing];
    check(Array.isArray(pair) && pair.length === 2, 'missing pair');
    return pair.map((fixture, index) => {
      const [kind, digit, rev, retired, left] = expected[group * 2 + index];
      const {documentId, metadata, bytes} = fixture;
      check(kind === sizing && documentId === digit.repeat(32) && fixture.retired === retired &&
            fixture.left === left && metadata.documentRevision === rev &&
            JSON.stringify(metadata.recoveryFrontier) === JSON.stringify([8,1,16,1,24,Number(rev)]),
            'wrong input identity');
      check(metadata.resourceBinding === '1' && byteArray(metadata.checkpointDigest) &&
            metadata.checkpointDigest.length === 32, 'missing checkpoint binding');
      check(byteArray(bytes)
            && !seen.has(bytes.join(',')), 'missing or repeated checkpoint');
      seen.add(bytes.join(','));
      return {sizing, fixture};
    });
  });
}

export async function validateReport(inputs, report, revision, diagnostic = false) {
  const cases = inventory(inputs, diagnostic);
  check(!('error' in report) && Array.isArray(report.results) && report.results.length === cases.length,
        'incomplete browser report');
  for (const [i, {sizing, fixture}] of cases.entries()) {
    const r = report.results[i];
    check(r.sizing === sizing && r.documentId === fixture.documentId &&
          r.documentRevision === fixture.metadata.documentRevision && r.retired === fixture.retired &&
          r.left === fixture.left && r.revision === revision, 'wrong result identity');
    check(r.pngVerified === true && r.snapshotVerified === true &&
          r.snapshotSha256 === await digest(fixture.bytes), 'missing PNG or snapshot evidence');
    check(sizing === 'nested' ? r.checked === 2400 : r.transparent === 65536 && r.solid === 6500,
          'incomplete pixel evidence');
  }
}

export async function verify(revision, diagnostic = false) {
  const inputs = await (await fetch('/checkpoints.json')).json();
  const results = [];
  for (const {sizing, fixture} of inventory(inputs, diagnostic))
    results.push({sizing, ...await reopen(fixture, revision)});
  return results;
}

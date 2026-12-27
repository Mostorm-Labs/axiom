// Served only inside the offline browser qualification guest.
import {createRuntime} from '/sdk/axiom.mjs';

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
    for (let i = 0; i < data.length; ++i) {
      const x = Math.floor(i / 4) % width;
      const red = x >= left && x < left + 20;
      const expected = nested ? (red && (i % 4 === 0 || i % 4 === 3) ? 255 : 0)
                              : (transparent || i % 4 === 1 ? 0 : 255);
      check(data[i] === expected, 'unexpected ink');
    }
    return data.length / 4;
  } finally { bitmap.close(); }
}

async function reopen({documentId, metadata, bytes, retired, left}, revision) {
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
    return {documentId, retired, ...pixels, revision, version:info.sdkVersion};
  } finally {
    await runtime.close();
    mount.remove();
    check(!errors.length, errors.join(', '));
  }
}

export async function verify(revision) {
  const inputs = await (await fetch('/checkpoints.json')).json();
  const results = [];
  for (const sizing of ['fixed','hug']) {
    const pair = inputs[sizing];
    check(pair.length === 2 && pair[0].retired === true && pair[1].retired === false &&
          pair[0].documentId === pair[1].documentId, 'missing live or retired receipt');
    for (const fixture of pair) results.push({sizing, ...await reopen(fixture, revision)});
  }
  if ('nested' in inputs) {
    const pair = inputs.nested;
    check(pair.length === 2 && pair[0].left === 40 && pair[1].left === 100 &&
          pair[0].documentId === pair[1].documentId && pair.every(c => c.retired === false),
          'missing nested fixed/fill receipts');
    for (const fixture of pair) results.push({sizing:'nested', ...await reopen(fixture, revision)});
  }
  return results;
}

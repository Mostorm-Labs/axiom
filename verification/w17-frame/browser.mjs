// Served only inside the offline browser qualification guest.
import {createRuntime} from '/sdk/axiom.mjs';

function check(value, message) {
  if (!value) throw Error(message);
}

async function checkPixels(runtime, transparent) {
  const width = transparent ? 256 : 130, height = transparent ? 256 : 50;
  const image = await runtime.exportImage({
    generation:'0', format:'png', padding:0, scale:1,
    ...(transparent ? {background:'transparent'} : {background:[1,0,1,1], bounds:[-5,-5,125,45]})
  });
  check(image.generation === '0' && image.mimeType === 'image/png' &&
        image.width === width && image.height === height, 'wrong export metadata');
  const bitmap = await createImageBitmap(new Blob([image.bytes], {type:image.mimeType}));
  try {
    check(bitmap.width === width && bitmap.height === height, 'wrong PNG size');
    const ctx = new OffscreenCanvas(width, height).getContext('2d');
    ctx.drawImage(bitmap, 0, 0);
    const {data} = ctx.getImageData(0, 0, width, height);
    for (let i = 0; i < data.length; ++i)
      check(data[i] === (transparent || i % 4 === 1 ? 0 : 255), 'unexpected ink');
    return data.length / 4;
  } finally { bitmap.close(); }
}

async function reopen({documentId, metadata, bytes, retired}, revision) {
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
    check(state.documentId === documentId && state.objects === (retired ? 0 : 1) &&
          state.generation === '0' && !state.canUndo && !state.canRedo, 'unexpected restored state');
    const transparent = await checkPixels(runtime, true);
    const solid = await checkPixels(runtime, false);
    const {documentRevision, recoveryFrontier} = metadata;
    const saved = await runtime.captureSnapshot({generation:'0', documentRevision, recoveryFrontier});
    check(saved.throughCommit.ordinal === '0' && saved.bytes.length === bytes.length &&
          saved.bytes.every((b, i) => b === bytes[i]), 'checkpoint changed');
    return {documentId, retired, transparent, solid, revision, version:info.sdkVersion};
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
  return results;
}

import {createRuntime as openRuntime} from '../axiom.mjs';
import {captureBoardFile, restoreBoardResources, restoreBoardView} from './board-file.mjs';
import {configureDiagnosticMount, readCacheLimits} from './cache-profile.mjs';

export {createAnchorLayer} from '../axiom.mjs';

async function readFontAsset(relativePath) {
  const response = await fetch(new URL(relativePath, import.meta.url));
  if (!response.ok) throw new Error('无法读取诊断 Demo 的内置字体资源。');
  return response;
}

async function loadBundledFonts() {
  const [noto, catalog] = await Promise.all([
    readFontAsset('./noto-font.json').then(response => response.json()),
    readFontAsset('../fonts/catalog.json').then(response => response.json()),
  ]);
  return new Map([noto, ...catalog.fonts].map((font, index) => [
    'sha256:' + font.sha256,
    {
      byteLength: font.bytes,
      read: async () => new Uint8Array(await (await readFontAsset(index ? '../fonts/' + font.file : '../axiom-font.otf')).arrayBuffer()),
    },
  ]));
}

export async function createRuntime(options) {
  const staging = window.frameElement?.axiomDemoBoard;
  const request = staging?.options;
  const profile = request?.profile ?? 'high';
  const board = request?.board;
  let fonts;
  const bundledFonts = () => fonts ??= loadBundledFonts().catch(error => {
    fonts = undefined;
    throw error;
  });
  let runtime;
  try {
    configureDiagnosticMount(options.mount, profile);
    if (board) {
      const {documentId, documentRevision, recoveryFrontier, checkpointDigest} = board.header;
      options = {
        ...options,
        documentId,
        restore: {
          bytes: new Uint8Array(await board.snapshot.arrayBuffer()),
          metadata: {documentRevision, recoveryFrontier, checkpointDigest, resourceBinding: '1'},
        },
      };
    }
    runtime = await openRuntime(options);
    if (board) {
      const needsFonts = board.header.version === 2 && board.header.resources.some(resource => resource.builtinSha256);
      await restoreBoardResources(runtime, board, needsFonts ? await bundledFonts() : undefined);
      await restoreBoardView(runtime, board.header);
    }
    options.mount.setAttribute('data-axiom-diagnostics', '');
    const entry = document.getElementById('diagnostic-open');
    if (request?.showTools && entry) {
      entry.hidden = false;
      entry.onclick = request.showTools;
    }
    if (staging) staging.board.diagnostics = Object.freeze({
      limits: readCacheLimits(options.mount),
      capture: async () => captureBoardFile(runtime, profile, {fonts: await bundledFonts()}),
    });
    return runtime;
  } catch (error) {
    if (runtime) {
      try { await runtime.close(); } catch { /* Failed frame is removed by its diagnostics host. */ }
    }
    throw error;
  }
}

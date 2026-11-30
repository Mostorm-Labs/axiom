import {createRuntime as openRuntime} from '../axiom.mjs';
import {captureBoardFile, restoreBoardResources, restoreBoardView} from './board-file.mjs';
import {configureDiagnosticMount, readCacheLimits} from './cache-profile.mjs';

export {createAnchorLayer} from '../axiom.mjs';

export async function createRuntime(options) {
  const request = window.frameElement?.axiomDiagnosticRequest;
  const profile = request?.profile ?? 'high';
  const board = request?.board;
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
      await restoreBoardResources(runtime, board);
      await restoreBoardView(runtime, board.header);
    }
    options.mount.setAttribute('data-axiom-diagnostics', '');
    const entry = document.getElementById('diagnostic-open');
    if (request?.showTools && entry) {
      entry.hidden = false;
      entry.onclick = request.showTools;
    }
    request?.ready(Object.freeze({
      limits: readCacheLimits(options.mount),
      capture: () => captureBoardFile(runtime, profile),
      async close() {
        const state = runtime.readState();
        if (state.activeContacts || state.text.phase || state.pending?.intents.length)
          throw new Error('请结束当前手势或编辑，待画板提交后重试。');
        await runtime.close();
      },
    }));
    return runtime;
  } catch (error) {
    if (runtime) {
      try { await runtime.close(); } catch { /* Failed frame is removed by its diagnostics host. */ }
    }
    request?.fail(error);
    throw error;
  }
}

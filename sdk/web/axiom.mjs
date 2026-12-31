import {bindCpuWorkerOwner,unbindCpuWorkerOwner} from './internal/cpu-worker-owner.mjs';
import {SDK_VERSION, SDK_SEMVER, SDK_BUILD_NUMBER, AxiomError} from '../api/axiom.mjs';
import {copyDiagnosticsOptions, copyValue, navigationControl, fontImportArgs} from '../api/internal/values.mjs';
import {adaptController} from '../api/internal/controller.mjs';
import {createManagedFonts, fontAssetSource} from '../api/internal/managed-fonts.mjs';
import {attachAnchorLayer} from './internal/anchor-layer.mjs';
import {readSceneBasis,exportSceneJson,importSceneJson,applyScenePatch,importSceneJsonAtomic,applyScenePatchAtomic} from '../api/internal/scene-json.mjs';
export {SDK_VERSION, SDK_SEMVER, SDK_BUILD_NUMBER, AxiomError};
export {validateSceneJson} from '../api/internal/scene-json.mjs';
export {createWebCommandClient} from '../api/internal/web-commands.mjs';
// Indexed by the private hover reply. Only the Runtime classifies hit zones.
const cornerCursors = ['', 'ew-resize', 'nwse-resize', 'ns-resize', 'nesw-resize'];
// Upper-right corner: a quarter circle with straight, tangent arrow shafts.
const turnPath = 'M5 11H10A11 11 0 0 1 21 22V27M9 7L5 11L9 15M17 23L21 27L25 23';
for (let i=0;i<8;i++) {
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><g transform="rotate(${((i+1)%8)*45} 16 16)" fill="none" stroke-linecap="round" stroke-linejoin="round"><path d="${turnPath}" stroke="white" stroke-width="4"/><path d="${turnPath}" stroke="#141925" stroke-width="2"/></g></svg>`;
  cornerCursors.push(`url("data:image/svg+xml,${encodeURIComponent(svg)}") 16 16, default`);
}
const anchorHosts = new WeakMap();
export function createAnchorLayer(options) {
  const attach = anchorHosts.get(options?.runtime);
  if (!attach) throw new AxiomError('INVALID_ARGUMENT', 'Expected a Web Runtime from this SDK');
  return attach();
}
/** Async, DOM-free control contract shared with the native SDK. */
export async function createController(options) {return adaptController(await createRuntime(options));}
const enumValue = (values, name) => {
  if (!Object.hasOwn(values, name)) throw new AxiomError('INVALID_ARGUMENT', `Unknown value: ${name}`);
  return values[name];
};
const checkedBackground = value => {
  if(!value||typeof value!=='object'||Object.keys(value).length!==3||
    !['plain','dots','grid','parchment','notebook'].includes(value.mode)||
    ![value.color,value.patternColor].every(c=>Array.isArray(c)&&c.length===4&&c.every(n=>typeof n==='number'&&Number.isFinite(n)&&n>=0&&n<=1))||
    value.color[3]!==1)throw new AxiomError('INVALID_ARGUMENT');
  return {mode:value.mode,color:[...value.color],patternColor:[...value.patternColor]};
};
const UNKNOWN_TRANSFER = Object.freeze({source: 'unknown', loadedBytes: null, totalBytes: null});
const CACHE_TRANSFER = Object.freeze({source: 'cache', loadedBytes: 0, totalBytes: 0});
const claimedResourceEntries = new WeakSet();

function cloneTransfer(transfer) {
  return {source: transfer.source, loadedBytes: transfer.loadedBytes, totalBytes: transfer.totalBytes};
}

function sameTransfer(a, b) {
  return Boolean(a && b) && a.source === b.source && a.loadedBytes === b.loadedBytes && a.totalBytes === b.totalBytes;
}

function startupNow() {
  return typeof performance !== 'undefined' && typeof performance.now === 'function' ? performance.now() : Date.now();
}

function getResourceEntries(url) {
  if (typeof performance === 'undefined' || typeof performance.getEntriesByName !== 'function') return [];
  try {
    return performance.getEntriesByName(url, 'resource');
  } catch {
    return [];
  }
}

function classifyResourceTransfer(entry, decodedBytes, responseStatus) {
  if (!entry || responseStatus !== 200 || !(decodedBytes > 0)) return cloneTransfer(UNKNOWN_TRANSFER);
  // Service Worker intercepts hide whether the SW served from cache or fetched from network.
  if (typeof entry.workerStart === 'number' && entry.workerStart > 0) return cloneTransfer(UNKNOWN_TRANSFER);
  const encodedBodySize = entry.encodedBodySize;
  const decodedBodySize = entry.decodedBodySize;
  const transferSize = entry.transferSize;
  // Require Timing-Allow-Origin-visible, consistent body sizes (zeroed on cross-origin without TAO).
  if (!Number.isSafeInteger(encodedBodySize) || encodedBodySize <= 0 ||
      !Number.isSafeInteger(decodedBodySize) || decodedBodySize !== decodedBytes ||
      !Number.isSafeInteger(transferSize) || transferSize < 0) {
    return cloneTransfer(UNKNOWN_TRANSFER);
  }
  const deliveryType = typeof entry.deliveryType === 'string' ? entry.deliveryType : '';
  const entryStatus = typeof entry.responseStatus === 'number' ? entry.responseStatus : 0;
  // Confirmed cache hit or 304 revalidation reusing the cached body (0 body bytes transferred).
  if (deliveryType === 'cache' || entryStatus === 304 ||
      transferSize === 0 || transferSize < encodedBodySize) {
    return cloneTransfer(CACHE_TRANSFER);
  }
  // Any other non-empty deliveryType (e.g. navigational-prefetch) is not a confirmed network transfer.
  if (deliveryType !== '') return cloneTransfer(UNKNOWN_TRANSFER);
  // Confirmed network transfer: encodedBodySize excludes HTTP headers and TLS overhead.
  return {source: 'network', loadedBytes: encodedBodySize, totalBytes: encodedBodySize};
}

function isMatchingResourceEntry(entry, url, priorEntries, attemptStart, loadedBytes, responseType) {
  if (!entry || entry.name !== url || priorEntries.has(entry) || claimedResourceEntries.has(entry)) return false;
  if (entry.initiatorType && entry.initiatorType !== 'fetch') return false;
  if (typeof entry.startTime === 'number' && entry.startTime < attemptStart - 5) return false;
  if (typeof entry.workerStart === 'number' && entry.workerStart > 0) return true;
  if (entry.decodedBodySize === loadedBytes && loadedBytes > 0) return true;
  // Cross-origin without Timing-Allow-Origin zeroes transferSize, encodedBodySize and decodedBodySize.
  if (responseType !== 'basic' && entry.decodedBodySize === 0 && entry.encodedBodySize === 0 && entry.transferSize === 0) {
    return true;
  }
  return false;
}

function resolveTransferFromEntries(url, priorEntries, observedEntries, attemptStart, loadedBytes, responseStatus, responseType) {
  const seen = new Set();
  const candidates = [];
  for (const list of [getResourceEntries(url), observedEntries]) {
    for (const entry of list) {
      if (seen.has(entry)) continue;
      seen.add(entry);
      if (isMatchingResourceEntry(entry, url, priorEntries, attemptStart, loadedBytes, responseType)) {
        candidates.push(entry);
      }
    }
  }
  if (!candidates.length) return null;
  const exact = candidates.filter(entry => entry.decodedBodySize === loadedBytes && loadedBytes > 0);
  const pool = exact.length ? exact : candidates;
  const classified = pool.map(entry => ({
    entry,
    transfer: classifyResourceTransfer(entry, loadedBytes, responseStatus),
  }));
  const first = classified[0].transfer;
  if (classified.some(item => !sameTransfer(item.transfer, first))) {
    return cloneTransfer(UNKNOWN_TRANSFER);
  }
  let chosen = classified[0];
  let bestDelta = Math.abs((chosen.entry.startTime ?? attemptStart) - attemptStart);
  for (let i = 1; i < classified.length; ++i) {
    const delta = Math.abs((classified[i].entry.startTime ?? attemptStart) - attemptStart);
    if (delta < bestDelta) {
      bestDelta = delta;
      chosen = classified[i];
    }
  }
  claimedResourceEntries.add(chosen.entry);
  return chosen.transfer;
}

function decodedWasmLength(response, artifact) {
  if (response.status !== 200) return null;
  if (artifact && response.headers.get('X-Axiom-Wasm-SHA256') === artifact.sha256)
    return artifact.decodedBytes;
  // CORS may hide Content-Encoding while exposing the encoded Content-Length.
  const encoding = response.headers.get('Content-Encoding');
  const identity = encoding === null ? response.type === 'basic' : encoding.trim().toLowerCase() === 'identity';
  const length = response.headers.get('Content-Length');
  if (!identity || !length || !/^\d+$/.test(length)) return null;
  const bytes = Number(length);
  return Number.isSafeInteger(bytes) && bytes > 0 ? bytes : null;
}

function observeWasmStartup(wasmURL, artifact, notify) {
  let activeAttempt = 0, finished = false, stopped = false;
  let reportedBytes = -1, reportedTotal = null, reportedTransfer = null, nextNotification = 0;
  let pendingCompletion = null, cancelPendingTimer = null, completionPromise = null, completeWait = null;
  const activeObservers = new Set();
  const publishLoading = (loadedBytes, totalBytes, transfer, flush = false) => {
    if (stopped) return;
    const nextTransfer = cloneTransfer(transfer);
    if (loadedBytes < reportedBytes ||
        (loadedBytes === reportedBytes && totalBytes === reportedTotal && sameTransfer(nextTransfer, reportedTransfer))) {
      return;
    }
    const now = startupNow();
    if (!flush && now < nextNotification) return;
    reportedBytes = loadedBytes;
    reportedTotal = totalBytes;
    reportedTransfer = nextTransfer;
    nextNotification = now + 50;
    notify({
      phase: 'loading',
      asset: 'axiom.wasm',
      decoded: {loadedBytes, totalBytes},
      transfer: cloneTransfer(nextTransfer),
    });
  };
  return {
    observe(url, request) {
      if (url !== wasmURL || finished || stopped) return request();
      const attempt = ++activeAttempt;
      const priorEntries = new Set(getResourceEntries(url));
      const attemptStart = startupNow();
      const observedEntries = [];
      let onObserved = null;
      let resourceObserver = null;
      const disconnectObserver = () => {
        if (!resourceObserver) return;
        try { resourceObserver.disconnect(); } catch {}
        activeObservers.delete(resourceObserver);
        resourceObserver = null;
      };
      if (typeof PerformanceObserver === 'function') {
        try {
          resourceObserver = new PerformanceObserver(list => {
            let added = false;
            for (const entry of list.getEntries()) {
              if (entry.name === url && !priorEntries.has(entry) && !claimedResourceEntries.has(entry)) {
                observedEntries.push(entry);
                added = true;
              }
            }
            if (added) onObserved?.();
          });
          try {
            resourceObserver.observe({type: 'resource'});
          } catch {
            resourceObserver.observe({entryTypes: ['resource']});
          }
          activeObservers.add(resourceObserver);
        } catch {
          disconnectObserver();
        }
      }
      let pendingResponse;
      try {
        pendingResponse = request();
      } catch (error) {
        disconnectObserver();
        throw error;
      }
      return pendingResponse.then(response => {
        if (!response.ok || !response.body || finished || stopped || attempt !== activeAttempt) {
          disconnectObserver();
          return response;
        }
        const responseStatus = response.status;
        const responseType = response.type;
        let loadedBytes = 0, totalBytes = decodedWasmLength(response, artifact);
        let reader, cancelled = false;
        const body = new ReadableStream({
          async pull(controller) {
            try {
              reader ??= response.body.getReader();
              const {done, value} = await reader.read();
              if (cancelled) return;
              if (done) {
                reader.releaseLock();
                controller.close();
                if (finished || stopped || attempt !== activeAttempt) {
                  disconnectObserver();
                  return;
                }
                finished = true;
                // Retries observe the largest decoded prefix without counting it twice.
                const finalBytes = Math.max(loadedBytes, reportedBytes);
                const finalTotal = loadedBytes === finalBytes && totalBytes === finalBytes ? totalBytes : null;
                let completed = false, timer = 0;
                const finishWith = transfer => {
                  if (completed || stopped) return;
                  completed = true;
                  clearTimeout(timer);
                  cancelPendingTimer = null;
                  onObserved = null;
                  pendingCompletion = null;
                  disconnectObserver();
                  publishLoading(finalBytes, finalTotal, transfer, true);
                  if (!stopped) notify({phase: 'initializing'});
                  completeWait?.();
                };
                const resolveNow = () => resolveTransferFromEntries(
                  url, priorEntries, observedEntries, attemptStart, loadedBytes, responseStatus, responseType);
                const immediate = resolveNow();
                if (immediate !== null || !resourceObserver) {
                  finishWith(immediate ?? UNKNOWN_TRANSFER);
                  return;
                }
                completionPromise = new Promise(resolve => { completeWait = resolve; });
                pendingCompletion = () => finishWith(resolveNow() ?? UNKNOWN_TRANSFER);
                onObserved = () => {
                  const resolved = resolveNow();
                  if (resolved !== null) finishWith(resolved);
                };
                timer = setTimeout(() => pendingCompletion?.(), 50);
                cancelPendingTimer = () => clearTimeout(timer);
                return;
              }
              loadedBytes += value.byteLength;
              if (totalBytes !== null && loadedBytes > totalBytes) totalBytes = null;
              // Fetch does not reliably expose encoded wire bytes or cache vs network status mid-stream.
              if (!finished && !stopped && attempt === activeAttempt && loadedBytes !== totalBytes)
                publishLoading(loadedBytes, totalBytes, UNKNOWN_TRANSFER);
              controller.enqueue(value);
            } catch (error) {
              disconnectObserver();
              if (cancelled) return;
              reader?.releaseLock();
              controller.error(error);
            }
          },
          cancel(reason) {
            cancelled = true;
            disconnectObserver();
            if (!reader) return response.body.cancel(reason);
            const cancellation = reader.cancel(reason);
            reader.releaseLock();
            return cancellation;
          },
        }, {highWaterMark: 0});
        // Fetch has already decoded the body. Preserve the MIME decision.
        const headers = new Headers(response.headers);
        headers.delete('Content-Encoding');
        headers.delete('Content-Length');
        return new Response(body, {status: response.status, statusText: response.statusText, headers});
      }, error => {
        disconnectObserver();
        throw error;
      });
    },
    flush() { return completionPromise ?? Promise.resolve(); },
    stop() {
      stopped = true;
      finished = true;
      cancelPendingTimer?.();
      cancelPendingTimer = null;
      pendingCompletion = null;
      for (const observer of activeObservers) {
        try { observer.disconnect(); } catch {}
      }
      activeObservers.clear();
    },
  };
}

let serial = 0;
const newId=()=>{if(!globalThis.crypto?.randomUUID)throw new AxiomError('SECURE_CONTEXT_REQUIRED','Provide an Id128 or use HTTPS/localhost');return crypto.randomUUID().replaceAll('-','');};
/** Create an isolated Runtime. Commands resolve after apply, not persistence. */
export async function createRuntime({mount, documentId, restore, initialResources, permission = 'unconfigured', interactionMode = 'edit',
  assetBaseURL = new URL('.', import.meta.url), diagnostics, onOperation, onError, onFrame, onChange, onStartupProgress} = {}) {
  if(!['view','inspect','edit'].includes(interactionMode))throw new AxiomError('INVALID_ARGUMENT','Invalid interactionMode');
  if(typeof HTMLElement==='undefined')throw new AxiomError('UNSUPPORTED_ENVIRONMENT','A browser DOM and WebGL2 are required');
  if(onStartupProgress!==undefined && typeof onStartupProgress!=='function')
    throw new AxiomError('INVALID_ARGUMENT', 'onStartupProgress must be a function');
  diagnostics = copyDiagnosticsOptions(diagnostics);
  documentId ??= newId();
  if (!(mount instanceof HTMLElement) || mount.children.length || !/^[0-9a-f]{32}$/.test(documentId) || /^0+$/.test(documentId))
    throw new AxiomError('INVALID_ARGUMENT', 'An empty mount element and a nonzero Id128 are required');
  const canonical = document.createElement('canvas'), preview = document.createElement('canvas'), retained = document.createElement('canvas');
  const id = `axiom-sdk-${++serial}-${Math.random().toString(36).slice(2)}`;
  canonical.id = `${id}-canonical`; preview.id = `${id}-preview`;
  retained.id = `${id}-retained`;
  const oldPosition = mount.style.position;
  const oldOverflow = mount.style.overflow;
  const positioned = getComputedStyle(mount).position === 'static';
  if (positioned) mount.style.position = 'relative';
  mount.style.overflow = 'hidden';
  for (const canvas of [canonical, preview, retained]) Object.assign(canvas.style, {position:'absolute',top:'0',left:'0'});
  canonical.style.touchAction = 'none'; canonical.style.zIndex = '0';
  preview.style.pointerEvents = 'none'; preview.style.visibility = 'hidden'; preview.style.zIndex = '1';
  retained.style.pointerEvents = 'none'; retained.style.visibility = 'hidden'; retained.style.zIndex = '2';
  mount.append(canonical, preview);
  let module, closed = false, closing = false, scheduled = 0, observer, disposeInput, text, lastPresented = '0', tail = Promise.resolve();
  let legacyStaging = false, legacyPumpTimer = 0, legacyWorker = null;
  let boundWidth=0,boundHeight=0,boundDpr=0,pendingResize=false,resizeTimer=0,pendingReceiptTimer=0;
  let retainedActive=false;
  // A restored camera can be set as soon as createRuntime resolves. Starting
  // the frame loop during async input/worker setup would paint the default view.
  let openingRestore = Boolean(restore);
  let anchorLayer, submittedViewport = null;
  const updateAnchorViewport = transform => {
    if (!transform && !submittedViewport) return;
    if (transform && submittedViewport?.width === boundWidth && submittedViewport.height === boundHeight &&
        transform.every((value, index) => value === submittedViewport.transform[index])) return;
    submittedViewport = transform ? {transform, width: boundWidth, height: boundHeight} : null;
    anchorLayer?.setViewport(submittedViewport);
  };
  let closeBarrier=false;
  let pendingWorker=null,pendingTask=null,pendingFailed='0',pendingRestart=null,pendingRestarts=0,pendingReplacement=null,pendingRoot=null,pendingFactory=null;
  // A worker completion can prepare another piece before the next display
  // opportunity. Keep a shared time and count limit across the whole chain.
  let continuations=0, remainingMs=0;
  const pumpPending=()=>{
    if(!pendingWorker||pendingTask||pendingRestart||closed||closing||closeBarrier)return;
    let facts=call('cpuPending',{action:'status'});
    if(facts.failed!==pendingFailed){pendingFailed=facts.failed;emitError(new AxiomError('CPU_PENDING_FAILED',facts.error));}
    if(pendingReplacement){
      if(!call('state').value.surface.available)return;
      try{call('cpuPending',{action:'bind',executor:pendingReplacement.status().executor});}
      catch(error){void pendingReplacement.close();pendingReplacement=null;call('cpuPending',{action:'unavailable'});emitError(error);return;}
      pendingWorker=pendingReplacement;pendingReplacement=null;facts=call('cpuPending',{action:'status'});
    }
    if(pendingWorker.status().closed){
      call('cpuPending',{action:'suspend'});
      if(pendingRestarts>=1){call('cpuPending',{action:'unavailable'});return;}
      const head=call('cpuPending',{action:'status'});if(head.state==='WaitingWorker'||head.state==='OwnerExactConfirmation')return;
      if(!call('state').value.surface.available)return;
      ++pendingRestarts;pendingRestart=pendingFactory(pendingRoot).then(next=>{pendingReplacement=next;}).catch(error=>{call('cpuPending',{action:'unavailable'});emitError(error);}).finally(()=>{pendingRestart=null;schedule();});return;
    }
    if(facts.failed!==pendingFailed){pendingFailed=facts.failed;emitError(new AxiomError('CPU_PENDING_FAILED',facts.error));}
    if(!facts.requestReady)return;
    const taken=call('cpuPending',{action:'take'});if(!taken.bytes)return;
    const request=module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size());
    const token=facts.token;
    try{
      pendingTask=pendingWorker.submit(request.buffer);
      pendingTask.result.then(result=>{
        const success=result.status==='Ready';
        const continuationUs=success&&continuations>0&&!closed&&!closing&&!closeBarrier?
          Math.max(0,Math.floor(remainingMs*1000)):0;
        const started=performance.now();
        let accepted=false;
        try{
          call('cpuPending',{action:'complete',token,success,continuationUs},result.bytes?new Uint8Array(result.bytes):undefined);
          accepted=true;
        }catch(error){emitError(error);}
        finally{result.release?.();pendingTask=null;schedule();}
        if(accepted&&continuationUs){
          --continuations;
          try{pumpPending();}catch(error){emitError(error);}
          remainingMs-=performance.now()-started;
        }
      },error=>{try{call('cpuPending',{action:'complete',token,success:false});}finally{pendingTask=null;emitError(error);schedule();}});
    }catch(error){call('cpuPending',{action:'complete',token,success:false});pendingTask=null;emitError(error);schedule();}
  };
  const listeners=new Map();let listenerSequence=0;
  const emitError = error => { if (onError) queueMicrotask(() => {if(!closed)onError(error);}); };
  const call = (command, args = {}, bytes) => {
    if (closed) throw new AxiomError('CLOSED');
    if(bytes!==undefined && (Object.prototype.toString.call(bytes)!=='[object Uint8Array]'||bytes.length>134217728))throw new AxiomError('INVALID_ARGUMENT','Expected at most 128 MiB of bytes');
    let input = 0, data = 0;
    try {
      let serialized;
      try{serialized=JSON.stringify({command,...args});}catch(error){throw new AxiomError('INVALID_ARGUMENT',String(error));}
      input = module.stringToNewUTF8(serialized);
      if (!input) throw new AxiomError('OUT_OF_MEMORY');
      if (bytes?.length) { data = module._malloc(bytes.length); if (!data) throw new AxiomError('OUT_OF_MEMORY'); module.HEAPU8.set(bytes, data); }
      const result = JSON.parse(module.UTF8ToString(module._axiom_js_call(input, data, bytes?.length || 0)));
      if (!result.ok) throw new AxiomError(result.code || 'REJECTED', result.message || result.code, result);
      return result;
    } finally { if (input) module._free(input); if (data) module._free(data); }
  };
  const legacyBytes = (value, limit = 134217728) => {
    if (typeof value === 'string') {
      if (value.length > limit) throw new AxiomError('INVALID_ARGUMENT', 'Import input exceeds the byte limit');
      const encoded = new TextEncoder().encode(value);
      if (encoded.length > limit) throw new AxiomError('INVALID_ARGUMENT', 'Import input exceeds the byte limit');
      return encoded;
    }
    if (Object.prototype.toString.call(value) !== '[object Uint8Array]' || value.length > limit)
      throw new AxiomError('INVALID_ARGUMENT', 'Import input exceeds the byte limit');
    return value.slice();
  };
  const legacyCall = (action, bytes, font) => {
    if (closed) throw new AxiomError('CLOSED');
    if (typeof module._axiom_js_import_legacy !== 'function') throw new AxiomError('INCOMPATIBLE_ENGINE');
    if (font !== undefined && (typeof font !== 'string' || !/^[0-9a-f]{32}$/.test(font)))
      throw new AxiomError('INVALID_ARGUMENT', 'Expected a font Id128');
    let data=0, fontPtr=0;
    try {
      if (bytes?.length) {data=module._malloc(bytes.length);if(!data)throw new AxiomError('OUT_OF_MEMORY');module.HEAPU8.set(bytes,data);}
      if (font) {fontPtr=module.stringToNewUTF8(font);if(!fontPtr)throw new AxiomError('OUT_OF_MEMORY');}
      const result=JSON.parse(module.UTF8ToString(module._axiom_js_import_legacy(action,data,bytes?.length||0,fontPtr,font?.length||0)));
      if(!result.ok)throw new AxiomError(result.code||'REJECTED',result.message||result.code,result);
      return result;
    } finally {if(data)module._free(data);if(fontPtr)module._free(fontPtr);}
  };
  const plannedCall = (action, value) => {
    if (typeof module._axiom_js_nearhub_planned !== 'function') throw new AxiomError('INCOMPATIBLE_ENGINE');
    const bytes=value===undefined?undefined:new TextEncoder().encode(JSON.stringify(value));
    let data=0;
    try {
      if(bytes?.length){data=module._malloc(bytes.length);if(!data)throw new AxiomError('OUT_OF_MEMORY');module.HEAPU8.set(bytes,data);}
      const reply=JSON.parse(module.UTF8ToString(module._axiom_js_nearhub_planned(action,data,bytes?.length||0)));
      if(!reply.ok)throw new AxiomError(reply.code||'REJECTED',reply.message||reply.code,reply);
      return reply;
    } finally {if(data)module._free(data);}
  };
  const changed=()=>schedule();
  const packetValue=value=>value?{...value,owner:id}:null;
  const packetMetadata=packet=>{const {bytes,...metadata}=packet;return metadata;};
  const readPacket=after=>{
    if(after&&after.owner!==id)throw new AxiomError('WRONG_RUNTIME');
    const result=call('data',{action:'next',after:after?packetMetadata(after):null});
    return result.value?{...packetValue(result.value),bytes:module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size())}:null;
  };
  const listenerError=error=>new AxiomError('EVENT_LISTENER_FAILED',String(error));
  const dispatch=()=>{
    if(closed)return;
    for(const [token,s] of listeners){
      if(s.paused)continue;
      try{
        if(s.kind==='operation')for(let n=0;n<64&&listeners.has(token);++n){
          const packet=readPacket(s.cursor);if(!packet)break;
          const result=s.fn(packet);if(result?.then){result.catch?.(()=>{});throw new AxiomError('ASYNC_LISTENER','Transfer to your queue synchronously; report durability later');}
          if(listeners.has(token))s.cursor=packetMetadata(packet);
          if(n===63)schedule();
        }
        else if(s.kind==='state'){
          const value=call('state').value,key=JSON.stringify(value);
          if(key!==s.last){const result=s.fn(value);if(result?.then){result.catch?.(()=>{});throw new AxiomError('ASYNC_LISTENER');}s.last=key;}
        }
      }catch(error){s.paused=true;emitError(error instanceof AxiomError?error:listenerError(error));}
    }
  };
  // Run at most one sealed erase slice between animation frames. The
  // regular frame still owns rendering, publication and GPU receipts.
  let eraseTurn = 0, eraseServiced = false;
  const deferErase = serial => {
    if (!serial || eraseTurn || eraseServiced || pendingTask || pendingRestart || closeBarrier) return;
    eraseTurn = setTimeout(() => {
      eraseTurn = 0;
      if (closed || closing || closeBarrier || openingRestore || pendingTask || pendingRestart) return;
      try {
        eraseServiced = true;
        if (call('cpuPending', {action:'eraseTurn', serial}).workerPoll) pumpPending();
      } catch (error) { emitError(error); }
    }, 0);
  };
  let checkPointerEditor = false;
  const render = () => {
    scheduled = 0; clearTimeout(pendingReceiptTimer); pendingReceiptTimer=0; if (closed || closing) return;
    try {
      eraseServiced = false;
      continuations=4;
      remainingMs=2;
      // The frame owner already checks the erase queue. Only fetch its
      // token and error details when work is ready or recovery needs them.
      if(pendingReplacement||pendingWorker?.status().closed)pumpPending();
      const frame = call('frame');
      if(frame.workerPoll||(frame.workerFailures??'0')!==pendingFailed)pumpPending();
      if (retainedActive && !pendingResize && frame.surfaceReady) {
        retained.remove();retained.width=retained.height=0;retainedActive=false;
      }
      if (!retainedActive) updateAnchorViewport(frame.submittedViewport);
      resolveTerminals();
      dispatch();
      if (frame.presented && frame.presented !== lastPresented) {
        lastPresented = frame.presented;
        if(onFrame)queueMicrotask(()=>{if(!closed)try{const result=onFrame({presented:frame.presented});result?.catch?.(error=>emitError(listenerError(error)));}catch(error){emitError(listenerError(error));}});
      }
      const moreWork = frame.pending || frame.retry || terminalWaiters.size > 0;
      // A queued Up can open an editor during the frame pump, after pointer
      // dispatch already synced the carrier. Hand off only canvas-owned focus.
      if (checkPointerEditor || !moreWork) {
        const editor = text?.snapshot();
        if (editor?.phase) {
          if (document.activeElement === canonical) text.sync(editor);
          schedule();
        }
        checkPointerEditor = checkPointerEditor && moreWork && !editor?.phase &&
          document.activeElement === canonical;
      }
      if (moreWork) {
        schedule();
        deferErase(frame.eraseTurn);
      }
    } catch(error) { emitError(error); }
  };
  // A queued Runtime receipt must progress even when a host suspends animation
  // frames. This pump is armed only while callers await terminal receipts.
  const schedule = () => {
    if(openingRestore || closed || closing)return;
    if(!scheduled)scheduled=requestAnimationFrame(render);
    if(terminalWaiters.size && !pendingReceiptTimer)pendingReceiptTimer=setTimeout(()=>{
      pendingReceiptTimer=0;
      if(scheduled){cancelAnimationFrame(scheduled);scheduled=0;}
      render();
    },50);
  };
  const terminalWaiters=new Map();
  const resolveTerminals=()=>{
    for(const [key,entry] of terminalWaiters){
      try{const value=call('pendingReceipt',entry.token);if(value.done){terminalWaiters.delete(key);entry.resolve({...entry.result,...value,pendingToken:undefined});}}
      catch(error){terminalWaiters.delete(key);entry.reject(error);}
    }
  };
  const enqueue = (fn, finish = true, notify = true) => {
    if(closing || closed || closeBarrier)return Promise.reject(new AxiomError(closeBarrier?'DOCUMENT_CLOSING':'CLOSED'));
    const admission=tail.then(async()=>{if(closed)throw new AxiomError('CLOSED');if(finish)await text?.finish();const result=await fn();if(notify){changed();schedule();}return result;});
    tail=admission.then(()=>{},()=>{});
    return admission.then(result=>{
      if(!result?.pendingToken)return result;
      return new Promise((resolve,reject)=>{const token=result.pendingToken,key=[token.runtimeInstance,token.lifetimeGeneration,token.serial].join('/');terminalWaiters.set(key,{token,result,resolve,reject});schedule();});
    });
  };
  const cleanup = () => {
    clearTimeout(eraseTurn); eraseTurn=0;
    clearTimeout(legacyPumpTimer); legacyPumpTimer=0;
    anchorLayer?.api.dispose();
    listeners.clear();
    cancelAnimationFrame(scheduled); clearTimeout(resizeTimer); clearTimeout(pendingReceiptTimer); observer?.disconnect(); disposeInput?.(); text?.dispose();
    for(const [name,fn,options] of events)canonical.removeEventListener(name,fn,options);
    canonical.remove();preview.remove();retained.remove();if(positioned&&mount.style.position==='relative')mount.style.position=oldPosition;
    if(mount.style.overflow==='hidden')mount.style.overflow=oldOverflow;
  };
  const sizeDisplay = (canvas, width, height) => {
    canvas.style.width = `${width}px`;canvas.style.height = `${height}px`;
  };
  const retainVisibleFrame = () => {
    if (retainedActive) return true;
    if (!canonical.width || !canonical.height) return false;
    try {
      retained.width = canonical.width;retained.height = canonical.height;
      sizeDisplay(retained,boundWidth,boundHeight);
      const pixels=retained.getContext('2d');
      pixels.drawImage(canonical,0,0);
      if(preview.style.visibility==='visible')pixels.drawImage(preview,0,0);
      // A retained frame is display continuity only. Its logical pixel size
      // and origin stay fixed while the mount reveals/clips the old viewport.
      retained.style.visibility = 'visible';mount.append(retained);retainedActive = true;
      return true;
    } catch { retained.remove();retained.width=retained.height=0;retainedActive = false;return false; }
  };
  const resize = () => {
    clearTimeout(resizeTimer);resizeTimer=0;
    const rect=mount.getBoundingClientRect(), dpr=devicePixelRatio || 1;
    if(!(rect.width>0 && rect.height>0 && rect.width*dpr<=16384 && rect.height*dpr<=16384))throw new AxiomError('INVALID_SIZE','Mount dimensions exceed the supported surface range');
    const state=call('state').value;
    if(state.activeContacts){pendingResize=true;return;}
    if(state.surface.available && rect.width===boundWidth && rect.height===boundHeight && dpr===boundDpr){pendingResize=false;schedule();return;}
    if (boundWidth > 0 && boundHeight > 0 && !retainVisibleFrame()) updateAnchorViewport(null);
    canonical.width=preview.width=Math.round(rect.width*dpr);canonical.height=preview.height=Math.round(rect.height*dpr);
    sizeDisplay(canonical,rect.width,rect.height);sizeDisplay(preview,rect.width,rect.height);
    call('resize',{width:rect.width,height:rect.height,dpr});boundWidth=rect.width;boundHeight=rect.height;boundDpr=dpr;pendingResize=false;schedule();
  };
  const requestResize = () => {
    if(closed||closing)return;
    const rect=mount.getBoundingClientRect(),dpr=devicePixelRatio||1;
    if(rect.width===boundWidth&&rect.height===boundHeight&&dpr===boundDpr)return;
    pendingResize=true;clearTimeout(resizeTimer);
    // Native window resizing generates many observations. Keep old pixels at
    // 1:1 logical size, then bind only the latest dimensions after it settles.
    resizeTimer=setTimeout(()=>{
      resizeTimer=0;if(closed||closing)return;
      try{resize();text.sync();}catch(error){if(error.code!=='BUSY')emitError(error);}
    },120);
  };
  const events = [];
  try {
    const {default: factory, wasmArtifact} = await import(new URL('internal/axiom.mjs', import.meta.url));
    const assets=new URL(assetBaseURL,import.meta.url);
    const locateFile=name=>new URL(name,assets).href;
    const startup=onStartupProgress && observeWasmStartup(locateFile('axiom.wasm'), wasmArtifact, event=>{
      try {
        const result=onStartupProgress(event);
        result?.catch?.(error=>emitError(listenerError(error)));
      } catch(error) {emitError(listenerError(error));}
    });
    try {
      module=await factory({canvas:canonical,locateFile,...(startup?{axiomObserveFetch:startup.observe}:{}),
        onPreview:visible=>{preview.style.visibility=visible?'visible':'hidden';},
        onLocalOperation:onOperation ? bytes=>queueMicrotask(()=>{if(!closed)try{const result=onOperation(bytes);if(result?.catch)result.catch(error=>emitError(listenerError(error)));}catch(error){emitError(listenerError(error));}}) : undefined,
        onDeliveryError:()=>emitError(new AxiomError('OPERATION_DELIVERY_FAILED'))});
    } finally {await startup?.flush(); startup?.stop();}
    if(['_axiom_js_call','_axiom_js_bytes','_axiom_js_size','_malloc','_free','UTF8ToString','stringToNewUTF8'].some(key=>typeof module[key]!=='function'))throw new AxiomError('INCOMPATIBLE_ENGINE');
    const buildInfo = call('version');
    if(buildInfo.apiVersion!==1||buildInfo.features?.shellAxis!==1||buildInfo.features?.interactionMode!==1||buildInfo.features?.diagnosticCacheProfiles!==1||buildInfo.features?.managedFonts!==1)
      throw new AxiomError('INCOMPATIBLE_ENGINE');
    const initial=mount.getBoundingClientRect(),dpr=devicePixelRatio||1;
    if(!(initial.width>0&&initial.height>0))throw new AxiomError('INVALID_SIZE');
    canonical.width=preview.width=Math.round(initial.width*dpr);canonical.height=preview.height=Math.round(initial.height*dpr);
    sizeDisplay(canonical,initial.width,initial.height);sizeDisplay(preview,initial.width,initial.height);
    call('open',{documentId,diagnostics,interactionMode,width:initial.width,height:initial.height,dpr,canonical:`#${canonical.id}`,preview:`#${preview.id}`,...(restore?{restore:restore.metadata}:{}),...(initialResources?{initialResources}:{})},restore?.bytes);
    boundWidth=initial.width;boundHeight=initial.height;boundDpr=dpr;
    call('multi',{action:'permission',mode:enumValue({unconfigured:0,localSingleUser:1,contextUnavailable:2},permission)});
    resize();
    const [{installPointerInput},{installTextInput}]=await Promise.all([import('./pointer_input.mjs'),import('./text_input.mjs')]);
    text=installTextInput({module,handle:1,canvas:canonical,stage:mount,schedule,canEdit:()=>call('state').value.interactionMode==='edit'});
    mount.querySelector('textarea').id=`${id}-ime`;
    // Flush final native metrics before the collector translates a new Down.
    // Active contacts keep their existing binding until the last Up/Cancel.
    const inputSize=()=>{if(pendingResize)try{resize();text.sync();}catch(error){emitError(error);}};
    canonical.addEventListener('pointerdown',inputSize,true);
    events.push(['pointerdown',inputSize,true]);
    disposeInput=installPointerInput({canvas:canonical,logicalSize:()=>[boundWidth,boundHeight],
      canBatchMoves:text.idle,
      submitMoves:(header,bytes)=>{
        try{call('pointer',header,bytes);changed();schedule();return true;}
        catch(error){emitError(error);schedule();return false;}
      },
      submit:fact=>{
        try{
          const result=call('pointer',fact);
          if (result.eraseTurn) deferErase(result.eraseTurn);
          text.sync();
          if (fact.phase === 2 && document.activeElement === canonical) checkPointerEditor = true;
          if(pendingResize&&fact.phase>=2)resize();
          changed();schedule();
          return result;
        }catch(error){emitError(error);schedule();return false;}
      }
    });
    const listen=(name,fn,options)=>{canonical.addEventListener(name,fn,options);events.push([name,fn,options]);};
    listen('dblclick',event=>{const s=call('state').value;if(s.tool!==4 && !(s.tool===1&&s.selectionMode===0))event.stopImmediatePropagation();},true);
    let lastCursor = 0;
    const applyCursor = code => {
      if (lastCursor === code) return;
      lastCursor = code;
      canonical.style.cursor = cornerCursors[code] ?? '';
    };
    const hover = e => {
      if (e.pointerType !== 'mouse' || e.buttons) return;
      const r = canonical.getBoundingClientRect();
      if (!r.width || !r.height) return;
      try {
        const {cursor,changed} = call('hover',{
          x:(e.clientX-r.left)*boundWidth/r.width, y:(e.clientY-r.top)*boundHeight/r.height,
        });
        applyCursor(cursor);
        if (changed) schedule();
      } catch(error) { applyCursor(0); emitError(error); }
    };
    const clearHover=()=>{
      applyCursor(0);
      try { if (call('hover',{x:-1,y:-1}).changed) schedule(); } catch(error) { emitError(error); }
    };
    listen('pointermove',hover);
    listen('pointerup',hover);
    listen('pointerleave',clearHover);
    listen('pointercancel',clearHover);
    window.addEventListener('blur',clearHover);

    listen('wheel',e=>{e.preventDefault();const r=canonical.getBoundingClientRect();try{
      if(e.ctrlKey){
        const target=call('state').value.camera.scale*Math.exp(-e.deltaY*.01);
        // Keep even very large wheel deltas serializable as positive JSON numbers.
        const scale=Math.max(Number.MIN_VALUE,Math.min(Number.MAX_VALUE,target));
        call('control',{kind:'zoom',x:e.clientX-r.left,y:e.clientY-r.top,scale});
      } else {
        call('control',{kind:'pan',x:e.deltaX,y:e.deltaY});
      }
      text.sync();schedule();
    }catch(error){emitError(error);}},{passive:false});
    const contextLost=e=>{e.preventDefault();if(!retainVisibleFrame())updateAnchorViewport(null);try{inputCleanup.cancelAll();call('lose');}catch(error){emitError(error);}};
    const contextRestored=()=>{if(!canonical.getContext('webgl2').isContextLost()&&!preview.getContext('webgl2').isContextLost())try{resize();}catch(error){emitError(error);}};
    for(const c of [canonical,preview]){c.addEventListener('webglcontextlost',contextLost);c.addEventListener('webglcontextrestored',contextRestored);}
    const inputCleanup=disposeInput;disposeInput=()=>{window.removeEventListener('blur',clearHover);inputCleanup();for(const c of [canonical,preview]){c.removeEventListener('webglcontextlost',contextLost);c.removeEventListener('webglcontextrestored',contextRestored);}};
    observer=new ResizeObserver(requestResize);observer.observe(mount);
    // DPR can change without a CSS-size change (for example, moving between displays).
    let dprMedia;
    const onDprChange=()=>{watchDpr();requestResize();};
    const watchDpr=()=>{
      dprMedia?.removeEventListener('change',onDprChange);
      dprMedia=window.matchMedia(`(resolution: ${devicePixelRatio||1}dppx)`);
      dprMedia.addEventListener('change',onDprChange);
    };
    watchDpr();window.addEventListener('resize',requestResize);
    const cleanupBeforeDpr=disposeInput;disposeInput=()=>{
      window.removeEventListener('resize',requestResize);
      dprMedia?.removeEventListener('change',onDprChange);cleanupBeforeDpr();
    };
    const control=async args=>{
      const selected=['size','transform','delete','lock','visible','unlock','order'].includes(args.kind)||(args.kind==='appearance'&&args.selected!==false);
      const stamp=selected?call('state').value:null;
      return enqueue(()=>call('control',{...args,...(stamp?{expectedGeneration:stamp.generation,expectedSelectionRevision:stamp.selectionRevision}:{})}));
    };
    const readAppearance=(defaults=false)=>{
      const result=call('appearance',{action:defaults?'readDefaults':'read'}).value;
      return {...result,stamp:{owner:id,token:result.stamp}};
    };
    const appearanceCommand=(action,patch,observation,token)=>{
      let request,foreign=false;try{
        if(observation)foreign=observation.stamp?.owner!==id;
        if(token)foreign=foreign||token.owner!==id;
        request=structuredClone({action,...(patch===undefined?{}:{patch}),...(observation?{stamp:observation.stamp?.token,eligible:observation.eligible}:{}),...(token?{token:{stamp:token.stamp,serial:token.serial}}:{})});
      }catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}
      return enqueue(()=>{
        if(foreign){try{call('appearance',{action:'cancel',token:{stamp:Array(8).fill('0'),serial:'0'}});}catch{}throw new AxiomError('WRONG_RUNTIME');}
        const result=call('appearance',request);return {...result,token:{...result.token,owner:id}};
      },false);
    };
    const tableOptions=(action,options={})=>{
      const fields={create:['rows','columns','x','y'],select:['objectId','rowId','columnId'],insertRow:['objectId','index'],insertColumn:['objectId','index'],removeRow:['objectId','rowId','columnId'],removeColumn:['objectId','rowId','columnId'],rowHeight:['objectId','rowId','columnId','size'],columnWidth:['objectId','rowId','columnId','size'],cellStyle:['objectId','rowId','columnId','fill','format'],gridStyle:['objectId','color','width'],fill:['objectId','fill'],clearContent:['objectId'],next:[],previous:[]}[action];
      if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(k=>k!=='generation'&&!fields.includes(k)))throw new AxiomError('INVALID_ARGUMENT');
      if ((action==='fill'||action==='clearContent') && typeof options.generation!=='string')throw new AxiomError('INVALID_ARGUMENT');
      const request={...options};for(const key of ['fill','color'])if(Array.isArray(request[key]))request[key]=[...request[key]];
      if(request.format&&typeof request.format==='object'){request.format={...request.format};if(Array.isArray(request.format.color))request.format.color=[...request.format.color];}
      return request;
    };
    const tableCommand=(action,options={})=>{
      let request;try{request=tableOptions(action,options);request.generation??=call('state').value.generation;}catch(error){return Promise.reject(error);}
      return enqueue(()=>{const result=call('table',{...request,action});
        // Runtime owns editor entry. The adapter only gives that local editor
        // its native input focus, including programmatic Table creation.
        if(action==='create'&&text.snapshot().phase!==0){canonical.focus({preventScroll:true});text.sync();}
        return result;}, action!=='fill'&&action!=='clearContent');
    };
    const tableEdit=options=>{
      let request;try{request=tableOptions('select',options);request.generation??=call('state').value.generation;}catch(error){return Promise.reject(error);}
      return enqueue(async()=>{const r=call('table',{...request,action:'select'});canonical.focus({preventScroll:true});await text.intent(1,{object:r.objectId,row:request.rowId,column:request.columnId});if(text.error())throw new AxiomError('TEXT_REJECTED',text.error());return text.snapshot();});
    };
    const section=(action,options={})=>enqueue(()=>call('section',{action,...options}));
    const textIntent=(kind,options={})=>enqueue(async()=>{if(call('state').value.interactionMode!=='edit')throw new AxiomError('PERMISSION_DENIED');const result=await text.intent(kind,options);if(text.error())throw new AxiomError('TEXT_REJECTED',text.error());return result;},false);
    const owned=(value)=>{if(!value||value.owner!==id)throw new AxiomError('WRONG_RUNTIME');return value;};
    const subscribe=(kind,fn)=>{
      if(closed||closing||closeBarrier)throw new AxiomError(closeBarrier?'DOCUMENT_CLOSING':'CLOSED');
      if(typeof fn!=='function'||listeners.size>=64)throw new AxiomError('INVALID_ARGUMENT');
      const cursor=kind==='operation'?packetValue(call('data',{action:'attach'}).value.latest):null;
      const token=++listenerSequence;listeners.set(token,{kind,fn,cursor,last:null,paused:false});schedule();
      return ()=>{listeners.delete(token);};
    };
    if(onChange)subscribe('state',onChange);
    const cpuWorkers=new Set();
    const fontCommand = (action, args = {}, bytes) => call('fonts', {action, ...args}, bytes).value;
    const fonts = createManagedFonts({
      list: () => fontCommand('list'),
      plan: key => enqueue(() => fontCommand('plan', key === undefined ? {} : {key}), false, false),
      bind: (fontId, bytes) => enqueue(() => fontCommand('bind', {fontId}, bytes), false),
      source: fontAssetSource(assets),
      isOpen: () => !closed && !closing && !closeBarrier,
      onObserverError: error => emitError(listenerError(error)),
    });
    const legacyAction=(action,bytes,font)=>enqueue(()=>{
      const result=legacyCall(action,bytes,font);
      if(result.phase==='completed')legacyStaging=false;
      return result;
    },false,false);
    const deleteLegacyStore=name=>new Promise((resolve,reject)=>{
      if(!name||typeof indexedDB==='undefined'){resolve();return;}
      const timer=setTimeout(()=>reject(new AxiomError('STORAGE_CLEANUP_FAILED')),5000);
      try {const request=indexedDB.deleteDatabase(name);
        request.onsuccess=()=>{clearTimeout(timer);resolve();};
        request.onerror=()=>{clearTimeout(timer);reject(new AxiomError('STORAGE_CLEANUP_FAILED'));};
      } catch(error){clearTimeout(timer);reject(new AxiomError('STORAGE_CLEANUP_FAILED',String(error)));}
    });
    const stopLegacyWorker=async state=>{
      if(!state||state.stopped)return;
      state.stopped=true;if(legacyWorker===state)legacyWorker=null;
      state.worker.terminate();
      for(const pending of state.pending.values())pending.reject(new AxiomError('CANCELLED'));
      state.pending.clear();
      await deleteLegacyStore(state.database);
    };
    const beginLegacyImport=async (options={})=>{
      if (!options || typeof options!=='object' || Array.isArray(options) ||
          (options.fontId!==undefined && (typeof options.fontId!=='string'||!/^[0-9a-f]{32}$/.test(options.fontId))) ||
          (options.onProgress!==undefined && typeof options.onProgress!=='function')) throw new AxiomError('INVALID_ARGUMENT');
      await enqueue(()=>plannedCall(0),false,false);legacyStaging=true;
      let worker;
      try {worker=new Worker(new URL('./internal/nearhub-worker.mjs',import.meta.url),{type:'module'});}
      catch(error){await legacyAction(5);throw new AxiomError('IMPORT_WORKER_UNAVAILABLE',String(error));}
      if(!globalThis.crypto?.randomUUID){worker.terminate();await legacyAction(5);throw new AxiomError('IMPORT_WORKER_UNAVAILABLE');}
      const state={worker,pending:new Map(),next:0,database:`axiom-nearhub-stage-v1-${crypto.randomUUID()}`,stopped:false,
                   inputPending:false,finishing:false,
                   progress:{phase:'scanning',processed:0,total:null},listener:options.onProgress};
      legacyWorker=state;
      const update=value=>{state.progress=value;try{state.listener?.({...value});}catch(error){emitError(listenerError(error));}};
      worker.onmessage=event=>{
        const message=event.data;
        if(message.event==='storage'){state.database=message.name;return;}
        if(message.event==='progress'){update({phase:'scanning',processed:message.processed,total:null});return;}
        const pending=state.pending.get(message.id);if(!pending)return;state.pending.delete(message.id);
        if(message.error)pending.reject(new AxiomError(message.error.code||'IMPORT_FAILED_DISCARD_STAGING'));
        else pending.resolve(message.result);
      };
      worker.onerror=()=>{for(const pending of state.pending.values())pending.reject(new AxiomError('IMPORT_WORKER_FAILED'));state.pending.clear();};
      const rpc=(action,bytes)=>new Promise((resolve,reject)=>{
        if(state.stopped){reject(new AxiomError('CANCELLED'));return;}
        const id=++state.next;state.pending.set(id,{resolve,reject});
        try {const message={id,action,...(action==='begin'?{font:options.fontId||'',storageName:state.database}:{}),...(bytes?{bytes:bytes.buffer}:{})};
          worker.postMessage(message,bytes?[bytes.buffer]:[]);
        } catch(error){state.pending.delete(id);reject(new AxiomError('IMPORT_WORKER_FAILED',String(error)));}
      });
      const cancel=async()=>{
        if(state.stopped)return {phase:'cancelled'};
        update({phase:'cancelled'});
        let cleanupError;try{await stopLegacyWorker(state);}catch(error){cleanupError=error;}
        const result=await legacyAction(5);
        if(cleanupError)throw cleanupError;return result;
      };
      try {await rpc('begin');}
      catch(error){await cancel().catch(()=>{});throw error;}
      return Object.freeze({
        append:async value=>{
          if(state.inputPending||state.finishing)throw new AxiomError('IMPORT_BACKPRESSURE');
          const bytes=legacyBytes(value);
          state.inputPending=true;
          try {const result=await rpc('append',bytes);update(result);return result;}
          catch(error){if(!state.stopped)await cancel().catch(()=>{});throw error;}
          finally {state.inputPending=false;}
        },
        finish:async()=>{
          if(state.inputPending||state.finishing)throw new AxiomError('IMPORT_BACKPRESSURE');
          state.finishing=true;
          try {
            update({phase:'planning',processed:state.progress.processed,total:null});
            const prepared=await rpc('prepare');
            const skipped=prepared.report.skipped.length;
            await enqueue(()=>plannedCall(1,{report:prepared.report,targets:prepared.targets}),false,false);
            for(;;){
              const next=await rpc('next');
              if(next.done)break;
              await enqueue(()=>plannedCall(2,next.steps),false,false);
              for(;;){
                const result=await enqueue(()=>{
                  const reply=JSON.parse(module.UTF8ToString(module._axiom_js_import_legacy_advance()));
                  if(!reply.ok)throw new AxiomError(reply.code||'IMPORT_FAILED_DISCARD_STAGING',reply.message||reply.code,reply);
                  return reply;
                },false,false);
                update({...result,skipped});
                if(result.phase==='readyForChunk')break;
                await new Promise(resolve=>setTimeout(resolve,0));
              }
            }
            await rpc('close');await stopLegacyWorker(state);
            await enqueue(()=>plannedCall(3),false,false);
            const result=await enqueue(()=>{
              const reply=JSON.parse(module.UTF8ToString(module._axiom_js_import_legacy_advance()));
              if(!reply.ok)throw new AxiomError(reply.code||'IMPORT_FAILED_DISCARD_STAGING');return reply;
            },false,false);
            if(result.phase!=='completed')throw new AxiomError('IMPORT_FAILED_DISCARD_STAGING');
            legacyStaging=false;update(result);changed();schedule();return result.report;
          } catch(error){if(!state.stopped)await cancel().catch(()=>{});
            else if(legacyStaging&&!closing&&!closed)await legacyAction(5).catch(()=>{});throw error;}
        },
        progress:async()=>({...state.progress}),cancel,
      });
    };
    const importLegacyJson=async (value,options={})=>{
      if (!options || typeof options!=='object' || Array.isArray(options) ||
          (options.onProgress!==undefined && typeof options.onProgress!=='function') ||
          (options.signal!==undefined && (!options.signal || typeof options.signal.addEventListener!=='function' ||
                                         typeof options.signal.removeEventListener!=='function')))
        throw new AxiomError('INVALID_ARGUMENT');
      const signal=options.signal;
      if(signal?.aborted)throw new AxiomError('CANCELLED');
      let importer, abortTask;
      const abort=()=>{if(importer)abortTask=importer.cancel().catch(()=>{});};
      signal?.addEventListener('abort',abort,{once:true});
      try {
        importer=await beginLegacyImport({fontId:options.fontId,onProgress:options.onProgress});
        if(signal?.aborted)abort();
        await importer.append(value);return await importer.finish();
      } catch(error) {
        if(signal?.aborted)await abortTask;
        else if(importer)try{await importer.cancel();}catch{}
        throw error;
      } finally {signal?.removeEventListener('abort',abort);}
    };
    const overlayEncoder = new TextEncoder();
    const overlays = Object.freeze({createLayer() {
      if (closed || closing || closeBarrier) throw new AxiomError('CLOSED');
      const layer=call('temporaryOverlay',{action:'create'}).layer;
      let disposed=false;
      const validText=(text,limit)=>typeof text==='string' && text.length<=limit && text.isWellFormed() && overlayEncoder.encode(text).length<=limit;
      const inactive=()=>disposed || closed || closing || closeBarrier;
      const run=(action,args={})=>{
        if(inactive())return {status:'inactive'};
        const result=call('temporaryOverlay',{action,layer,...args});
        if(result.status==='accepted')schedule();
        return result.status==='invalid'?{status:'invalid',reason:'Invalid overlay value or capacity exceeded'}:{status:result.status};
      };
      return Object.freeze({
        set(value){
          if(inactive())return {status:'inactive'};
          if(!value || typeof value!=='object' || !['bounds','cursor','highlight'].includes(value.type) ||
             !validText(value.id,256) || !value.id || typeof value.color!=='string' ||
             !/^#[0-9a-fA-F]{6}$/.test(value.color) ||
             (value.label!==undefined && !validText(value.label,4096)))
            return {status:'invalid',reason:'Invalid overlay value'};
          const copy={id:value.id,type:value.type,color:parseInt(value.color.slice(1),16)};
          if(value.type==='bounds') {
            if(!value.bounds || !['left','top','right','bottom'].every(k=>typeof value.bounds[k]==='number' && Number.isFinite(value.bounds[k])) ||
               value.bounds.left>value.bounds.right || value.bounds.top>value.bounds.bottom)return {status:'invalid',reason:'Invalid bounds'};
            const {left,top,right,bottom}=value.bounds;copy.bounds={left,top,right,bottom};
          } else if(value.type==='cursor') {
            if(!value.position || !['x','y'].every(k=>typeof value.position[k]==='number' && Number.isFinite(value.position[k])))return {status:'invalid',reason:'Invalid position'};
            copy.position={x:value.position.x,y:value.position.y};
          } else {
            if(!Array.isArray(value.ids) || !value.ids.length || value.ids.length>256 ||
               !value.ids.every(id=>typeof id==='string' && /^[0-9a-f]{32}$/.test(id) && !/^0+$/.test(id)))return {status:'invalid',reason:'Invalid object IDs'};
            copy.ids=value.ids.slice();
          }
          if(value.label!==undefined)copy.label=value.label;
          return run('set',{value:copy});
        },
        remove(id){if(inactive())return {status:'inactive'};if(!validText(id,256) || !id)return {status:'invalid',reason:'Invalid overlay id'};return run('remove',{id});},
        clear(){return run('clear');},
        setVisible(visible){if(inactive())return {status:'inactive'};if(typeof visible!=='boolean')return {status:'invalid',reason:'Invalid visibility'};return run('visible',{visible});},
        dispose(){if(!disposed && !closed && !closing && !closeBarrier){call('temporaryOverlay',{action:'dispose',layer});schedule();}disposed=true;},
      });
    }});
    const api={fonts,importLegacyJson,beginLegacyImport,overlays,
      version:SDK_VERSION, canvas:canonical,
      diagnostics:Object.freeze({
        readCacheProfile:()=>call('diagnostics',{action:'readCacheProfile'}).value,
        readCacheUsage:()=>call('diagnostics',{action:'readCacheUsage'}).value,
        readInkPreviewHoldMs:()=>call('diagnostics',{action:'readInkPreviewHoldMs'}).value,
        setInkPreviewHoldMs:async ms=>{
          if(!Number.isInteger(ms) || ms<0 || ms>1000)throw new AxiomError('INVALID_ARGUMENT');
          return enqueue(()=>call('diagnostics',{action:'setInkPreviewHoldMs',ms}).value,false);
        },
        readInkPreviewColor:()=>call('diagnostics',{action:'readInkPreviewColor'}).value,
        setInkPreviewColor:async color=>{
          const value=copyValue(color);
          return enqueue(()=>call('diagnostics',{action:'setInkPreviewColor',color:value}).value,false);
        },
      }),
      readBuildInfo:()=>call('version'),
      readState:()=>call('state').value,
      exportImage:async (options={})=>{
        const keys=['format','scale','padding','quality','background','includePattern','bounds','generation'];
        if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(key=>!keys.includes(key)))throw new AxiomError('INVALID_ARGUMENT');
        const value={};
        for(const key of Object.keys(options)){
          const input=options[key];
          if(key==='format'&&!['png','jpg','jpeg'].includes(input)||
             key==='scale'&&!(typeof input==='number'&&Number.isFinite(input)&&input>0)||
             key==='quality'&&!(typeof input==='number'&&Number.isFinite(input)&&input>=0&&input<=1)||
             key==='padding'&&!(Number.isInteger(input)&&input>=0&&input<=1024)||
             key==='includePattern'&&typeof input!=='boolean'||
             key==='generation'&&!(typeof input==='string'&&/^(0|[1-9][0-9]*)$/.test(input)&&BigInt(input)<=18446744073709551615n)||
             key==='bounds'&&!(Array.isArray(input)&&input.length===4&&input.every(n=>typeof n==='number'&&Number.isFinite(n))&&input[0]<input[2]&&input[1]<input[3])||
             key==='background'&&!(input==='document'||input==='transparent'||Array.isArray(input)&&input.length===4&&input.every(n=>typeof n==='number'&&Number.isFinite(n)&&n>=0&&n<=1)&&input[3]===1))
            throw new AxiomError('INVALID_ARGUMENT');
          value[key]=Array.isArray(input)?[...input]:input;
        }
        if(value.background==='transparent'&&value.format&&value.format!=='png')throw new AxiomError('INVALID_ARGUMENT','Transparent background requires PNG');
        return enqueue(()=>{const result=call('exportImage',{options:value});return {...result.value,bytes:module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size())};},false,false);
      },
      getTouchPolicy:()=>call('touchPolicy',{action:'read'}).value,
      setTouchPolicy:async policy=>{let value;try{value=structuredClone(policy);}catch{throw new AxiomError('INVALID_ARGUMENT');}return enqueue(()=>call('touchPolicy',{action:'set',policy:value}).value,false);},
      resetTouchPolicy:()=>enqueue(()=>call('touchPolicy',{action:'reset'}).value,false),
      readBoardColorMode:()=>call('boardColorMode',{action:'read'}).value,
      setBoardColorMode:async mode=>{
        if(mode!=='light' && mode!=='dark')throw new AxiomError('INVALID_ARGUMENT');
        return enqueue(()=>call('boardColorMode',{action:'set',mode}).value,false);
      },
      readBackground:()=>call('background').value,
      initializeDocumentBackground:async value=>{
        const checked=checkedBackground(value);
        return enqueue(()=>call('initializeDocumentBackground',{value:checked}),false);
      },
      setBackground:async value=>{
        return control({kind:'background',value:checkedBackground(value)});
      },
      copySelection:()=>{const result=call('clipboard',{action:'copy'});return {...result.value,stamp:{owner:id,token:result.value.stamp},bytes:module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size())};},
      cutSelection:stamp=>{let captured;try{captured=structuredClone(owned(stamp).token);}catch(error){return Promise.reject(error instanceof AxiomError?error:new AxiomError('INVALID_ARGUMENT'));}return enqueue(()=>call('clipboard',{action:'cut',stamp:captured}));},
      duplicateSelection:(options={})=>{let value;try{if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(k=>k!=='offset')||options.offset!==undefined&&!(Array.isArray(options.offset)&&options.offset.length===2&&options.offset.every(n=>typeof n==='number'&&Number.isFinite(n))))throw new AxiomError('INVALID_ARGUMENT');value={...structuredClone(options),stamp:call('multi',{action:'read'}).value.stamp};}catch(error){return Promise.reject(error);}return enqueue(()=>call('clipboard',{...value,action:'duplicate'}));},
      pasteObjects:(bytes,options={})=>{if(Object.prototype.toString.call(bytes)!=='[object Uint8Array]'||bytes.length>16777216)return Promise.reject(new AxiomError('INVALID_ARGUMENT'));let value;try{if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(k=>k!='offset')||options.offset!==undefined&&!(Array.isArray(options.offset)&&options.offset.length===2&&options.offset.every(n=>typeof n==='number'&&Number.isFinite(n))))throw new AxiomError('INVALID_ARGUMENT');value={...structuredClone(options),stamp:call('multi',{action:'read'}).value.stamp};}catch(error){return Promise.reject(error);}const captured=bytes.slice();return enqueue(()=>call('clipboard',{...value,action:'paste'},captured));},
      readSelectedShapeType:()=>{const v=call('readSelectedShapeType').value;return {...v,stamp:v.stamp?{owner:id,token:v.stamp}:null};},
      changeShapeType:(kind,stamp)=>{let token;try{if(!['rectangle','ellipse','triangle','diamond','parallelogram'].includes(kind)||!stamp||!stamp.token)throw new AxiomError('INVALID_ARGUMENT');if(stamp.owner!==id)throw new AxiomError('WRONG_RUNTIME');token=structuredClone(stamp.token);}catch(e){return Promise.reject(e);}return enqueue(()=>call('changeShapeType',{kind,stamp:token}),false);},
      readSelection:()=>call('selection').value,
      subscribeOperations:fn=>subscribe('operation',fn),subscribeState:fn=>subscribe('state',fn),
      dispatchEvents:()=>Promise.resolve().then(()=>{if(closed)throw new AxiomError('CLOSED');for(const s of listeners.values())s.paused=false;dispatch();}),
      data:{attach:options=>{const s=call('data',{action:'attach',...options}).value;return {...s,latest:packetValue(s.latest)};},
        status:()=>{const s=call('data',{action:'status'}).value;return {...s,latest:packetValue(s.latest)};},
        readNext:after=>readPacket(after),
        release:packet=>{const result=call('data',{action:'release',packet:packetMetadata(owned(packet))});schedule();return result;},
        reportStatus:(packet,localDurable,cloudSynced)=>{const result=call('data',{action:'report',packet:packetMetadata(owned(packet)),localDurable,cloudSynced});schedule();return result;}},
      selectTool:async name=>{const value=enumValue({ink:0,select:1,objectEraser:2,partialEraser:2,hand:3,text:4},name);return enqueue(()=>{const result=call('control',{kind:'tool',value});if(name.endsWith('Eraser'))call('control',{kind:'eraser',mode:name==='objectEraser'?1:2});return result;});},
      setStickyCreationPreviewOpacity: value => {
        if (value!==null && (typeof value!=='number' || !Number.isFinite(value) || value<0 || value>1))
          return Promise.reject(new AxiomError('INVALID_ARGUMENT'));
        return enqueue(()=>call('setStickyCreationPreviewOpacity',{value}),false).then(()=>undefined);
      },
      setShapeCreationPreviewOpacity: value => {
        if (value !== null && (!value || typeof value !== 'object' || Array.isArray(value) || Object.keys(value).length !== 2 ||
            !Object.hasOwn(value,'strokeMultiplier') || !Object.hasOwn(value,'fillMultiplier') ||
            ![value.strokeMultiplier,value.fillMultiplier].every(v=>typeof v==='number' && Number.isFinite(v) && v>=0 && v<=1)))
          return Promise.reject(new AxiomError('INVALID_ARGUMENT'));
        const copied=value===null?null:{strokeMultiplier:value.strokeMultiplier,fillMultiplier:value.fillMultiplier};
        return enqueue(()=>call('setShapeCreationPreviewOpacity',{value:copied}),false).then(()=>undefined);
      },
      setShapeClickSize: size => {
        if (!size || typeof size !== "object" || Array.isArray(size) || Object.keys(size).length !== 2 ||
            !Object.hasOwn(size, 'width') || !Object.hasOwn(size, 'height') ||
            ![size.width, size.height].every(v => typeof v === "number" && Number.isFinite(v) && v >= 1 && v <= 1000000))
          return Promise.reject(new AxiomError("INVALID_ARGUMENT"));
        const {width, height} = size;
        return enqueue(() => call("setShapeClickSize", {width, height}), false).then(() => undefined);
      },
      selectShape:async name=>control({kind:'shape',value:enumValue({rectangle:0,ellipse:1,triangle:2,line:3,arrow:4,sticky:5,table:6,section:7,diamond:8,parallelogram:9},name)}),
      setSelectionMode:async name=>control({kind:'selectionMode',value:enumValue({point:0,rectangle:1,lasso:2},name)}),
      setInk:options=>control({kind:'ink',...options}),setEraser:options=>control({kind:'eraser',...options}),
      brushPresets:()=>call('presets').value,selectBrush:(profileId,revision)=>control({kind:'preset',profileId,revision}),
      setBrushConfig:value=>control({kind:'inkBrush',value}),readBrushConfig:()=>call('readInkBrush').value,
      setAppearance:options=>control({kind:'appearance',...options}),orderSelection:front=>control({kind:'order',front}),
      setPanConstraint:async value=>control(navigationControl('panConstraint',value)),
      setCanvasBounds:async value=>control(navigationControl('canvasBounds',value)),
      undo:()=>control({kind:'undo'}),redo:()=>control({kind:'redo'}),panBy:(x,y)=>control({kind:'pan',x,y}),
      zoomAt:(x,y,scale)=>control({kind:'zoom',x,y,scale}),fitContent:()=>control({kind:'fit'}),
      fitSelection:()=>control({kind:'fit',target:1}),fitObject:objectId=>control({kind:'fit',target:2,objectId}),
      resizeSelection:(width,height)=>control({kind:'size',width,height}),transformSelection:matrix=>control({kind:'transform',matrix}),
      clearInk:()=>control({kind:'clearInk'}),
      deleteSelection:()=>control({kind:'delete'}),lockSelection:value=>control({kind:'lock',value}),
      setSelectionVisible:value=>control({kind:'visible',value}),unlockSelection:()=>control({kind:'unlock'}),
      createSection:options=>section(0,options),wrapInSection:options=>section(1,options),releaseSection:objectId=>section(2,{objectId}),
      readBoardOverview:()=>call('readBoardOverview').value,
      readSection:objectId=>call('readSection',objectId?{objectId}:{}).value,
      setSectionTitleEditor:(objectId,mode,selectionRevision)=>enqueue(()=>call('section',{action:12,objectId,mode,selectionRevision}),false),
      selectSection:objectId=>section(6,{objectId}),selectSectionChildren:objectId=>section(7,{objectId}),
      reparent:options=>section(3,options),resizeSection:(objectId,boundary)=>section(4,{objectId,boundary}),renameSection:(objectId,title)=>section(5,{objectId,title}),
      group:()=>enqueue(()=>{const s=call('state').value;return call('section',{action:10,objects:s.selected,generation:s.generation,selectionRevision:s.selectionRevision});}),
      ungroup:objectId=>enqueue(()=>{const s=call('state').value;return call('section',{action:11,objectId:objectId??s.primary,generation:s.generation,selectionRevision:s.selectionRevision});}),
      enterGroup:objectId=>enqueue(()=>{const s=call('state').value;return call('section',{action:8,objectId:objectId??s.primary});}),leaveGroup:()=>section(9),
      appearance:{
        read:()=>readAppearance(),
        readDefaults:()=>readAppearance(true),
        patch:(patch,observation=readAppearance())=>appearanceCommand('patch',patch,observation),
        setDefaults:patch=>appearanceCommand('defaults',patch),
        begin:(observation=readAppearance())=>appearanceCommand('begin',undefined,observation),
        updatePreview:(token,patch)=>appearanceCommand('preview',patch,undefined,token),
        commit:token=>appearanceCommand('commit',undefined,undefined,token),
        cancel:token=>appearanceCommand('cancel',undefined,undefined,token)
      },
      table:{
        create:options=>tableCommand('create',options),read:objectId=>call('table',{action:'read',...(objectId?{objectId}:{})}).value,
        select:options=>tableCommand('select',options),
        edit:tableEdit,
        navigate:direction=>tableCommand(enumValue({'1':'next','-1':'previous'},String(direction))),
        insertRow:options=>tableCommand('insertRow',options),insertColumn:options=>tableCommand('insertColumn',options),
        removeRow:options=>tableCommand('removeRow',options),removeColumn:options=>tableCommand('removeColumn',options),
        setRowHeight:options=>tableCommand('rowHeight',options),setColumnWidth:options=>tableCommand('columnWidth',options),
        setCellStyle:options=>tableCommand('cellStyle',options),setGridStyle:options=>tableCommand('gridStyle',options),
        setFill:options=>tableCommand('fill',options),clearContent:options=>tableCommand('clearContent',options)},
      text:{
        importFont:async(bytes, options)=>{
          const args = fontImportArgs(bytes, options);
          const owned = new Uint8Array(bytes);
          return enqueue(()=>call('text', args, owned).value, false);
        },
        readCreationDefaults:()=>call('text',{action:'readCreationDefaults'}).value,
        setCreationDefaults:defaults=>enqueue(()=>call('text',{action:'setCreationDefaults',defaults})),
        read:()=>{if(closed)throw new AxiomError('CLOSED');return text.snapshot();},fonts:()=>{if(closed)throw new AxiomError('CLOSED');return text.fontCatalog();},fontStatus:id=>{if(closed)throw new AxiomError('CLOSED');return text.fontStatus(id);},
        create:(x,y,width=320)=>textIntent(0,{x,y,width}),edit:object=>textIntent(1,{object}),editAtPoint:(x,y)=>textIntent(13,{x,y}),
        replace:(value,range)=>{if(typeof value!=='string'||value.length>65536)return Promise.reject(new AxiomError('INVALID_ARGUMENT'));return enqueue(()=>{const s=text.snapshot();return call('textEdit',{kind:4,token:s.token,range:range??s.selection,units:Array.from({length:value.length},(_,i)=>value.charCodeAt(i))});},false);},
        select:(start,length)=>enqueue(()=>{const s=text.snapshot();return call('textEdit',{kind:5,token:s.token,range:[start,length]});},false),
        selectAll:()=>textIntent(12),backspace:()=>textIntent(8),delete:()=>textIntent(9),moveLeft:()=>textIntent(10),moveRight:()=>textIntent(11),
        escape:()=>textIntent(4),insertParagraph:()=>textIntent(3),setWidth:width=>textIntent(5,{width}),resync:()=>textIntent(7),retry:()=>textIntent(6),
        format:async patch=>{
          if(closed)throw new AxiomError('CLOSED');
          const {phase,hasText,formatObject:object}=text.snapshot();
          await textIntent(15,{format:patch,...(phase===0&&hasText?{object}:{})});
        },
        finish:()=>enqueue(()=>text.finish(),false),completeComposition:()=>enqueue(()=>text.complete(),false)},
      multi:{read:()=>{const p=call('multi',{action:'read'}).value;p.stamp={owner:id,token:p.stamp};return p;},
        readValues:(field,stamp,eligible)=>call('multi',{action:'values',field,stamp:owned(stamp).token,eligible}).value,
        setPermission:mode=>enqueue(()=>call('multi',{action:'permission',mode:enumValue({unconfigured:0,localSingleUser:1,contextUnavailable:2},mode)})),
        setProperty:(field,value,stamp,eligible)=>enqueue(()=>call('multi',{action:'set',field,value,stamp:owned(stamp).token,eligible})),
        setStrokeWidth:(width,stamp,eligible)=>enqueue(()=>call('multi',{action:'width',width,stamp:owned(stamp).token,eligible}))},
      resources:{list:()=>{const value=call('resource',{action:'list'}).value;for(const e of value.entries)if(e.token)e.token.owner=id;return value;},
        readBytes:token=>{call('resource',{action:'bytes',token:owned(token)});return module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size());},
        token:objectId=>{const value=call('resource',{action:'token',objectId}).value;return value?{...value,owner:id}:null;},
        receipt:objectId=>{const value=call('resource',{action:'receipt',objectId}).value;if(value)value.token.owner=id;return value;},
        publish:(token,bytes)=>enqueue(()=>call('resource',{action:'publish',token:owned(token)},bytes),false)},
      importImage:(bytes,mime)=>enqueue(()=>call('image',{action:'import',mime},bytes)),
      readSelectedImage:()=>call('image',{action:'read'}).value,readCrop:()=>call('image',{action:'readCrop'}).value,
      replaceImageById:(bytes,mime,target)=>{let captured,expected;try{if(Object.prototype.toString.call(bytes)!=='[object Uint8Array]'||bytes.byteLength>134217728||!target||typeof target!=='object'||Array.isArray(target)||Object.keys(target).some(k=>k!=='objectId'&&k!=='generation'))throw new AxiomError('INVALID_ARGUMENT');captured=new Uint8Array(bytes);expected=structuredClone(target);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('replaceImageById',{...expected,mime},captured),false);},
      updateTableCell:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectId','rowId','columnId','content','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('updateTableCell',args),false);},
      orderObjects:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectIds','generation','placement'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('orderObjects',args),false);},
      styleObjects:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectIds','generation','patch'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('styleObjects',args),false);},
      replaceImage:(bytes,mime,target)=>{
        if(target===undefined)return enqueue(()=>call('image',{action:'replace',mime},bytes));
        if(Object.prototype.toString.call(bytes)!=='[object Uint8Array]'||bytes.byteLength>134217728)
          return Promise.reject(new AxiomError('INVALID_ARGUMENT'));
        let expected,captured;
        try{expected=structuredClone(target);captured=new Uint8Array(bytes);}
        catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}
        return enqueue(()=>call('image',{action:'replace',mime,target:expected},captured),false);
      },
      resizeImage:(objectId,width,height,freeStretch=false)=>enqueue(()=>call('image',{action:'resize',objectId,width,height,freeStretch})),
      beginCrop:objectId=>enqueue(()=>call('image',{action:'crop',objectId})),
      updateCrop:options=>enqueue(()=>call('image',{action:'update',...options})),
      commitCrop:token=>enqueue(()=>call('image',{action:'done',token})),cancelCrop:token=>enqueue(()=>call('image',{action:'cancel',token})),
      queryObjects:(input={})=>{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>k!=='bounds'&&k!=='kinds'))throw new AxiomError('INVALID_ARGUMENT');return call('queryObjects',input).value;},
      readSceneIndex:()=>call('readSceneIndex').value,
      readSceneBasis:()=>readSceneBasis(api,id),
      exportSceneJson:()=>exportSceneJson(api,id),
      importSceneJson:(scene,options)=>importSceneJson(api,id,scene,options),
      applyScenePatch:(changes,options)=>applyScenePatch(api,id,changes,options),
      importSceneJsonAtomic:(scene,options)=>importSceneJsonAtomic(api,id,args=>enqueue(()=>call('insertSceneShapesAtomic',args),false),scene,options),
      applyScenePatchAtomic:(changes,options)=>applyScenePatchAtomic(api,id,args=>enqueue(()=>call('insertSceneShapesAtomic',args),false),changes,options),
      groupObjects:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>k!=='objectIds'&&k!=='generation'))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('groupObjects',args),false);},
      deleteObjects:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>k!=='objectIds'&&k!=='generation'))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('deleteObjects',args),false);},
      transformObjects:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectIds','matrix','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('transformObjects',args),false);},
      createTextObject:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['x','y','width','content','objectId','generation','expectedFont'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('createTextObject',args),false);},
      updateTextObject:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectId','content','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('updateTextObject',args),false);},
      updateStickyText:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['objectId','content','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('updateStickyText',args),false);},
      readTextObject:objectId=>call('readTextObject',{objectId}).value,
      readPlainText:objectId=>call('readPlainText',{objectId}).value,
      createShape:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['kind','bounds','style','objectId','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('createShape',args),false);},
      readShape:objectId=>call('readShape',{objectId}).value,
      submitStroke:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>!['brush','samples','objectId','generation'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('submitStroke',args),false);},
      readRoundStroke:objectId=>call('readRoundStroke',{objectId}).value,
      insertRoundStroke:input=>{let args;try{args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('insertRoundStroke',args),false);},
      erasePath:input=>{let args;try{if(!input||typeof input!=='object'||Array.isArray(input)||Object.keys(input).some(k=>k!=='points'&&k!=='diameter'))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(input);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('erasePath',args),false);},
      createVectorPath:options=>{let args;try{args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('vectorPath',{action:'create',...args}));},
      readVectorPath:objectId=>call('vectorPath',{action:'read',...(objectId?{objectId}:{})}).value,
      readConnectorDefaults:()=>call('connector',{action:'readDefaults'}).value,
      captureQuickConnectorAppearance:()=>enqueue(()=>call('captureQuickConnectorAppearance'),false).then(()=>undefined),
      setConnectorEndpoint:options=>{let args;try{args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('connector',{...args,action:'endpoint'}),false);},
      setConnectorDecoration:options=>{let args;try{args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('connector',{...args,action:'decoration'}),false);},
      createConnector:options=>{let args;try{if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(k=>!['objectId','generation','transform','style','start','end','routing','bend','startArrow','endArrow','startMarker','endMarker'].includes(k))||(options.generation!==undefined&&!options.objectId))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('connector',{...args,action:'create',objectId:args?.objectId??newId()}),false);},
      readSimpleConnector:objectId=>call('readSimpleConnector',{objectId}).value,
      setConnectorRouting:options=>{let args;try{args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('connector',{...args,action:'routing'}),false);},
      readConnector:objectId=>call('connector',{action:'read',...(objectId?{objectId}:{})}).value,
      createSticky:options=>{let args;try{if(!options||typeof options!=='object'||Array.isArray(options)||Object.keys(options).some(k=>!['objectId','size','x','y','preserveSelection'].includes(k)))throw new AxiomError('INVALID_ARGUMENT');args=structuredClone(options);}catch(error){return Promise.reject(new AxiomError('INVALID_ARGUMENT',String(error)));}return enqueue(()=>call('sticky',{...args,action:'create',objectId:args.objectId??newId()}),!args.preserveSelection);},readSelectedSticky:()=>call('sticky',{action:'read'}).value,
      captureSnapshot:metadata=>enqueue(()=>{const result=call('snapshot',metadata);return {...result,bytes:module.HEAPU8.slice(module._axiom_js_bytes(),module._axiom_js_bytes()+module._axiom_js_size())};}),
      applyRemoteOperation:bytes=>enqueue(()=>call('remote',{},bytes)),
      applyReplayOperation:bytes=>enqueue(()=>call('replay',{},bytes)),
      applyReplayOperations:packets=>enqueue(()=>call('replayBatch',{packets:packets.map(p=>({operationId:p.operationId,bytes:Array.from(p.bytes)}))}).value),
      applyRemoteOperations:packets=>enqueue(()=>call('remoteBatch',{packets:packets.map(p=>({operationId:p.operationId,bytes:Array.from(p.bytes)}))}).value),
      async close(){if(closed)return;if(closing||pendingRestart||pendingReplacement)throw new AxiomError('BUSY');call('cpuPending',{action:'closePreflight'});closing=true;
        try{await tail;if(legacyWorker)await stopLegacyWorker(legacyWorker);if(!legacyStaging)await text.finish();for(const worker of [...cpuWorkers])await worker.close();call('close');unbindCpuWorkerOwner(api);disposeInput?.();disposeInput=undefined;closed=true;cleanup();module.disposeAxiomThreadPool?.();text=undefined;module=null;}
        catch(error){if(['PUBLICATION_PENDING','SHUTDOWN_FAILED','CLOSE_FAILED'].includes(error.code)){closeBarrier=true;disposeInput?.();disposeInput=undefined;text.dispose();}closing=false;schedule();throw error;}}
    };
    listen('keydown',e=>{if(e.key==='Escape'&&!e.isComposing&&call('state').value.interactionMode==='inspect'&&!call('state').value.activeContacts){e.preventDefault();try{call('cancelSelection');changed();}catch(error){emitError(error);}return;}if(e.ctrlKey||e.metaKey||e.altKey||e.isComposing||text.snapshot().phase!==0)return;const t=api.table.read();if(!t.available||!t.editable)return;
      if(e.key==='Tab'){e.preventDefault();void api.table.navigate(e.shiftKey?-1:1).catch(emitError);}
      if(e.key==='Enter'){e.preventDefault();void api.table.edit({objectId:t.objectId,rowId:t.rowId,columnId:t.columnId}).catch(emitError);}
    });
    bindCpuWorkerOwner(api,{basis:()=>call('cpuWorkerGrant',{action:'basis'}).words,assetBaseURL:new URL('internal/',assets),reserve:(executor,bytes)=>{if(closed||closing)throw new AxiomError('CLOSED');return call('cpuWorkerGrant',{action:'reserve',executor,bytes}).token;},release:(executor,token)=>call('cpuWorkerGrant',{action:'release',executor,token}),observe:()=>call('cpuWorkerGrant',{action:'observe',executor:'1'}),attach:worker=>cpuWorkers.add(worker),detach:worker=>cpuWorkers.delete(worker)});
    pendingRoot=api;
    if(call('cpuPending',{action:'status'}).capability){
      try{pendingFactory=(await import('./internal/cpu-worker-client.mjs')).createCpuWorker;pendingWorker=await pendingFactory(api);call('cpuPending',{action:'bind',executor:pendingWorker.status().executor});}
      catch(error){pendingWorker=null;emitError(error);}
    }
    anchorHosts.set(api, () => {
      if (closing || closed || closeBarrier) throw new AxiomError(closed ? 'CLOSED' : 'BUSY');
      anchorLayer ??= attachAnchorLayer(mount, submittedViewport, () => { anchorLayer = undefined; }, newId);
      return anchorLayer.api;
    });
    openingRestore = false;
    schedule();return Object.freeze(api);
  } catch(error) {try{if(module)call('close');}catch{}module?.disposeAxiomThreadPool?.();closed=true;cleanup();throw error;}
}

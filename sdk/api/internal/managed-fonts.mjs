import {AxiomError} from '../axiom.mjs';

const maxCacheBytes = 48 * 1024 * 1024;
const cache = new Map();
const inflight = new Map();
let cachedBytes = 0;
const loaderIds = new WeakMap();
let nextLoaderId = 0;

function saveBytes(key, bytes) {
  if (cache.has(key)) return;
  while (cachedBytes + bytes.byteLength > maxCacheBytes) {
    const oldest = cache.keys().next().value;
    cachedBytes -= cache.get(oldest).byteLength;
    cache.delete(oldest);
  }
  cache.set(key, bytes);
  cachedBytes += bytes.byteLength;
}

export function fontAssetSource(baseURL, loader) {
  if (loader !== undefined) {
    if (typeof loader !== 'function') throw new AxiomError('INVALID_ARGUMENT', 'Expected a font asset loader');
    if (!loaderIds.has(loader)) loaderIds.set(loader, ++nextLoaderId);
  }
  const base = baseURL === undefined ? null : new URL(baseURL);
  return asset => {
    const path = 'fonts/' + asset.path;
    if (loader) return {
      key: 'loader:' + loaderIds.get(loader) + ':' + path,
      read: report => loader(path, asset.byteLength, report),
    };
    if (base) {
      const url = new URL(path, base);
      return {key: url.href, read: report => fetchFont(url, asset.byteLength, report)};
    }
    throw new AxiomError('FONT_DOWNLOAD_FAILED', 'Configure the font asset source');
  };
}

async function fetchFont(url, expected, report) {
  const response = await fetch(url.href);
  if (!response.ok) throw new AxiomError('FONT_DOWNLOAD_FAILED', 'HTTP ' + response.status);
  const length = response.headers.get('content-length');
  const encoding = response.headers.get('content-encoding');
  // A CORS-filtered response can hide Content-Encoding while exposing
  // Content-Length. Treat only reliably decoded lengths as totals.
  const total = (encoding === 'identity' || (!encoding && response.type === 'basic')) &&
    length !== null && Number(length) === expected ? expected : null;
  if (typeof response.body?.getReader !== 'function') {
    const bytes = new Uint8Array(await response.arrayBuffer());
    report(bytes.length, total);
    return bytes;
  }
  const reader = response.body.getReader();
  const bytes = new Uint8Array(expected);
  let loaded = 0;
  try {
    while (true) {
      const {value, done} = await reader.read();
      if (done) break;
      if (value.byteLength > expected - loaded) throw new AxiomError('FONT_DOWNLOAD_FAILED', 'Font size mismatch');
      bytes.set(value, loaded);
      loaded += value.byteLength;
      report(loaded, total);
    }
    if (loaded !== expected) throw new AxiomError('FONT_DOWNLOAD_FAILED', 'Font size mismatch');
    return bytes;
  } catch (error) {
    await reader.cancel().catch(() => {});
    throw error;
  } finally {
    reader.releaseLock();
  }
}

async function acquire(source, asset, observer) {
  const {key: locator, read} = source(asset);
  const key = locator + '\n' + asset.sha256;
  const cached = cache.get(key);
  if (cached) {
    cache.delete(key);
    cache.set(key, cached);
    return {bytes: cached, verified() {}, release() {}};
  }

  let flight = inflight.get(key);
  if (!flight) {
    flight = {observers: new Set(), users: 0, done: false, progress: null};
    const report = (loaded, total) => {
      if (flight.done || !Number.isSafeInteger(loaded) || loaded < 0 || loaded > asset.byteLength ||
          loaded <= (flight.progress?.loadedBytes ?? -1)) return;
      const progress = {phase: 'downloading', loadedBytes: loaded,
        totalBytes: total === asset.byteLength ? total : null};
      flight.progress = progress;
      for (const listener of flight.observers) listener(progress);
    };
    flight.promise = Promise.resolve().then(() => read(report)).then(bytes => {
      if (Object.prototype.toString.call(bytes) !== '[object Uint8Array]' ||
          bytes.byteLength !== asset.byteLength) throw new AxiomError('FONT_DOWNLOAD_FAILED', 'Font size mismatch');
      // A custom loader can retain and reuse its buffer.
      return new Uint8Array(bytes);
    }).finally(() => { flight.done = true; });
    inflight.set(key, flight);
  }
  ++flight.users;
  const release = () => {
    flight.observers.delete(observer);
    if (--flight.users === 0) inflight.delete(key);
  };
  if (!flight.done) {
    flight.observers.add(observer);
    if (flight.progress) observer(flight.progress);
  }
  try {
    const bytes = await flight.promise;
    flight.observers.delete(observer);
    return {bytes, verified: () => saveBytes(key, bytes), release};
  } catch (error) {
    release();
    throw error;
  }
}

function loadOptions(keyOrOptions, options) {
  const keyed = typeof keyOrOptions === 'string';
  const value = (keyed ? options : keyOrOptions);
  if ((!keyed && options !== undefined) || (value !== undefined &&
      (Object.prototype.toString.call(value) !== '[object Object]' ||
       Object.keys(value).some(key => key !== 'onProgress') ||
       (value.onProgress !== undefined && typeof value.onProgress !== 'function'))))
    throw new AxiomError('INVALID_ARGUMENT', 'Expected an optional font progress callback');
  return {key: keyed ? keyOrOptions : undefined, onProgress: value?.onProgress};
}

export function createManagedFonts({list, plan, bind, source, isOpen, onObserverError}) {
  const observerError = error => { try { onObserverError(error); } catch {} };
  return Object.freeze({
    list,
    async load(keyOrOptions, options) {
      const {key, onProgress} = loadOptions(keyOrOptions, options);
      const {requested, pending, failed: unavailable} = await plan(key);
      const loaded = [], failed = [...unavailable];
      const errors = new Map(failed.map(item => [item.fontId, item.reason]));
      const fail = (fontId, reason) => { failed.push({fontId, reason}); errors.set(fontId, reason); };

      for (const asset of pending) {
        const {fontId, label, key} = asset;
        if (errors.has(asset.fallback)) {
          fail(fontId, 'binding-failed');
          continue;
        }
        const progress = event => {
          if (onProgress && isOpen()) {
            try {
              const result = onProgress({key, label, fontId, ...event});
              result?.catch?.(observerError);
            } catch (error) { observerError(error); }
          }
        };
        let file;
        if (asset.path !== null) {
          try { file = await acquire(source, asset, progress); }
          catch { fail(fontId, 'download-failed'); continue; }
        }
        try {
          progress({phase: 'binding'});
          if (await bind(fontId, file?.bytes)) {
            file?.verified();
            loaded.push({key, label, fontId});
          }
        } catch (error) {
          fail(fontId, error.code === 'FONT_BYTES_REJECTED' ? 'download-failed' : 'binding-failed');
        } finally {
          file?.release();
        }
      }
      if (requested) {
        if (failed.length) {
          const download = failed.some(item => item.reason === 'download-failed');
          const reason = download ? 'download-failed' : errors.get(requested.fontId) ?? failed[0].reason;
          const code = download ? 'FONT_DOWNLOAD_FAILED' : 'FONT_BINDING_FAILED';
          throw new AxiomError(code, code, {fontId: requested.fontId, reason, failed});
        }
        return requested;
      }
      return {loaded, failed};
    },
  });
}

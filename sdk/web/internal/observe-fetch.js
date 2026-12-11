// Emscripten puts --pre-js inside its modularized factory. Keep the original
// loader's request options, streaming compiler and ArrayBuffer retry.
function fetch(url, options) {
  const response = globalThis.fetch(url, options);
  return Module['axiomObserveFetch']?.(url, response) ?? response;
}

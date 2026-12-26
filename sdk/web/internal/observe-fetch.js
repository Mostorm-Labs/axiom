// Emscripten puts --pre-js inside its modularized factory. Keep the original
// loader's request options, streaming compiler and ArrayBuffer retry.
function fetch(url, options) {
  // Snapshot Resource Timing before the browser starts the request. A busy
  // fetch can return its promise well after the resource's startTime.
  const request = () => globalThis.fetch(url, options);
  return Module['axiomObserveFetch'] ? Module['axiomObserveFetch'](url, request) : request();
}

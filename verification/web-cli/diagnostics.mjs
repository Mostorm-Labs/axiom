// Metadata only: all timestamps are Unix milliseconds, so the Python server
// and the page-target CDP events can be correlated without logging payloads.
export function diagnostics() {
  const buckets = {client: [], server: [], lifecycle: [], failures: []};
  const limits = {client: 256, server: 256, lifecycle: 64, failures: 64};
  const dropped = {client: 0, server: 0, lifecycle: 0, failures: 0};
  return {
    add(bucket, event) {
      const list = buckets[bucket];
      if (list.length === limits[bucket]) { list.shift(); dropped[bucket]++; }
      list.push(event);
    },
    dump() {
      return JSON.stringify({coverage: 'CDP page target only; worker-target requests may be absent', dropped, ...buckets});
    },
  };
}

export function localPath(url, origin) {
  try {
    const parsed = new URL(url);
    if (parsed.origin !== origin) return null;
    const p = parsed.pathname;
    return !p.includes('..') && /^\/(?:sdk\/[A-Za-z0-9_./-]{1,160}|(?:|main\.mjs|cli\.mjs|style\.css|favicon\.ico))$/.test(p) ? p : '<other>';
  } catch { return null; }
}

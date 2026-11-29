// Private startup handoff between the diagnostic page and its emscripten loader.
const profiles = Object.freeze({low: 1, medium: 2, high: 3});
const requests = new WeakMap();
const receipts = new WeakMap();

export function configureDiagnosticMount(mount, profile) {
  if (!Object.hasOwn(profiles, profile)) throw new Error('无效的诊断缓存档位。');
  requests.set(mount, profiles[profile]);
}

export function cacheRequest(mount) {
  return requests.get(mount) ?? profiles.high;
}

export function reportCacheLimits(mount, optionalMiB, sharedMiB, entryMiB) {
  receipts.set(mount, Object.freeze({optionalMiB, sharedMiB, entryMiB}));
}

export function readCacheLimits(mount) {
  const limits = receipts.get(mount);
  if (!limits) throw new Error('Runtime 未返回诊断缓存档位。');
  return limits;
}

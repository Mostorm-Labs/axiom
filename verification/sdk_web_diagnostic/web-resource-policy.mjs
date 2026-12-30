// Runs via page.evaluate in an isolated document with the real desktop Web SDK.
export async function verifyWebResourcePolicy(sdkUrl) {
  const {createRuntime} = await import(sdkUrl);
  const mount = document.createElement('div');
  Object.assign(mount.style, {width: '120px', height: '80px'});
  document.body.append(mount);
  const standard = [512, 1536, 64];
  const cases = [
    ['large', {}],
    ['low memory', {memory: 2}],
    ['missing memory', {memory: undefined}],
    ['missing screen', {display: undefined}],
    ['small', {display: {width: 800, height: 600}}],
    ['zoomed portrait', {display: {width: 600, height: 800}, dpr: 1.25}],
    ['legacy Win32', {platform: undefined, legacy: 'Win32'}],
    ['macOS', {platform: 'macOS'}],
    ['Android', {platform: 'Android', memory: 2}],
    ['iOS', {platform: undefined, legacy: 'iPhone'}],
    ['no hints', {platform: undefined, memory: undefined, display: undefined}],
    ['explicit high', {profile: 'high'}, [256, 512, 64]],
    ['explicit low', {profile: 'low'}, [32, 96, 8]],
  ];
  const set = (owner, key, value) => Object.defineProperty(owner, key, {value, configurable: true});
  const results = [];
  for (const [name, overrides, expected = standard] of cases) {
    const hints = {platform: 'Windows', legacy: '', memory: 8,
      display: {width: 2560, height: 1440}, dpr: 1, ...overrides};
    set(navigator, 'userAgentData', hints.platform && {platform: hints.platform});
    set(navigator, 'platform', hints.legacy);
    set(navigator, 'deviceMemory', hints.memory);
    set(globalThis, 'screen', hints.display);
    set(globalThis, 'devicePixelRatio', hints.dpr);
    const errors = [];
    const options = {mount, permission: 'localSingleUser', onError: error => errors.push(error.message),
      diagnostics: hints.profile ? {cacheProfile: hints.profile} : undefined};
    let snapshot;
    for (const phase of ['open', 'restore']) {
      const runtime = await createRuntime({...options, ...snapshot});
      try {
        const {profile, limits} = runtime.diagnostics.readCacheProfile();
        const actual = [limits.optionalBytes, limits.sharedBytes, limits.entryBytes];
        if (profile !== (hints.profile ?? 'default') ||
            actual.some((bytes, i) => bytes !== expected[i] * 1024 * 1024)) {
          throw new Error(`${name} ${phase}: ${profile} limits ${actual}, expected ${expected} MiB`);
        }
        results.push({name, phase, profile, limits, version: runtime.readBuildInfo().sdkVersion});
        if (phase === 'open') {
          const {documentId, generation} = runtime.readState();
          const meta = {documentRevision: '1', recoveryFrontier: [8, 1, 16, 1, 24, 1]};
          const {bytes, checkpointDigest} = await runtime.captureSnapshot({...meta, generation});
          snapshot = {documentId, restore: {bytes, metadata: {...meta, checkpointDigest, resourceBinding: '1'}}};
        }
      } finally {
        await runtime.close();
      }
      if (errors.length) throw new Error(`${name} ${phase}: ${errors.join(', ')}`);
    }
  }
  return results;
}

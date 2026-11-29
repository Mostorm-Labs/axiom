import createModule from './diagnostic-engine/axiom.mjs';
import {cacheRequest, reportCacheLimits} from '../diagnostics/cache-profile.mjs';

export default async function loadDiagnosticEngine(options) {
  const mount = options.canvas.parentElement;
  const module = await createModule({
    ...options,
    onDiagnosticCache: (...limits) => reportCacheLimits(mount, ...limits),
  });
  if (!module._axiom_diagnostic_set_cache_profile(cacheRequest(mount)))
    throw new Error('Runtime 拒绝了诊断缓存档位。');
  return module;
}

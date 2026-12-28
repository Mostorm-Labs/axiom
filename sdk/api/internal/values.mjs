import {AxiomError} from '../axiom.mjs';

export function copyDiagnosticsOptions(options) {
  if (options === undefined) return undefined;
  const value = copyValue(options);
  if (Object.prototype.toString.call(value) !== '[object Object]' ||
      Object.keys(value).some(key => key !== 'cacheProfile') ||
      (value.cacheProfile !== undefined && !['low', 'medium', 'high', 'higher', 'extreme', 'maximum', 'ultra', 'unlimited'].includes(value.cacheProfile))) {
    throw new AxiomError('INVALID_ARGUMENT', 'Expected diagnostics.cacheProfile');
  }
  return value.cacheProfile === undefined ? {} : {cacheProfile: value.cacheProfile};
}

export function fontImportArgs(bytes, options = {}) {
  if (Object.prototype.toString.call(bytes) !== '[object Uint8Array]' ||
      !bytes.byteLength || bytes.byteLength > 32 * 1024 * 1024 ||
      Object.prototype.toString.call(options) !== '[object Object]' ||
      Object.keys(options).some(key => key !== 'fallback')) {
    throw new AxiomError('INVALID_ARGUMENT', 'Expected non-empty font bytes up to 32 MiB and an optional fallback');
  }
  const {fallback} = options;
  if (fallback !== undefined && (typeof fallback !== 'string' || !/^[0-9a-f]{32}$/.test(fallback)))
    throw new AxiomError('INVALID_ARGUMENT', 'Expected a fallback font ID');
  return fallback === undefined ? {action: 'importFont'} : {action: 'importFont', fallback};
}

// The portable contract contains value DTOs and owned byte arrays only. Hermes
// need not provide the browser structuredClone API for control admission.
export function copyValue(value, ancestors = new Set()) {
  if (value === null || value === undefined || ['string', 'boolean'].includes(typeof value)) return value;
  if (typeof value === 'number' && Number.isFinite(value)) return value;
  if (Object.prototype.toString.call(value) === '[object Uint8Array]') return new Uint8Array(value);
  if (typeof value !== 'object' || ancestors.has(value)) throw new AxiomError('INVALID_ARGUMENT', 'Expected an acyclic value DTO');
  if (!Array.isArray(value) && Object.getPrototypeOf(value) !== Object.prototype && Object.getPrototypeOf(value) !== null)
    throw new AxiomError('INVALID_ARGUMENT', 'Expected a plain value DTO');
  ancestors.add(value);
  try {
    return Array.isArray(value) ? value.map(v => copyValue(v, ancestors))
      : Object.fromEntries(Object.entries(value).map(([key, v]) => [key, copyValue(v, ancestors)]));
  } finally { ancestors.delete(value); }
}

// Group requests retain the complete caller basis; the SDK-owner token is
// checked locally and the remaining stamp is verified by the Runtime Session.
export function intentGroupArgs(owner, input, mode = 'basic') {
  const value=copyValue(input);
  const keys=mode==='transform'?['groupId','batchId','basis','objectIds','matrix']:
    mode==='shapes'?['groupId','batchId','basis','objects']:['groupId','basis'];
  if(!value || typeof value!=='object' || Array.isArray(value) || Object.keys(value).length!==keys.length ||
      keys.some(key=>!Object.hasOwn(value,key)) || !value.basis || typeof value.basis!=='object' || Array.isArray(value.basis))
    throw new AxiomError('INVALID_ARGUMENT');
  if(value.basis.owner!==owner) throw new AxiomError('WRONG_RUNTIME');
  const {owner:ignored,...basis}=value.basis;
  return {...value,basis};
}

// The host supplies the creation receipt, basis, permission and budget.
// Bound the untrusted instruction before copying or serializing its contents.
function templateInstruction(script, budget) {
  if (!Array.isArray(script) || !script.length) throw new AxiomError('INVALID_ARGUMENT');
  if (script.length !== 1 || budget !== 1) throw new AxiomError('BUDGET_EXCEEDED');
  const step = Object.getOwnPropertyDescriptor(script,'0')?.value;
  if (!step || typeof step !== 'object' || Array.isArray(step)) throw new AxiomError('INVALID_ARGUMENT');
  const field = key=>Object.getOwnPropertyDescriptor(step,key)?.value;
  const op = field('op'), target = field('target');
  if (typeof target !== 'string' || !/^[0-9a-f]{32}$/.test(target)) throw new AxiomError('INVALID_ARGUMENT');
  const count = Reflect.ownKeys(step).length;
  if (op === 'clearOpacity' && count === 2) return [{op,target}];
  if (op !== 'setOpacity' || count !== 3) throw new AxiomError('PERMISSION_DENIED');
  const value = field('value');
  if (!Number.isFinite(value)) throw new AxiomError('INVALID_ARGUMENT');
  return [{op,target,value}];
}

export function templateMethods(owner, send) {
  const invoke = async (command, input, fields) => {
    if (!input || Object.keys(input).length !== fields.length + 1 ||
        !Object.hasOwn(input,'basis') || !fields.every(k=>Object.hasOwn(input,k)))
      throw new AxiomError('INVALID_ARGUMENT');
    const basis = copyValue(input.basis);
    if (basis?.owner !== owner) throw new AxiomError('WRONG_RUNTIME');
    delete basis.owner;
    const args = {basis};
    for (const key of fields) {
      args[key] = key === 'script' ? templateInstruction(input.script,args.budget) : copyValue(input[key]);
    }
    return (await send(command,args)).value;
  };
  return {
    readTemplatePermission:input=>invoke('readTemplatePermission',input,[]),
    instantiateTemplate:input=>invoke('instantiateTemplate',input,['permissionRevision','template','theme']),
    readTemplateInstance:input=>invoke('readTemplateInstance',input,['permissionRevision','instanceId']),
    runTemplateScript:input=>invoke('runTemplateScript',input,['permissionRevision','creation','budget','script']),
  };
}

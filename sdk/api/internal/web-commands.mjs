import {AxiomError} from '../axiom.mjs';
import {copyValue} from './values.mjs';
import {validateSceneJson} from './scene-json.mjs';
import schema from './web-command-schema.mjs';

const methods = Object.freeze({live_read:'scene.read',live_import:'scene.import',live_patch:'scene.patch',live_patch_atomic:'scene.patchAtomic',live_screenshot:'scene.screenshot'});
const functions = Object.freeze({'scene.read':'exportSceneJson','scene.import':'importSceneJson','scene.patch':'applyScenePatch','scene.patchAtomic':'applyScenePatchAtomic','scene.screenshot':'exportImage'});
const write = method => ['scene.import','scene.patch','scene.patchAtomic'].includes(method);
const object = x => x !== null && typeof x === 'object' && !Array.isArray(x);
const exact = (x, keys) => object(x) && Object.keys(x).length === keys.length && keys.every(k=>Object.hasOwn(x,k));
// W0 schemas describe value shapes; semantic Scene validation remains the SDK owner.
const matches = (value, rule) => {
  if(rule.$ref) return matches(value,schema[rule.$ref.split("/").at(-1)]);
  if(rule.type==="object") {
    if(!object(value) || (rule.required||[]).some(k=>!Object.hasOwn(value,k))) return false;
    if(rule.additionalProperties===false && Object.keys(value).some(k=>!Object.hasOwn(rule.properties||{},k))) return false;
    return Object.entries(rule.properties||{}).every(([k,v])=>!Object.hasOwn(value,k)||matches(value[k],v));
  }
  if(rule.type==="array") return Array.isArray(value) && (rule.maxItems===undefined||value.length<=rule.maxItems) && value.every(x=>matches(x,rule.items||{}));
  if(rule.type==="string") return typeof value==="string" && (rule.minLength===undefined||[...value].length>=rule.minLength) && (rule.maxLength===undefined||[...value].length<=rule.maxLength) && (!rule.pattern||new RegExp(rule.pattern).test(value));
  return rule.type===undefined;
};
const validTarget = x => matches(x,schema.LiveTarget);
const validBasis = x => matches(x,schema.LiveBasis);
const targetKey = x => JSON.stringify([x.sessionId,x.canvasId,x.connectionId]);
const equal = (a,b) => {
  if (a === b) return true;
  if (!object(a) || !object(b)) return false;
  const ak=Object.keys(a).sort(), bk=Object.keys(b).sort();
  return ak.length===bk.length && ak.every((k,i)=>k===bk[i] && equal(a[k],b[k]));
};
const fail = code => {throw new AxiomError(code);};
const allowed = (entry, permission) => {try {return entry.authorize(permission,copyValue(entry.target)) === true;} catch {return false;}};

// Host-supplied controllers and grants are the only routes. No document, history,
// policy, token or Runtime implementation is owned by this adapter.
export function createWebCommandClient() {
  const entries=new Map();
  const lookup = target => {
    if (!validTarget(target)) fail('INVALID_ARGUMENTS');
    const entry=entries.get(targetKey(target));
    if (!entry || entry.revoked) fail('LIVE_TARGET_UNAVAILABLE');
    return entry;
  };
  const supported = async entry => {
    let atomic=false;
    if (typeof entry.controller.readBuildInfo === 'function') {
      const info=await entry.controller.readBuildInfo();
      atomic=info?.features?.scenePatchAtomic===1;
    }
    return Object.values(methods).filter(method=>typeof entry.controller[functions[method]] === 'function' && (method!=='scene.patchAtomic'||atomic));
  };
  const register = options => {
    if(!exact(options,["target","controller","authorize"])) fail("INVALID_ARGUMENTS");
    const {target,controller,authorize}=options;
    if (!validTarget(target) || !object(controller) || typeof authorize !== 'function') fail('INVALID_ARGUMENTS');
    const key=targetKey(target);
    if(entries.has(key)) fail('LIVE_TARGET_ALREADY_REGISTERED');
    for(const [oldKey,old] of entries) if(old.target.sessionId===target.sessionId && old.target.canvasId===target.canvasId) {old.revoked=true;old.basis=undefined;entries.delete(oldKey);}
    const entry={target:copyValue(target),controller,authorize,revoked:false,busy:false,basis:undefined};
    entries.set(key,entry);
    return () => {entry.revoked=true;entry.basis=undefined;if(entries.get(key)===entry) entries.delete(key);};
  };
  const capabilities = async target => {
    const entry=lookup(copyValue(target));
    if (!allowed(entry,'read')) fail('LIVE_ACCESS_DENIED');
    const available=await supported(entry);
    if(entry.revoked || !allowed(entry,'read')) fail('LIVE_ACCESS_DENIED');
    return {contractVersion:'0.1.0',target:copyValue(entry.target),methods:available,permissions:{read:true,write:allowed(entry,'write')}};
  };
  const execute = async request => {
    const r=copyValue(request);
    if(!object(r) || typeof r.command!=='string' || !Object.hasOwn(methods,r.command)) fail('INVALID_ARGUMENTS');
    const method=methods[r.command], keys=['command','target',...(write(method)?['basis',method==='scene.import'?'scene':'changes']:[])];
    const {command,...params}=r;
    if(!exact(r,keys) || !matches(params,schema[command])) fail('INVALID_ARGUMENTS');
    if(method==='scene.import') {if(!object(r.scene)) fail('INVALID_ARGUMENTS');validateSceneJson(r.scene);}
    if(method==='scene.patch'||method==='scene.patchAtomic') {
      if(!Array.isArray(r.changes)||r.changes.length>4096||!r.changes.every(object)) fail('INVALID_ARGUMENTS');
    }
    const entry=lookup(r.target);
    if(!allowed(entry,write(method)?'write':'read')) fail('LIVE_ACCESS_DENIED');
    if(entry.busy) fail('LIVE_BUSY_NOT_DISPATCHED');
    entry.busy=true;
    try {
      const available=await supported(entry);
      if(entry.revoked || !allowed(entry,write(method)?'write':'read')) fail('LIVE_ACCESS_DENIED');
      if(!available.includes(method)) fail('LIVE_CAPABILITY_UNSUPPORTED');
      if(write(method) && entry.basis===undefined) fail('LIVE_READ_REQUIRED_NOT_DISPATCHED');
      if(write(method) && !equal(entry.basis,r.basis)) fail('LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
      if(write(method)||method==='scene.read') entry.basis=undefined;
      let result;
      try {
        if(method==='scene.read') result=await entry.controller.exportSceneJson();
        else if(method==='scene.import') result=await entry.controller.importSceneJson(r.scene,{basis:r.basis});
        else if(method==='scene.patch') result=await entry.controller.applyScenePatch(r.changes,{basis:r.basis});
        else if(method==='scene.patchAtomic') result=await entry.controller.applyScenePatchAtomic(r.changes,{basis:r.basis});
        else result=await entry.controller.exportImage({format:'png'});
      } catch(error) {
        if(write(method)) fail('LIVE_WRITE_OUTCOME_UNKNOWN');
        throw error;
      }
      if(method==='scene.read' && validBasis(result?.basis) && !entry.revoked && allowed(entry,'read')) entry.basis=copyValue(result.basis);
      if(method==='scene.screenshot' && (result?.mimeType!=='image/png' || !(result.bytes instanceof Uint8Array) || result.bytes.byteLength>8388608)) fail('LIVE_SCREENSHOT_INVALID_OR_TOO_LARGE');
      return copyValue(result);
    } finally {entry.busy=false;}
  };
  const batch = request => {
    if(!object(request) || Object.keys(request).some(k=>!["target","basis","changes","atomic"].includes(k)) || (request.atomic!==undefined && typeof request.atomic!=="boolean")) return Promise.reject(new AxiomError("INVALID_ARGUMENTS"));
    const {target,basis,changes,atomic=false}=request;
    return execute({command:atomic?"live_patch_atomic":"live_patch",target,basis,changes});
  };
  return Object.freeze({register,capabilities,execute,batch});
}

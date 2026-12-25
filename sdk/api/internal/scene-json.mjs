import {copyValue} from './values.mjs';
import {AxiomError} from '../axiom.mjs';
// Draft Scene JSON v1 validation and bounded additive import/export.
const idPattern = /^(?!0{32}$)[0-9a-f]{32}$/;
const decimalPattern = /^(0|[1-9][0-9]*)$/;
const isObject = value => value !== null && typeof value === 'object' && !Array.isArray(value);
const finite = value => typeof value === 'number' && Number.isFinite(value);
const number = (value, min, max) => finite(value) && value >= min && value <= max;
const tuple = (value, length, check) => Array.isArray(value) && value.length === length && value.every(check);
const id = value => typeof value === 'string' && idPattern.test(value);
const keys = (value, required, optional = []) => isObject(value) && required.every(k => Object.hasOwn(value, k)) &&
  Object.keys(value).every(k => required.includes(k) || optional.includes(k));
const targetFields=['runtimeEpoch','viewId','viewEpoch','attachmentEpoch'];
const sameBasis = (a,b) => keys(a,['owner','documentId','target','generation']) && keys(a.target,targetFields) &&
  a.owner===b.owner && a.documentId===b.documentId && a.generation===b.generation && targetFields.every(k=>a.target[k]===b.target[k]);
// Cancellation is observed between completed incremental submissions. The
// signal is borrowed; all other request values are copied before any await.
const sceneOptions = value => {
  if (!keys(value, ['basis'], ['signal']) || !isObject(value.basis) ||
      (value.signal !== undefined && (!value.signal || typeof value.signal.aborted !== 'boolean')))
    throw new AxiomError('INVALID_ARGUMENT');
  return {basis:copyValue(value.basis),signal:value.signal};
};
const cancelledSignal=Symbol('cancelled signal'),invalidSignal=Symbol('invalid signal');
const checkCancellation = signal => {
  if (signal === undefined) return false;
  try {
    const aborted=signal.aborted;
    if(aborted===true) throw cancelledSignal;
    if(aborted===false) return;
  } catch (error) {
    if(error===cancelledSignal) throw error;
  }
  throw invalidSignal;
};
export async function readSceneBasis(source, owner) {
  const state=await source.readState();
  return {owner,documentId:state.documentId,target:Object.fromEntries(targetFields.map(k=>[k,state.target[k]])),generation:state.generation};
}
const coordinate = value => number(value, -1e7, 1e7);
const color = value => tuple(value, 4, x => number(x, 0, 1));
const matrix = value => tuple(value, 6, coordinate);
const utf8Size = value => {
  let size=0;
  for (const character of value) {const code=character.codePointAt(0);size+=code<0x80?1:code<0x800?2:code<0x10000?3:4;}
  return size;
};
const endpoint = value => {
  if (keys(value, ['point'])) return tuple(value.point, 2, coordinate);
  if (keys(value, ['objectId', 'port'])) return id(value.objectId) && [1, 2, 3, 4].includes(value.port);
  if (keys(value, ['objectId', 'hint'])) return id(value.objectId) && tuple(value.hint, 2, x => number(x, 0, 1)) && (value.hint[0] !== .5 || value.hint[1] !== .5);
  return keys(value, ['objectId']) && id(value.objectId);
};
const shapeStyle = value => keys(value, ['fill', 'stroke', 'fillEnabled', 'strokeEnabled', 'strokeWidth', 'opacity']) &&
  color(value.fill) && color(value.stroke) && typeof value.fillEnabled === 'boolean' && typeof value.strokeEnabled === 'boolean' &&
  finite(value.strokeWidth) && Number.isFinite(Math.fround(value.strokeWidth)) && Math.fround(value.strokeWidth) > 0 && number(value.opacity, 0, 1);
const connectorStyle = value => keys(value,['stroke','opacity']) && number(value.opacity,0,1) &&
  (value.stroke===null || (keys(value.stroke,['color','width']) && color(value.stroke.color) && finite(value.stroke.width) && value.stroke.width>0));
const validateObject = value => {
  if (!isObject(value) || !id(value.id) || !matrix(value.transform)) return false;
  switch (value.kind) {
    case 'shape': return keys(value, ['id', 'kind', 'transform', 'shape', 'width', 'height', 'style']) &&
      ['rectangle', 'ellipse', 'triangle', 'diamond', 'parallelogram'].includes(value.shape) &&
      number(value.width, Number.MIN_VALUE, 1e7) && number(value.height, Number.MIN_VALUE, 1e7) && shapeStyle(value.style);
    case 'text': return keys(value, ['id', 'kind', 'transform', 'content', 'width', 'fontId']) && id(value.fontId) &&
      typeof value.content === 'string' && value.content.length > 0 && utf8Size(value.content) <= 65536 && number(value.width, Number.MIN_VALUE, 1e7);
    case 'roundStroke': return keys(value, ['id', 'kind', 'transform', 'brush', 'seed', 'knots']) &&
      keys(value.brush, ['size', 'color', 'opacity', 'roundMode', 'pressureSource']) &&
      number(value.brush.size, Number.MIN_VALUE, 4096) && color(value.brush.color) && number(value.brush.opacity, 0, 1) &&
      [1, 2].includes(value.brush.roundMode) && [1, 2].includes(value.brush.pressureSource) &&
      typeof value.seed === 'string' && value.seed.length <= 20 && decimalPattern.test(value.seed) && BigInt(value.seed) <= 18446744073709551615n &&
      Array.isArray(value.knots) && value.knots.length > 0 && value.knots.length <= 262144 &&
      value.knots.every(k => tuple(k, 3, finite) && coordinate(k[0]) && coordinate(k[1]) && Number.isInteger(k[2]) && number(k[2], 0, 65535));
    case 'connector': return keys(value, ['id', 'kind', 'transform', 'start', 'end', 'routing', 'bend','startMarker','endMarker','style']) &&
      endpoint(value.start) && endpoint(value.end) && [1, 2, 3].includes(value.routing) && number(value.bend, -2, 2) && (value.routing === 3 || value.bend === 0) &&
      [1,2,3,4,5].includes(value.startMarker) && [1,2,3,4,5].includes(value.endMarker) && connectorStyle(value.style);
    default: return false;
  }
};

/** Validate the complete input before mutation. Throws a structured error on failure. */
export function validateSceneJson(scene) {
  const fail = (code, details = {}) => { throw new AxiomError(code, code, details); };
  if (!isObject(scene) || scene.version !== 1) fail('UNSUPPORTED_VERSION');
  if (!keys(scene, ['version', 'objects']) || !Array.isArray(scene.objects) || scene.objects.length > 4096) fail('INVALID_SCENE');
  const byId = new Map();
  for (const [index, object] of scene.objects.entries()) {
    if (!validateObject(object)) fail('INVALID_OBJECT', {index});
    if (byId.has(object.id)) fail('DUPLICATE_ID', {index, id: object.id});
    byId.set(object.id, object);
  }
  for (const object of scene.objects) if (object.kind === 'connector') {
    for (const side of ['start', 'end']) {
      const target = object[side].objectId;
      if (target && (!byId.has(target) || byId.get(target).kind !== 'shape'))
        fail('DANGLING_REFERENCE', {id: object.id, side, target});
    }
  }
  return true;
}
export function validateIntentGroupShapes(objects) {
  validateSceneJson({version:1,objects});
  if(objects.length===0) throw new AxiomError('INVALID_ARGUMENT');
  for(const [index,object] of objects.entries())
    if(object.kind!=='shape' || object.transform.slice(0,4).some((value,i)=>value!==[1,0,0,1][i]))
      throw new AxiomError('UNSUPPORTED_ATOMIC','UNSUPPORTED_ATOMIC',{index,id:object.id});
}

// Read every canonical root and fence all projections by the same generation.
// Unsupported kinds fail the entire export; visible-scene queries are not used.
export async function exportSceneJson(source, owner) {
  const fail = (code, details) => {throw new AxiomError(code,code,details);};
  const basis=await readSceneBasis(source,owner);
  const index=await source.readSceneIndex();
  if(index.generation!==basis.generation) fail('STALE',{});
  const objects=[];
  for(const entry of index.objects) {
    let snapshot;
    try {
      if(entry.kind==='shape') snapshot=await source.readShape(entry.objectId);
      else if(entry.kind==='text') snapshot=await source.readPlainText(entry.objectId);
      else if(entry.kind==='vectorStroke') snapshot=await source.readRoundStroke(entry.objectId);
      else if(entry.kind==='connector') snapshot=await source.readSimpleConnector(entry.objectId);
      else fail('UNSUPPORTED_OBJECT',{id:entry.objectId,kind:entry.kind});
    } catch(error) {
      if(error.code==='UNSUPPORTED') fail('UNSUPPORTED_OBJECT',{id:entry.objectId,kind:entry.kind});
      throw error;
    }
    if(snapshot.generation!==index.generation) fail('STALE',{id:entry.objectId});
    const {generation,...object}=snapshot;objects.push(object);
    if((object.kind==='shape'||object.kind==='text') && object.transform.slice(0,4).some((x,i)=>x!==[1,0,0,1][i]))
      fail('UNSUPPORTED_OBJECT',{id:entry.objectId,kind:entry.kind});
  }
  const after=await source.readSceneIndex();
  if(after.generation!==index.generation || !sameBasis(basis,await readSceneBasis(source,owner))) fail('STALE',{});
  const scene={version:1,objects};validateSceneJson(scene);
  return {basis,generation:index.generation,scene};
}

const successor = value => {
  if(typeof value!=='string' || !decimalPattern.test(value) || value.length>20 || BigInt(value)>=18446744073709551615n) throw new AxiomError('INVALID_ARGUMENT');
  return (BigInt(value)+1n).toString();
};
const canonicalShape = object => {
  const s=object.style;
  return {...object,style:{fillEnabled:s.fillEnabled,strokeEnabled:s.strokeEnabled,
    fill:s.fillEnabled?s.fill.map(Math.fround):null,stroke:s.strokeEnabled?s.stroke.map(Math.fround):null,
    strokeWidth:s.strokeEnabled?Math.fround(s.strokeWidth):null,opacity:Math.fround(s.opacity)}};
};
const canonicalConnector = object => ({...object,style:{opacity:Math.fround(object.style.opacity),
  stroke:object.style.stroke?{color:object.style.stroke.color.map(Math.fround),width:object.style.stroke.width}:null}});
const sameObject = (a,b) => {
  const project=o=>o.kind==='shape'&&o.style?canonicalShape(o):o.kind==='connector'&&o.style?canonicalConnector(o):o;
  const equal=(x,y)=>{
    if(x===y)return true;
    if(Array.isArray(x)&&Array.isArray(y))return x.length===y.length&&x.every((v,i)=>equal(v,y[i]));
    if(isObject(x)&&isObject(y))return Object.keys(x).length===Object.keys(y).length&&Object.keys(x).every(k=>Object.hasOwn(y,k)&&equal(x[k],y[k]));
    return false;
  };
  return equal(project(a),project(b));
};

// Only root shapes with translation transforms can currently be represented
// without changing their semantics in one InsertObjects operation.
export async function importSceneJsonAtomic(source, owner, submit, input, options) {
  const fail=(code,details={})=>{throw new AxiomError(code,code,details);};
  const scene=copyValue(input); options=copyValue(options);
  validateSceneJson(scene);
  if(!keys(options,['basis']) || !isObject(options.basis)) fail('INVALID_ARGUMENT');
  if(options.basis.owner!==owner) fail('WRONG_RUNTIME');
  if(!((await source.readBuildInfo()).features?.scenePatchAtomic===1)) fail('UNSUPPORTED_ATOMIC');
  for(const [index,object] of scene.objects.entries()) {
    if(object.kind!=='shape' || object.transform.slice(0,4).some((v,i)=>v!==[1,0,0,1][i]))
      fail('UNSUPPORTED_ATOMIC',{index,id:object.id});
  }
  const basis=await readSceneBasis(source,owner);
  if(!sameBasis(options.basis,basis)) fail('STALE');
  const index=await source.readSceneIndex();
  if(index.generation!==basis.generation) fail('STALE');
  const existing=new Map(index.objects.map(o=>[o.objectId,o.kind]));
  const objects=[], results=[];
  for(const [i,object] of scene.objects.entries()) {
    if(!existing.has(object.id)) { objects.push(object);results.push({id:object.id,status:'applied'});continue; }
    if(existing.get(object.id)!=='shape') fail('CONFLICT',{index:i,id:object.id});
    let current;
    try {current=await source.readShape(object.id);} catch(error) {
      if(error.code==='UNSUPPORTED') fail('CONFLICT',{index:i,id:object.id}); throw error;
    }
    if(current.generation!==basis.generation) fail('STALE');
    const {generation,...value}=current;
    if(!sameObject(value,object)) fail('CONFLICT',{index:i,id:object.id});
    results.push({id:object.id,status:'alreadyApplied'});
  }
  const {owner:ignored,...nativeBasis}=basis;
  const receipt=await submit({basis:nativeBasis,objects});
  const finalBasis={...basis,generation:receipt.generation};
  return {status:receipt.changed?'applied':'noChange',basis:finalBasis,generation:receipt.generation,
    ...(receipt.changed?{commit:receipt.commit}:{}),results};
}

export async function applyScenePatchAtomic(source, owner, submit, input, options) {
  const changes=copyValue(input);options=copyValue(options);
  if(!Array.isArray(changes) || changes.length>4096) throw new AxiomError('INVALID_ARGUMENT');
  const objects=changes.map((change,index)=>{
    if(!keys(change,['action','after']) || change.action!=='add')
      throw new AxiomError('UNSUPPORTED_ATOMIC','UNSUPPORTED_ATOMIC',{index});
    return change.after;
  });
  return importSceneJsonAtomic(source,owner,submit,{version:1,objects},options);
}

// Initial additive import. The preflight rejects unsupported objects before
// writing; each item then commits independently with a generation fence.
export async function importSceneJson(source, owner, input, options) {
  const fail = (code, details={}) => {throw new AxiomError(code,code,details);};
  const scene=copyValue(input);options=sceneOptions(options);
  validateSceneJson(scene);
  successor(options.basis.generation); // Validate the full-width generation.
  for(const [index,object] of scene.objects.entries()) {
    if((object.kind==='shape'||object.kind==='text') && object.transform.slice(0,4).some((x,i)=>x!==[1,0,0,1][i]))
      fail('UNSUPPORTED_OBJECT',{index,id:object.id,kind:object.kind});
  }
  const basis=await readSceneBasis(source,owner);
  if(!sameBasis(options.basis,basis)) fail('STALE');
  const before=await source.readSceneIndex();
  if(before.generation!==basis.generation) fail('STALE');
  const existing=new Map(before.objects.map(o=>[o.objectId,o.kind]));
  const available=new Set(existing.keys());
  for(const [index,object] of scene.objects.entries()) {
    if(object.kind==='connector') for(const side of ['start','end']) if(object[side].objectId && !available.has(object[side].objectId))
      fail('INVALID_ORDER',{index,id:object.id,target:object[side].objectId});
    available.add(object.id);
  }
  const plan=[];
  for(const [index,object] of scene.objects.entries()) {
    const kind=existing.get(object.id);
    if(!kind) {plan.push(false);continue;}
    const expectedKind=object.kind==='roundStroke'?'vectorStroke':object.kind;
    if(kind!==expectedKind) fail('CONFLICT',{index,id:object.id});
    let snapshot;
    try {snapshot=await (object.kind==='shape'?source.readShape(object.id):object.kind==='text'?source.readPlainText(object.id):object.kind==='connector'?source.readSimpleConnector(object.id):source.readRoundStroke(object.id));}
    catch(error) {if(error.code==='UNSUPPORTED')fail('CONFLICT',{index,id:object.id});throw error;}
    if(snapshot.generation!==before.generation) fail('STALE',{index,id:object.id});
    const {generation,...current}=snapshot;
    if(!sameObject(current,object)) fail('CONFLICT',{index,id:object.id});
    plan.push(true);
  }
  if((await source.readSceneIndex()).generation!==before.generation || !sameBasis(basis,await readSceneBasis(source,owner))) fail('STALE');
  const results=[];let generation=before.generation;
  for(const [index,object] of scene.objects.entries()) {
    try {
      checkCancellation(options.signal);
      if(plan[index]) {results.push({id:object.id,status:'alreadyApplied'});continue;}
      if(!sameBasis({...basis,generation},await readSceneBasis(source,owner))) fail('STALE');
      checkCancellation(options.signal);
      let receipt;
      if(object.kind==='shape') receipt=await source.createShape({objectId:object.id,generation,kind:object.shape,
        bounds:{x:object.transform[4],y:object.transform[5],width:object.width,height:object.height},style:object.style});
      else if(object.kind==='text') receipt=await source.createTextObject({objectId:object.id,generation,expectedFont:object.fontId,
        x:object.transform[4],y:object.transform[5],width:object.width,content:object.content});
      else if(object.kind==='roundStroke') receipt=await source.insertRoundStroke({objectId:object.id,generation,transform:object.transform,brush:object.brush,seed:object.seed,knots:object.knots});
      else receipt=await source.createConnector({objectId:object.id,generation,transform:object.transform,start:object.start,end:object.end,
        routing:object.routing,bend:object.bend,startMarker:object.startMarker,endMarker:object.endMarker,style:object.style});
      if(!receipt.commit) throw new AxiomError('UNKNOWN_COMMIT');
      generation=successor(generation);results.push({id:object.id,status:'applied',commit:receipt.commit});
    } catch(error) {
      const code=error===cancelledSignal?'CANCELLED':error===invalidSignal?'INVALID_SIGNAL':typeof error?.code==='string'?error.code:'UNKNOWN';
      const known=error===cancelledSignal||error===invalidSignal||['STALE','INVALID_ARGUMENT','PERMISSION_DENIED','BUSY'].includes(code);
      return {status:'failed',basis:{...basis,generation},generation,results,failed:{index,id:object.id,code,outcome:known?'rejected':'unknown'},remainingFrom:index+1};
    }
  }
  return {status:'applied',basis:{...basis,generation},generation,results};
}

// Each change has an explicit before value, so a user edit is a conflict.
// Updates are restricted to a single Runtime operation per item.
export async function applyScenePatch(source, owner, input, options) {
  const fail = (code,details={}) => {throw new AxiomError(code,code,details);};
  const changes=copyValue(input);options=sceneOptions(options);
  if(!Array.isArray(changes)||changes.length>4096) fail('INVALID_ARGUMENT');
  successor(options.basis.generation);
  const seen=new Set();
  for(const [index,change] of changes.entries()) {
    if(!isObject(change)||!['add','remove','update'].includes(change.action) ||
      !keys(change,change.action==='update'?['action','before','after']:['action',change.action==='add'?'after':'before'])) fail('INVALID_ARGUMENT',{index});
    const object=change.after||change.before;
    for(const value of [change.before,change.after]) if(value!==undefined) {
      if(!validateObject(value)) fail('INVALID_OBJECT',{index});
    }
    if(change.action==='update'&&(change.before.id!==change.after.id||change.before.kind!==change.after.kind)) fail('INVALID_ARGUMENT',{index});
    if(seen.has(object.id)) fail('DUPLICATE_ID',{index,id:object.id});seen.add(object.id);
  }
  const read=async(kind,id)=>kind==='shape'?source.readShape(id):kind==='text'?source.readPlainText(id):kind==='connector'?source.readSimpleConnector(id):source.readRoundStroke(id);
  const strip=(value,key)=>{const copy={...value};delete copy[key];return copy;};
  const operation=(before,after,index)=>{
    if(sameObject(before,after)) return {kind:'none'};
    if(sameObject(strip(before,'transform'),strip(after,'transform')) && before.transform.slice(0,4).every((v,i)=>v===after.transform[i]))
      return {kind:'translate',matrix:[1,0,0,1,after.transform[4]-before.transform[4],after.transform[5]-before.transform[5]]};
    if(before.kind==='text'&&sameObject(strip(before,'content'),strip(after,'content'))) return {kind:'text'};
    if(before.kind==='shape'&&sameObject(strip(before,'style'),strip(after,'style'))) return {kind:'style'};
    if(before.kind==='connector') for(const side of ['start','end'])
      if(sameObject(strip(before,side),strip(after,side))) return {kind:'endpoint',side};
    fail('UNSUPPORTED_CHANGE',{index,id:before.id});
  };
  const basis=await readSceneBasis(source,owner);if(!sameBasis(options.basis,basis)) fail('STALE');
  const index=await source.readSceneIndex();if(index.generation!==basis.generation) fail('STALE');
  const existing=new Map(index.objects.map(o=>[o.objectId,o.kind]));const available=new Map(existing);const plans=[];
  for(const [i,change] of changes.entries()) {
    const wanted=change.after||change.before,id=wanted.id,kind=existing.get(id);
    if(change.after?.kind==='connector') for(const side of ['start','end']) {
      const target=change.after[side].objectId;
      if(target&&available.get(target)!=='shape')fail('DANGLING_REFERENCE',{index:i,id,side,target});
    }
    if(change.action==='remove') available.delete(id);
    else if(change.action==='add') available.set(id,wanted.kind==='roundStroke'?'vectorStroke':wanted.kind);
    if(!kind) {
      if(change.action==='remove') {plans.push({kind:'none',status:'alreadyAbsent'});continue;}
      if(change.action==='update') fail('CONFLICT',{index:i,id});
      if((wanted.kind==='shape'||wanted.kind==='text')&&wanted.transform.slice(0,4).some((v,n)=>v!==[1,0,0,1][n])) fail('UNSUPPORTED_OBJECT',{index:i,id});
      plans.push({kind:'add'});continue;
    }
    if(kind!==(wanted.kind==='roundStroke'?'vectorStroke':wanted.kind)) fail('CONFLICT',{index:i,id});
    let current;try{current=await read(wanted.kind,id);}catch(error){if(error.code==='UNSUPPORTED')fail('CONFLICT',{index:i,id});throw error;}
    if(current.generation!==index.generation) fail('STALE',{index:i,id});
    const {generation,...value}=current;
    if(change.after&&sameObject(value,change.after)) {plans.push({kind:'none',status:'alreadyApplied'});continue;}
    if(!change.before||!sameObject(value,change.before)) fail('CONFLICT',{index:i,id});
    plans.push(change.action==='remove'?{kind:'remove'}:operation(change.before,change.after,i));
  }
  if((await source.readSceneIndex()).generation!==index.generation||!sameBasis(basis,await readSceneBasis(source,owner))) fail('STALE');
  let generation=index.generation;const results=[];
  for(const [i,change] of changes.entries()) {
    const plan=plans[i],object=change.after||change.before,id=object.id;
    try {
      checkCancellation(options.signal);
      if(plan.kind==='none'){results.push({id,status:plan.status||'alreadyApplied'});continue;}
      if(!sameBasis({...basis,generation},await readSceneBasis(source,owner))) fail('STALE');
      checkCancellation(options.signal);
      let receipt;
      if(plan.kind==='add') {
        if(object.kind==='connector') receipt=await source.createConnector({objectId:id,generation,transform:object.transform,start:object.start,end:object.end,
          routing:object.routing,bend:object.bend,startMarker:object.startMarker,endMarker:object.endMarker,style:object.style});
        else {
          const imported=await importSceneJson(source,owner,{version:1,objects:[object]},{basis:{...basis,generation},signal:options.signal});
          if(imported.status!=='applied') return {status:'failed',basis:{...basis,generation},generation,results,failed:{...imported.failed,index:i},remainingFrom:i+1};
          receipt=imported.results[0];
        }
      } else if(plan.kind==='remove') receipt=await source.deleteObjects({objectIds:[id],generation});
      else if(plan.kind==='translate') receipt=await source.transformObjects({objectIds:[id],generation,matrix:plan.matrix});
      else if(plan.kind==='text') receipt=await source.updateTextObject({objectId:id,generation,content:change.after.content});
      else if(plan.kind==='endpoint') receipt=await source.setConnectorEndpoint({objectId:id,generation,side:plan.side,endpoint:change.after[plan.side]});
      else {const s=change.after.style;receipt=await source.styleObjects({objectIds:[id],generation,patch:{fillKind:s.fillEnabled?'solid':'none',fill:s.fill,strokeEnabled:s.strokeEnabled,stroke:s.stroke,strokeWidth:s.strokeWidth,opacity:s.opacity}});}
      if(receipt.changed===false) fail('CONFLICT',{index:i,id});
      if(!receipt.commit) throw new AxiomError('UNKNOWN_COMMIT');
      generation=successor(generation);results.push({id,status:'applied',commit:receipt.commit});
    } catch(error) {
      const code=error===cancelledSignal?'CANCELLED':error===invalidSignal?'INVALID_SIGNAL':typeof error?.code==='string'?error.code:'UNKNOWN';
      const known=error===cancelledSignal||error===invalidSignal||['STALE','INVALID_ARGUMENT','PERMISSION_DENIED','BUSY','CONFLICT'].includes(code);
      return {status:'failed',basis:{...basis,generation},generation,results,failed:{index:i,id,code,outcome:known?'rejected':'unknown'},remainingFrom:i+1};
    }
  }
  return {status:'applied',basis:{...basis,generation},generation,results};
}

// Host-side data interpreter. The host supplies the authorized command client;
// scripts have no ambient APIs and never receive the client or adapter.
const LIMITS = Object.freeze({inputBytes:262144, depth:24, nodes:20000, steps:64, changes:512});
const bytes = value => new TextEncoder().encode(value).length;
const fail = code => { throw Error(code); };
const record = x => x !== null && typeof x === 'object' && !Array.isArray(x);
const keys = (x, allowed, required = allowed) => record(x) &&
  Object.keys(x).every(k => allowed.includes(k)) && required.every(k => Object.hasOwn(x,k));

function parse(text) {
  if (typeof text !== 'string' || text.length > LIMITS.inputBytes || bytes(text) > LIMITS.inputBytes) fail('INPUT_LIMIT');
  let value; try { value = JSON.parse(text); } catch { fail('INVALID_JSON'); }
  let count=0;
  function check(v, depth) {
    if (++count > LIMITS.nodes || depth > LIMITS.depth) fail('INPUT_LIMIT');
    if (typeof v === 'number' && !Number.isFinite(v)) fail('INVALID_VALUE');
    if (v && typeof v === 'object') {
      for (const [k, item] of Object.entries(v)) {
        if (['__proto__','prototype','constructor'].includes(k)) fail('INVALID_KEY');
        check(item,depth+1);
      }
    }
  }
  check(value,0); return value;
}

function resolve(value, params) {
  if (record(value) && Object.hasOwn(value,'$param')) {
    if (!keys(value,['$param']) || typeof value.$param !== 'string' || !Object.hasOwn(params,value.$param)) fail('INVALID_PARAMETER');
    // Parameter values are data, not recursively interpreted expressions.
    return params[value.$param];
  }
  if (Array.isArray(value)) return value.map(v=>resolve(v,params));
  if (record(value)) return Object.fromEntries(Object.entries(value).map(([k,v])=>[k,resolve(v,params)]));
  return value;
}

function boundExpanded(value) {
  let count=0, size=0;
  function visit(v,depth) {
    if (++count>LIMITS.nodes || depth>LIMITS.depth) fail('INPUT_LIMIT');
    if (typeof v==='string') size+=bytes(v)+2;
    else if (v && typeof v==='object') {
      for (const [k,item] of Object.entries(v)) { size+=bytes(k)+4; visit(item,depth+1); }
    } else size+=24;
    if (size>LIMITS.inputBytes) fail('INPUT_LIMIT');
  }
  visit(value,0);
}

function validateLayoutChanges(changes) {
  if (!Array.isArray(changes)) fail('INVALID_LAYOUT_RESULT');
  const ids=new Set();
  for (const change of changes) {
    if (!keys(change,['action','before','after']) || change.action!=='update' ||
        !record(change.before) || !record(change.after)) fail('INVALID_LAYOUT_RESULT');
    const {before,after}=change, a=before.transform,b=after.transform;
    if (typeof before.id!=='string' || before.id!==after.id || ids.has(before.id) ||
        !Array.isArray(a) || !Array.isArray(b) || a.length!==6 || b.length!==6 ||
        !a.every(Number.isFinite) || !b.every(Number.isFinite) ||
        a.slice(0,4).some((v,i)=>v!==b[i])) fail('INVALID_LAYOUT_RESULT');
    const {transform:unusedBefore,...restBefore}=before, {transform:unusedAfter,...restAfter}=after;
    // Data originated as JSON; key order is insignificant for the comparison.
    const canonical=v=>Array.isArray(v)?v.map(canonical):record(v)?Object.fromEntries(Object.keys(v).sort().map(k=>[k,canonical(v[k])])):v;
    if (JSON.stringify(canonical(restBefore))!==JSON.stringify(canonical(restAfter))) fail('INVALID_LAYOUT_RESULT');
    ids.add(before.id);
  }
}

// Both script and params are JSON strings. The optional adapter is trusted host
// code, not part of the language. It returns a JSON string containing changes.
export async function runDrawingScript({client,target,script,params='{}',layoutAdapter}) {
  const input=parse(script), parameters=parse(params);
  if (!keys(input,['version','steps']) || input.version !== 1 || !Array.isArray(input.steps) || input.steps.length > LIMITS.steps || !record(parameters)) fail('INVALID_SCRIPT');
  if (!client || typeof client.execute !== 'function') fail('INVALID_CLIENT');
  const steps=input.steps.map(step=>resolve(step,parameters));
  boundExpanded(steps);
  // Validate the entire closed instruction set before the first dispatch.
  let changeCount=0;
  for (const step of steps) {
    if (!record(step) || typeof step.op !== 'string') fail('INVALID_STEP');
    if (step.op==='read' || step.op==='preview') {if (!keys(step,['op'])) fail('INVALID_STEP');}
    else if (step.op==='patch') {
      if (!keys(step,['op','changes','atomic'],['op','changes']) || !Array.isArray(step.changes) || (step.atomic!==undefined && typeof step.atomic!=='boolean')) fail('INVALID_STEP');
      changeCount+=step.changes.length;
    } else if (step.op==='layout') {
      if (!keys(step,['op','request']) || typeof layoutAdapter !== 'function') fail('LAYOUT_UNAVAILABLE');
    } else fail('INVALID_STEP');
  }
  if (changeCount>LIMITS.changes) fail('INPUT_LIMIT');
  const results=[]; let basis, usedChanges=changeCount;
  for (let i=0;i<steps.length;i++) {
    const step=steps[i];
    try {
      let value;
      if (step.op==='read') {
        basis=undefined; value=await client.execute({command:'live_read',target}); basis=value.basis;
      } else if (step.op==='preview') value=await client.execute({command:'live_screenshot',target});
      else {
        if (!basis) fail('READ_REQUIRED');
        let changes=step.changes;
        if (step.op==='layout') {
          changes=parse(await layoutAdapter(JSON.stringify(step.request)));
          if (!Array.isArray(changes)) fail('INVALID_LAYOUT_RESULT');
          usedChanges+=changes.length;
          if (usedChanges>LIMITS.changes) fail('INPUT_LIMIT');
          validateLayoutChanges(changes);
        }
        const oldBasis=basis; basis=undefined;
        value=await client.execute({command:step.atomic?'live_patch_atomic':'live_patch',target,basis:oldBasis,changes});
      }
      results.push({step:i,value});
      if (value?.status==='failed') return {status:'stopped',step:i,results};
    } catch (error) {
      return {status:'stopped',step:i,error:typeof error?.code==='string'?error.code:(error?.message||'ERROR'),results};
    }
  }
  return {status:'complete',results};
}

export {LIMITS as DRAWING_SCRIPT_LIMITS};

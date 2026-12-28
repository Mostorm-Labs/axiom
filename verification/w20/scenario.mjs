function check(condition, message) {
  if (!condition) throw Error(message);
}
const same = (a,b) => JSON.stringify(a) === JSON.stringify(b);
const idKeys = ['definitionId','sourceId','instanceId','materializedId'];
const scope = async runtime => {
  const basis = await runtime.readSceneBasis();
  return {basis,permissionRevision:await runtime.readTemplatePermission({basis})};
};
async function inspect(runtime, creation) {
  const result = await runtime.readTemplateInstance({...await scope(runtime),instanceId:creation.instanceId});
  check(idKeys.every(key=>creation[key] === result[key]), 'mapping mismatch');
  return result;
}
async function packet(runtime, result) {
  const next = await runtime.data.readNext();
  check(next?.bytes.length && next.operationId === result.commit.operationId &&
    next.afterGeneration === result.generation && next.commit.ordinal === result.commit.ordinal &&
    next.commit.runtimeEpoch === result.commit.runtimeEpoch, 'publication mismatch');
  await runtime.data.release(next);
  return {bytes:next.bytes.length,operationId:next.operationId,ordinal:next.commit.ordinal,
    localDurable:next.localDurable,cloudSynced:next.cloudSynced};
}
async function capture(runtime, revision) {
  const {generation} = await runtime.readSceneBasis();
  const metadata = {documentRevision:revision,recoveryFrontier:[8,1,16,1,24,Number(revision)]};
  const saved = await runtime.captureSnapshot({generation,...metadata});
  return {bytes:saved.bytes,metadata:{...metadata,checkpointDigest:saved.checkpointDigest,resourceBinding:'1'}};
}
function equalBytes(a,b) {
  check(a.bytes.length && a.bytes.length === b.bytes.length && a.bytes.every((v,i)=>v===b.bytes[i]),
        'snapshot changed');
}
async function denied(runtime, action, expected) {
  const state = async () => {
    const s = await runtime.readState();
    return [s.generation,s.canUndo,s.canRedo,s.lastCommit.ordinal,s.data.pending,s.data.pendingBytes];
  };
  const before = await state();
  let code;
  try { await action(); } catch(error) { code = error.code; }
  check(code === expected, 'expected '+expected+', got '+code);
  check(same(before,await state()), 'rejected command mutated state');
  return code;
}
export async function verify({template,themes,documents},revision,open,save,sample) {
  const original = JSON.stringify(template);
  const active = new Set(), creations = [], initial = [], packets = [], reopened = [], rejected = {};
  const start = async (index,saved) => {
    const runtime = await open(documents[index],saved);
    active.add(runtime);
    const info = await runtime.readBuildInfo();
    check(info.sourceRevision === revision && !info.dirty, 'wrong build '+JSON.stringify(info));
    await runtime.data.attach();
    return runtime;
  };
  const stop = async runtime => {await runtime.close();active.delete(runtime);};
  try {
    const a = await start(0), b = await start(1);
    for (const [index,runtime] of [a,b].entries()) {
      const grant = await scope(runtime);
      const request = {...grant,template,theme:themes[index]};
      rejected['invalidTheme'+index] = await denied(runtime,
        ()=>runtime.instantiateTemplate({...request,theme:[0,0,2,1]}),'INVALID_ARGUMENT');
      const creation = await runtime.instantiateTemplate(request);
      const ids = idKeys.map(k=>creation[k]);
      check(new Set(ids).size === 4 && ids.every(id=>/^[0-9a-f]{32}$/.test(id) && !/^0+$/.test(id)), 'IDs');
      check(creation.generation === '1' && creation.commit.ordinal === '1','first commit');
      packets.push(await packet(runtime,creation));
      creations.push(creation);
      const value = await inspect(runtime,creation);
      check(value.opacity === 1 && value.sourceOpacity === 1 && !value.overridden &&
        value.template.width === template.width && value.template.height === template.height &&
        value.template.kind === template.kind && same(value.theme,themes[index]), 'initial readback');
      await sample?.(runtime,value);
      initial.push(value);
    }
    check(!same(initial[0].theme,initial[1].theme),'theme collision');
    const [creation,other] = creations;
    const step = {op:'setOpacity',target:creation.materializedId,value:0.25};
    const request = {...await scope(a),creation,budget:1,script:[step]};
    const before = await capture(a,'1');
    const refuse = (patch,code)=>denied(a,()=>a.runTemplateScript({...request,...patch}),code);
    rejected.owner = await refuse({basis:await b.readSceneBasis()},'WRONG_RUNTIME');
    rejected.document = await refuse({basis:{...request.basis,documentId:documents[1]}},'STALE');
    rejected.attachment = await refuse({basis:{...request.basis,target:{...request.basis.target,attachmentEpoch:'0'}}},'STALE');
    rejected.commit = await refuse({creation:{...creation,commit:{...creation.commit,ordinal:'2'}}},'REJECTED');
    rejected.mapping = await refuse({creation:{...creation,materializedId:creation.sourceId},
      script:[{...step,target:creation.sourceId}]},'REJECTED');
    rejected.identity = await refuse({creation:{...creation,sourceId:creation.definitionId}},'REJECTED');
    rejected.foreign = await refuse({creation:other,script:[{...step,target:other.materializedId}]},'REJECTED');
    rejected.target = await refuse({script:[{...step,target:creation.sourceId}]},'PERMISSION_DENIED');
    rejected.operation = await refuse({script:[{op:'detach',target:step.target}]},'PERMISSION_DENIED');
    rejected.host = await refuse({script:[{...step,command:'deleteObjects'}]},'PERMISSION_DENIED');
    rejected.budget = await refuse({budget:0},'BUDGET_EXCEEDED');
    rejected.length = await refuse({script:[step,step]},'BUDGET_EXCEEDED');
    rejected.range = await refuse({script:[{...step,value:1.01}]},'INVALID_ARGUMENT');
    await a.multi.setPermission('contextUnavailable');
    rejected.permission = await refuse({},'PERMISSION_DENIED');
    rejected.read = await denied(a,()=>a.readTemplateInstance({basis:request.basis,permissionRevision:request.permissionRevision,
      instanceId:creation.instanceId}),'PERMISSION_DENIED');
    await a.multi.setPermission('localSingleUser');
    rejected.regrant = await refuse({},'STALE');
    equalBytes(before,await capture(a,'1'));
    const authorized = {...request,...await scope(a)};
    const edit = await a.runTemplateScript(authorized);
    packets.push(await packet(a,edit));
    rejected.replay = await refuse(authorized,'STALE');
    const edited = await inspect(a,creation);
    await sample?.(a,edited);
    check(edit.generation === '2' && edit.commit.ordinal === '2' && edited.opacity === 0.25 &&
      edited.overridden && edited.sourceOpacity === 1 && same(edited.theme,initial[0].theme) &&
      same(await inspect(b,other),initial[1]) && JSON.stringify(template) === original,'edit isolation');
    for (const [index,runtime] of [a,b].entries()) {
      const expected = index ? initial[1] : edited;
      const previous = await scope(runtime);
      const saved = await save(documents[index],await capture(runtime,expected.generation));
      await stop(runtime);
      const fresh = await start(index,saved);
      const value = await inspect(fresh,creations[index]);
      check(value.generation === '0' && same({...value,generation:expected.generation},expected),'restore values');
      rejected['oldReceipt'+index] = await denied(fresh,()=>fresh.runTemplateScript({
        ...previous,creation:creations[index],budget:1,script:[{...step,target:value.materializedId}]}),'WRONG_RUNTIME');
      const grants = await scope(fresh);
      rejected['lostHistory'+index] = await denied(fresh,()=>fresh.runTemplateScript({
        ...grants,creation:creations[index],budget:1,script:[{...step,target:value.materializedId}]}),'REJECTED');
      equalBytes(saved,await capture(fresh,expected.generation));
      await sample?.(fresh,value);
      reopened.push({value,bytes:saved.bytes.length,digest:saved.metadata.checkpointDigest,identical:true});
      await stop(fresh);
    }
    return {revision,creations,initial,edit,edited,packets,rejected,reopened,unchangedOnRejection:true};
  } finally {
    for (const runtime of active) await runtime.close();
  }
}

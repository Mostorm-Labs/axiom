// Private opt-in host: the SDK Runtime owns the document. This module owns
// only writer admission and checkpoint custody for one authorized document.
import {captureCheckpoint, restoreCheckpoint, validateCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';

const fail = code => {throw Error(code);};
const next = checkpoint => {
  const value=checkpoint ? BigInt(checkpoint.restore.documentRevision)+1n : 1n;
  if(value > (1n<<64n)-1n) return fail('REVISION_EXHAUSTED');
  return value.toString();
};

export async function createExclusiveOwner({host, documentId}) {
  if(!host || !/^[0-9a-f]{32}$/.test(documentId) || /^0+$/.test(documentId)) return fail('INVALID_OPTIONS');
  const options={documentId,permission:'localSingleUser'};
  let record=await host.readStore(), controller, mode='empty', authorized=false, authorizationEpoch=0, revocationPending=false, tail=Promise.resolve();
  if(record!==null) {
    if(!record || record.version!==1 || record.documentId!==documentId || !['clean','pending','browser'].includes(record.status) ||
       (record.revoked!==undefined && typeof record.revoked!=='boolean') ||
       (!record.checkpoint && record.status!=='browser')) return fail('STORE_INVALID');
    if(record.checkpoint) await validateCheckpoint(record.checkpoint,documentId);
    mode=record.status==='clean'?'stored':'blocked';
  }
  const save = async(status, checkpoint, revoked=record?.revoked===true) => {
    const value={version:1,documentId,status,checkpoint,revoked};
    await host.writeStore(value); record=value;
  };
  const queue = fn => {const work=tail.then(fn);tail=work.catch(()=>{});return work;};
  const fence = () => {authorized=false;authorizationEpoch++;};
  const allowed = () => mode==='headless' && authorized && !!controller && host.available===true;
  const invoke = (method, args, write) => {
    if(!allowed()) return Promise.reject(Error('OWNER_UNAVAILABLE'));
    return queue(async()=>{
      if(!allowed()) return fail('OWNER_UNAVAILABLE');
      if(!write) return controller[method](...args);
      try {
        await save('pending',record.checkpoint);
        const result=await controller[method](...args);
        if(result?.failed?.outcome==='unknown') return fail('WRITE_OUTCOME_UNKNOWN');
        const checkpoint=await captureCheckpoint(controller,documentId,next(record.checkpoint));
        await save('clean',checkpoint);
        return result;
      } catch(error) {fence();mode='blocked';throw error;}
    });
  };
  const facade=Object.freeze({
    readBuildInfo:()=>invoke('readBuildInfo',[],false),
    exportSceneJson:()=>invoke('exportSceneJson',[],false),
    exportImage:options=>invoke('exportImage',[options],false),
    importSceneJson:(scene,options)=>invoke('importSceneJson',[scene,options],true),
    applyScenePatch:(changes,options)=>invoke('applyScenePatch',[changes,options],true),
    applyScenePatchAtomic:(changes,options)=>invoke('applyScenePatchAtomic',[changes,options],true),
  });
  return Object.freeze({
    get mode() {return mode;},
    get nextRevision() {return next(record?.checkpoint);},
    get revoked() {return record?.revoked===true;},
    get controller() {return facade;},
    get authorized() {return allowed();},
    authorize() {if(mode!=='headless'||record?.revoked||revocationPending) return fail('OWNER_UNAVAILABLE');authorizationEpoch++;authorized=true;},
    revoke() {fence();},
    async revokeDurably() {
      fence();
      if(revocationPending) return fail('OWNER_UNAVAILABLE');
      revocationPending=true;
      try {return await queue(async()=>{if(!record) return fail('OWNER_UNAVAILABLE');await save(record.status,record.checkpoint,true);});}
      catch(error) {mode='blocked';throw error;}
      finally {revocationPending=false;}
    },
    async grant() {
      if(mode!=='headless'||revocationPending) return fail('OWNER_UNAVAILABLE');
      const epoch=++authorizationEpoch;
      return queue(async()=>{if(mode!=='headless'||record.status!=='clean'||epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');await save(record.status,record.checkpoint,false);if(mode!=='headless'||epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');authorized=true;});
    },
    async resume() {
      if(mode!=='stored') return fail('OWNER_UNAVAILABLE');
      mode='transition';
      try {controller=await restoreCheckpoint(host,record.checkpoint,options);mode='headless';}
      catch(error) {mode='blocked';throw error;}
    },
    async beginBrowser() {
      if(mode!=='empty') return fail('OWNER_UNAVAILABLE');
      mode='transition';
      try {await save('browser',null);mode='browser';return null;}
      catch(error) {mode='blocked';throw error;}
    },
    // The trusted host must fence browser input and every command, drain
    // admitted calls, capture the requested checkpoint, stop the browser Agent,
    // and await SDK close before this callback resolves. Failure never grants a
    // replacement writer; a crashed browser is not proof of a clean close.
    async takeFromBrowser(fenceAndClose) {
      if(mode!=='browser' || typeof fenceAndClose!=='function') return fail('OWNER_UNAVAILABLE');
      mode='transition';
      try {
        const revision=next(record.checkpoint), checkpoint=await fenceAndClose(revision);
        await validateCheckpoint(checkpoint,documentId);
        if(checkpoint.restore.documentRevision!==revision) return fail('CHECKPOINT_INVALID');
        controller=await restoreCheckpoint(host,checkpoint,options);
        await save('clean',checkpoint);mode='headless';
      } catch(error) {if(controller) await controller.close().catch(()=>{});controller=undefined;mode='blocked';throw error;}
    },
    // Revoke the live Agent before calling this. Mark browser ownership before
    // closing the old Runtime, so a crash cannot silently start a second writer.
    async giveToBrowser(stopAgent) {
      if(mode!=='headless' || typeof stopAgent!=='function') return fail('OWNER_UNAVAILABLE');
      fence();mode='transition';stopAgent();await tail;
      if(record.status!=='clean') {mode='blocked';return fail('RECOVERY_REQUIRED');}
      try {await save('browser',record.checkpoint);await controller.close();controller=undefined;mode='browser';return structuredClone(record.checkpoint);}
      catch(error) {mode='blocked';throw error;}
    },
    async close() {
      fence();await tail;
      if(controller) {await controller.close();controller=undefined;}
      mode='closed';await host.close();
    },
  });
}

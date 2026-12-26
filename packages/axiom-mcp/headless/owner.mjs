// Private opt-in host: the SDK Runtime owns the document. This module owns
// only writer admission and checkpoint custody for one authorized document.
import {captureCheckpoint, restoreCheckpoint, validateCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';
import {captureProjectBundle, decodeProjectBundle, openProjectBundle} from '../../../sdk/native/node/project-bundle.mjs';
import {createHash,randomBytes,timingSafeEqual} from 'node:crypto';

const fail = code => {throw Error(code);};
const digest = bytes => 'sha256:'+createHash('sha256').update(bytes).digest('hex');
const id = value => typeof value==='string' && /^[0-9a-f]{32}$/.test(value) && !/^0+$/.test(value);
const revision = value => typeof value==='string' && /^[1-9][0-9]{0,19}$/.test(value) && BigInt(value)<=(1n<<64n)-1n;
const token = () => randomBytes(32).toString('hex');
const sameToken = (a,b) => typeof a==='string' && typeof b==='string' && /^[0-9a-f]{64}$/.test(a) && /^[0-9a-f]{64}$/.test(b) && timingSafeEqual(Buffer.from(a,'hex'),Buffer.from(b,'hex'));
const next = checkpoint => {
  const value=checkpoint ? BigInt(checkpoint.restore.documentRevision)+1n : 1n;
  if(value > (1n<<64n)-1n) return fail('REVISION_EXHAUSTED');
  return value.toString();
};

export async function createExclusiveOwner({host, documentId}) {
  if(!host || !/^[0-9a-f]{32}$/.test(documentId) || /^0+$/.test(documentId)) return fail('INVALID_OPTIONS');
  const options={documentId,permission:'localSingleUser'};
  let record=await host.readStore(), controller, mode='empty', authorized=false, authorizationEpoch=0, lease, revocationPending=false, tail=Promise.resolve();
  if(record!==null) {
    if(!record || record.version!==1 || record.documentId!==documentId || !['clean','pending','browser'].includes(record.status) ||
       (record.revoked!==undefined && typeof record.revoked!=='boolean') ||
       (!record.checkpoint && record.status!=='browser')) return fail('STORE_INVALID');
    if(record.checkpoint) await validateCheckpoint(record.checkpoint,documentId);
    if(record.projectSource!==undefined) {
      if(typeof record.projectSource!=='string' || record.projectSource.length>44*1024*1024) return fail('STORE_INVALID');
      const project=await decodeProjectBundle(new Uint8Array(Buffer.from(record.projectSource,'base64')));
      if(project.manifest.documentId!==documentId) return fail('STORE_INVALID');
    }
    if(record.managed!==undefined) {
      const m=record.managed;
      if(!m || m.version!==1 || !id(m.managedId) || m.documentId!==documentId || !revision(m.revision) ||
         !/^sha256:[0-9a-f]{64}$/.test(m.sha256) || !record.checkpoint || BigInt(m.revision)>BigInt(record.checkpoint.restore.documentRevision)) return fail('STORE_INVALID');
    }
    mode=record.status==='clean'?'stored':'blocked';
  }
  const save = async(status, checkpoint, revoked=record?.revoked===true, projectSource=record?.projectSource, managed=record?.managed) => {
    const value={version:1,documentId,status,checkpoint,revoked,...(projectSource===undefined?{}:{projectSource}),...(managed===undefined?{}:{managed})};
    try {await host.writeStore(value);record=value;}
    catch(error) {fence();mode='blocked';throw error;}
  };
  const queue = fn => {const work=tail.then(fn);tail=work.catch(()=>{});return work;};
  const fence = () => {authorized=false;lease=undefined;authorizationEpoch++;};
  const allowed = () => mode==='headless' && authorized && !!controller && host.available===true;
  const issueLease = () => {lease=record?.managed ? token() : undefined;};
  const leaseInfo = () => ({managedId:record.managed.managedId,documentId,version:record.managed.revision,sha256:record.managed.sha256,lease});
  const checkLease = request => {
    if(!allowed()) return fail('OWNER_UNAVAILABLE');
    if(!record?.managed) return fail('MANAGED_NOT_IMPORTED');
    if(!request || typeof request!=='object' || Array.isArray(request) || Object.keys(request).sort().join(',')!=='documentId,lease,managedId,sha256,version' ||
       request.documentId!==documentId || request.managedId!==record.managed.managedId || !sameToken(request.lease,lease)) return fail('MANAGED_LEASE_STALE');
    if(request.version!==record.managed.revision || request.sha256!==record.managed.sha256) return fail('MANAGED_VERSION_CONFLICT');
  };
  const validateManagedFile = async () => {
    const bytes=await host.readManaged(), m=record.managed;
    if(digest(bytes)!==m.sha256) return fail('MANAGED_SOURCE_CHANGED');
    const project=await decodeProjectBundle(bytes);
    if(project.manifest.documentId!==documentId || project.manifest.documentRevision!==m.revision) return fail('MANAGED_SOURCE_CHANGED');
    return bytes;
  };
  const prepareProject = async () => {
    const original=record.projectSource ? await decodeProjectBundle(new Uint8Array(Buffer.from(record.projectSource,'base64'))) : undefined;
    const revision=next(record.checkpoint), before=await controller.readState();
    const bytes=await captureProjectBundle(controller,documentId,revision,original);
    const checkpoint=await captureCheckpoint(controller,documentId,revision);
    const after=await controller.readState();
    if(before.generation!==after.generation) return fail('PROJECT_CHANGED');
    return {bytes,checkpoint,revision};
  };
  const invoke = (method, args, write) => {
    if(!allowed()) return Promise.reject(Error('OWNER_UNAVAILABLE'));
    const epoch=authorizationEpoch;
    const admitted=()=>allowed() && epoch===authorizationEpoch;
    return queue(async()=>{
      if(!admitted()) return fail('OWNER_UNAVAILABLE');
      if(!write) {
        const result=await (method==='resources.list' ? controller.resources.list() : controller[method](...args));
        if(!admitted()) return fail('OWNER_UNAVAILABLE');
        return result;
      }
      try {
        await save('pending',record.checkpoint);
        if(!admitted()) {
          // No Runtime call was dispatched. Restore the clean marker before
          // rejecting, without giving this request the next grant's authority.
          await save('clean',record.checkpoint);
        } else {
          const result=await controller[method](...args);
          if(result?.failed?.outcome==='unknown') return fail('WRITE_OUTCOME_UNKNOWN');
          const checkpoint=await captureCheckpoint(controller,documentId,next(record.checkpoint));
          if(!admitted()) {await save('pending',checkpoint);return fail('WRITE_OUTCOME_UNKNOWN');}
          await save('clean',checkpoint);
          if(!admitted()) {await save('pending',checkpoint);return fail('WRITE_OUTCOME_UNKNOWN');}
          return result;
        }
      } catch(error) {fence();mode='blocked';throw error;}
      return fail('OWNER_UNAVAILABLE');
    });
  };
  let publicOwner;
  const publicStamp = ({managedId,documentId,version,sha256})=>({managedId,documentId,version,sha256});
  const facade=Object.freeze({
    readBuildInfo:()=>invoke('readBuildInfo',[],false),
    readSceneBasis:()=>invoke('readSceneBasis',[],false),
    readSceneIndex:()=>invoke('readSceneIndex',[],false),
    readObjectHierarchy:()=>invoke('readObjectHierarchy',[],false),
    readSelection:()=>{
      const epoch=authorizationEpoch;
      return invoke('readSelection',[],false).then(value=>{
        if(!allowed() || epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');
        return {...value,scopeEpoch:String(epoch)};
      });
    },
    queryObjects:input=>invoke('queryObjects',[input],false),
    resources:Object.freeze({list:()=>invoke('resources.list',[],false)}),
    createShape:input=>invoke('createShape',[input],true),
    transformObjects:input=>invoke('transformObjects',[input],true),
    beginIntentGroup:input=>invoke('beginIntentGroup',[input],false),
    readIntentGroup:input=>invoke('readIntentGroup',[input],false),
    finishIntentGroup:input=>invoke('finishIntentGroup',[input],false),
    previewIntentGroupTransform:input=>invoke('previewIntentGroupTransform',[input],false),
    transformIntentGroup:input=>invoke('transformIntentGroup',[input],true),
    insertIntentGroupShapes:input=>invoke('insertIntentGroupShapes',[input],true),
    managedInfo:()=>publicStamp(publicOwner.managedLease()),
    saveManagedVersion:async expected=>{
      if(!expected || typeof expected!=='object' || Array.isArray(expected) || Object.keys(expected).sort().join(',')!=='documentId,managedId,sha256,version') return fail('MANAGED_VERSION_CONFLICT');
      const lease=publicOwner.managedLease();
      if(Object.keys(expected).some(key=>expected[key]!==lease[key])) return fail('MANAGED_VERSION_CONFLICT');
      return publicStamp(await publicOwner.saveManaged(lease));
    },
    exportSceneJson:()=>invoke('exportSceneJson',[],false),
    exportImage:options=>invoke('exportImage',[options],false),
    importSceneJson:(scene,options)=>invoke('importSceneJson',[scene,options],true),
    applyScenePatch:(changes,options)=>invoke('applyScenePatch',[changes,options],true),
    applyScenePatchAtomic:(changes,options)=>invoke('applyScenePatchAtomic',[changes,options],true),
  });
  publicOwner=Object.freeze({
    get mode() {return mode;},
    get nextRevision() {return next(record?.checkpoint);},
    get revoked() {return record?.revoked===true;},
    get controller() {return facade;},
    get authorized() {return allowed();},
    authorize() {if(mode!=='headless'||record?.revoked||revocationPending) return fail('OWNER_UNAVAILABLE');authorizationEpoch++;authorized=true;issueLease();},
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
      return queue(async()=>{if(mode!=='headless'||record.status!=='clean'||epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');try {await save(record.status,record.checkpoint,false);} catch(error) {fence();mode='blocked';throw error;}if(mode!=='headless'||epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');authorized=true;issueLease();});
    },
    async resume() {
      if(mode!=='stored') return fail('OWNER_UNAVAILABLE');
      mode='transition';
      try {if(record.managed)await validateManagedFile();controller=await restoreCheckpoint(host,record.checkpoint,options);mode='headless';}
      catch(error) {mode='blocked';throw error;}
    },
    // Create through the same Runtime and checkpoint owner as an imported
    // project. Publication remains a separate, explicitly authorized action.
    async createProject() {
      if(mode!=='empty') return fail('OWNER_UNAVAILABLE');
      mode='transition';
      try {
        controller=await host.open(options);
        const checkpoint=await captureCheckpoint(controller,documentId,'1');
        await save('clean',checkpoint,false);mode='headless';
      } catch(error) {
        if(controller) await controller.close().catch(()=>{});
        controller=undefined;mode='blocked';throw error;
      }
    },
    // Administrative import: no existing writer or stored document may be
    // replaced. The original container is kept with the durable checkpoint.
    async openProject(bytes, resolveResource) {
      if(mode!=='empty' || !(bytes instanceof Uint8Array) || bytes.length>32*1024*1024) return fail('OWNER_UNAVAILABLE');
      bytes=bytes.slice();
      mode='transition';
      let project,revision;
      try {
        project=await decodeProjectBundle(bytes);
        if(project.manifest.documentId!==documentId) return fail('CHECKPOINT_DOCUMENT_MISMATCH');
        revision=BigInt(project.manifest.documentRevision)+1n;
        if(revision>(1n<<64n)-1n) return fail('REVISION_EXHAUSTED');
      } catch(error) {mode='empty';throw error;}
      try {
        controller=(await openProjectBundle(host,bytes,{resolveResource})).controller;
        const checkpoint=await captureCheckpoint(controller,documentId,revision.toString());
        await save('clean',checkpoint,false,Buffer.from(bytes).toString('base64'));mode='headless';
      } catch(error) {if(controller) await controller.close().catch(()=>{});controller=undefined;mode='blocked';throw error;}
    },
    // A returned bundle is a copy, never a path or a replacement of the input.
    // The caller must publish it under its own authorized file policy.
    async exportProject() {
      if(!allowed()) return fail('OWNER_UNAVAILABLE');
      const epoch=authorizationEpoch;
      return queue(async()=>{
        if(!allowed() || epoch!==authorizationEpoch || record.status!=='clean') return fail('OWNER_UNAVAILABLE');
        try {
          const {bytes,checkpoint}=await prepareProject();
          if(!allowed() || epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');
          await save('clean',checkpoint);
          if(!allowed() || epoch!==authorizationEpoch) return fail('OWNER_UNAVAILABLE');
          return bytes;
        } catch(error) {fence();mode='blocked';throw error;}
      });
    },
    // Only an explicit import creates a managed identity in the locked private
    // store. A path, existing file, or a flock alone is never that identity.
    async importManaged() {
      if(!allowed()) return fail('OWNER_UNAVAILABLE');
      const epoch=authorizationEpoch;
      return queue(async()=>{
        if(!allowed() || epoch!==authorizationEpoch || record.status!=='clean') return fail('OWNER_UNAVAILABLE');
        if(record.managed) return fail('MANAGED_ALREADY_IMPORTED');
        try {
          try {await host.readManaged();return fail('MANAGED_ALREADY_EXISTS');}
          catch(error) {if(error?.message!=='MANAGED_FILE_MISSING') throw error;}
          const {bytes,checkpoint,revision}=await prepareProject();
          if(bytes.length>32*1024*1024) return fail('PROJECT_TOO_LARGE');
          if(!allowed() || epoch!==authorizationEpoch) return fail('MANAGED_LEASE_STALE');
          await save('pending',checkpoint);
          if(!allowed() || epoch!==authorizationEpoch) {await save('clean',checkpoint);return fail('MANAGED_LEASE_STALE');}
          const sha256=await host.createManaged(bytes);
          if(sha256!==digest(bytes)) return fail('MANAGED_OUTCOME_UNKNOWN');
          let managedId;do {managedId=randomBytes(16).toString('hex');} while(!id(managedId));
          const managed={version:1,managedId,documentId,revision,sha256};
          await save('clean',checkpoint,undefined,undefined,managed);
          if(!allowed() || epoch!==authorizationEpoch) return fail('MANAGED_OUTCOME_UNKNOWN');
          issueLease();return leaseInfo();
        } catch(error) {
          if(record?.status==='pending' || error?.message==='MANAGED_OUTCOME_UNKNOWN') {fence();mode='blocked';}
          throw error;
        }
      });
    },
    managedLease() {
      if(!allowed()) return fail('OWNER_UNAVAILABLE');
      if(!record?.managed || !lease) return fail('MANAGED_NOT_IMPORTED');
      return leaseInfo();
    },
    async readManaged(request) {
      const copy=structuredClone(request);checkLease(copy);
      return queue(async()=>{
        checkLease(copy);
        try {const bytes=await validateManagedFile();checkLease(copy);return bytes;}
        catch(error) {if(['MANAGED_SOURCE_CHANGED','MANAGED_FILE_MISSING','MANAGED_FILE_INVALID'].includes(error?.message)){fence();mode='blocked';}throw error;}
      });
    },
    // Explicit read-only reconciliation after an interrupted browser handoff.
    // This does not clear a pending/browser marker or grant a writer.
    async readManagedForRecovery() {
      const recoverable=()=>['browser','blocked','stored'].includes(mode) || (mode==='headless' && !authorized);
      if(!record?.managed || !host.available || !recoverable()) return fail('OWNER_UNAVAILABLE');
      return queue(async()=>{
        if(!record?.managed || !host.available || !recoverable()) return fail('OWNER_UNAVAILABLE');
        const bytes=await host.readManaged(),project=await decodeProjectBundle(bytes);
        if(project.manifest.documentId!==documentId) return fail('MANAGED_SOURCE_CHANGED');
        return {bytes,managed:{managedId:record.managed.managedId,documentId,version:project.manifest.documentRevision,sha256:digest(bytes)}};
      });
    },
    // Inspect only the installed SDK identity in an unrelated temporary
    // document; the interrupted managed document remains blocked.
    async readBuildForRecovery() {
      if(!['blocked','stored'].includes(mode) || !host.available) return fail('OWNER_UNAVAILABLE');
      return queue(async()=>{
        if(!['blocked','stored'].includes(mode) || !host.available) return fail('OWNER_UNAVAILABLE');
        let tempId;do {tempId=randomBytes(16).toString('hex');} while(!id(tempId));
        const temporary=await host.open({documentId:tempId,permission:'contextUnavailable'});
        try {return await temporary.readBuildInfo();} finally {await temporary.close();}
      });
    },
    async saveManaged(request) {
      const copy=structuredClone(request);checkLease(copy);
      return queue(async()=>{
        checkLease(copy);const epoch=authorizationEpoch, previous=record.managed;
        try {
          const {bytes,checkpoint,revision}=await prepareProject();
          if(bytes.length>32*1024*1024) return fail('PROJECT_TOO_LARGE');
          checkLease(copy);
          await save('pending',checkpoint);
          if(!allowed() || epoch!==authorizationEpoch) {await save('clean',checkpoint);return fail('MANAGED_LEASE_STALE');}
          const sha256=await host.replaceManaged(bytes,previous.sha256);
          if(sha256!==digest(bytes)) return fail('MANAGED_OUTCOME_UNKNOWN');
          const managed={...previous,revision,sha256};
          await save('clean',checkpoint,undefined,undefined,managed);
          if(!allowed() || epoch!==authorizationEpoch) return fail('MANAGED_OUTCOME_UNKNOWN');
          return leaseInfo();
        } catch(error) {
          if(record?.status==='pending' || error?.message==='MANAGED_OUTCOME_UNKNOWN') {fence();mode='blocked';}
          throw error;
        }
      });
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
  return publicOwner;
}

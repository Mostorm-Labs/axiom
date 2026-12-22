// Private worker: the shared C++ planner owns validation and conversion. This
// adapter only transports bounded results and supplies browser-owned storage.
import createPlanner from './nearhub-planner.mjs';
const prefix='axiom-nearhub-stage-v1-';
let database=null,name='',releaseLock=null,modulePromise;
const request = r => new Promise((resolve,reject)=>{
  r.onsuccess=()=>resolve(r.result);r.onerror=()=>reject(r.error||Error('indexeddb'));
  r.onblocked=()=>reject(Error('indexeddb blocked'));
});
const remove = dbName => new Promise((resolve,reject)=>{
  const timer=setTimeout(()=>reject(Error('indexeddb cleanup timed out')),5000);
  const pending=indexedDB.deleteDatabase(dbName);
  pending.onsuccess=()=>{clearTimeout(timer);resolve();};
  pending.onerror=()=>{clearTimeout(timer);reject(pending.error||Error('indexeddb cleanup failed'));};
});
async function collectOrphans() {
  if(typeof indexedDB?.databases!=='function'||!navigator.locks||!globalThis.crypto?.randomUUID)
    throw Error('private browser storage unavailable');
  for(const item of await indexedDB.databases()) {
    if(typeof item.name!=='string'||!item.name.startsWith(prefix))continue;
    await navigator.locks.request(item.name,{ifAvailable:true},async lock=>{if(lock)await remove(item.name);});
  }
}
async function locked(dbName) {
  let release;const hold=new Promise(resolve=>{release=resolve;});
  await new Promise((resolve,reject)=>{
    navigator.locks.request(dbName,{mode:'exclusive'},async lock=>{
      if(!lock){reject(Error('storage lock unavailable'));return;}
      releaseLock=release;resolve();await hold;
    }).catch(reject);
  });
}
globalThis.__axiomNearHubSpool={
  async open() {
    if(database)return;
    await collectOrphans();
    if(!name.startsWith(prefix))throw Error('storage identity unavailable');
    await locked(name);
    try {
      const opening=indexedDB.open(name,1);
      opening.onupgradeneeded=()=>opening.result.createObjectStore('records');
      database=await request(opening);
      database.onversionchange=()=>database.close();
      postMessage({event:'storage',name});
    } catch(error) {releaseLock?.();releaseLock=null;name='';throw error;}
  },
  async put(offset,bytes) {
    if(!database)throw Error('storage closed');
    const tx=database.transaction('records','readwrite');
    const done=new Promise((resolve,reject)=>{tx.oncomplete=resolve;tx.onerror=()=>reject(tx.error);tx.onabort=()=>reject(tx.error||Error('aborted'));});
    tx.objectStore('records').put(bytes,offset);await done;
  },
  async get(offset) {
    if(!database)throw Error('storage closed');
    return request(database.transaction('records','readonly').objectStore('records').get(offset));
  },
  async close() {
    if(database)database.close();database=null;
    try {if(name)await remove(name);} finally {name='';releaseLock?.();releaseLock=null;}
  },
};
async function planner() {return modulePromise??=(createPlanner());}
async function call(method,args=[],types=[]) {
  const module=await planner();
  const result=await module.ccall('axiom_nearhub_worker_'+method,'string',types,args,{async:true});
  const reply=JSON.parse(result);if(!reply.ok)throw Object.assign(Error(reply.code),{code:reply.code});return reply;
}
let chain=Promise.resolve();
self.onmessage=event=>{
  const {id,action}=event.data;
  chain=chain.then(async()=>{
    let result;
    if(action==='begin') {
      if(typeof event.data.storageName!=='string'||!event.data.storageName.startsWith(prefix))
        throw Object.assign(Error('INVALID_ARGUMENT'),{code:'INVALID_ARGUMENT'});
      name=event.data.storageName;result=await call('begin',[event.data.font||''],['string']);
    }
    else if(action==='append') {
      const module=await planner(),bytes=new Uint8Array(event.data.bytes);
      await call('source_begin');
      for(let offset=0;offset<bytes.length;offset+=262144){
        const part=bytes.subarray(offset,Math.min(offset+262144,bytes.length));
        const ptr=module._malloc(part.length);
        if(!ptr)throw Object.assign(Error('OUT_OF_MEMORY'),{code:'OUT_OF_MEMORY'});
        try {module.HEAPU8.set(part,ptr);await call('source_append',[ptr,part.length],['number','number']);}
        finally {module._free(ptr);}
      }
      result=await call('source_end');
    } else if(action==='prepare'||action==='next'||action==='close') result=await call(action);
    else throw Object.assign(Error('INVALID_ARGUMENT'),{code:'INVALID_ARGUMENT'});
    postMessage({id,result});
  }).catch(error=>{postMessage({id,error:{code:error?.code||'IMPORT_FAILED_DISCARD_STAGING'}});});
};

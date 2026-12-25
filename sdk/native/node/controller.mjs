// Private source-profile adapter for a host-owned native process. No native
// handle or raw Session transport is returned to its caller.
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {fileURLToPath} from 'node:url';
import {createTransportController} from '../../api/internal/transport.mjs';
import {SDK_VERSION} from '../../api/axiom.mjs';

export async function createHeadlessHost({library, directory, python = 'python3', onFailure = () => {}}) {
  if (typeof library !== 'string' || !library.startsWith('/') || (directory !== undefined && (typeof directory !== 'string' || !directory.startsWith('/')))) throw Error('INVALID_OPTIONS');
  const child = spawn(python, ['-u', fileURLToPath(new URL('./worker.py', import.meta.url)), library],
    {stdio:['pipe','pipe','ignore']});
  const lines = createInterface({input:child.stdout, crlfDelay:Infinity});
  const pending = new Map();
  let nextId = 0, closed = false, failed = false, sessionOpen = false;
  const exited = new Promise(resolve => {child.once('exit', resolve); child.once('error', resolve);});
  const failAll = () => {
    if (failed || closed) return;
    failed = true;
    for (const p of pending.values()) {clearTimeout(p.timer); p.reject(Error('NATIVE_OUTCOME_UNKNOWN'));}
    pending.clear(); child.kill(); try {onFailure();} catch {}
  };
  child.on('error', failAll); child.on('exit', failAll); child.stdin.on('error', failAll);
  lines.on('line', line => {
    let message;
    try {message = JSON.parse(line);} catch {failAll(); return;}
    const p = pending.get(message?.id);
    if (!p) {failAll(); return;}
    pending.delete(message.id); clearTimeout(p.timer);
    if (message.error) p.reject(Error(message.error)); else p.resolve(message.result);
  });
  const send = (action, fields = {}) => {
    if (failed || closed) return Promise.reject(Error('NATIVE_UNAVAILABLE'));
    if (pending.size >= 64) return Promise.reject(Error('CAPACITY'));
    const id = ++nextId;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(failAll, 15000);
      pending.set(id, {resolve, reject, timer});
      child.stdin.write(JSON.stringify({id, action, ...fields}) + '\n');
    });
  };
  try {if (directory !== undefined) await send('lock', {directory});} catch (error) {failAll(); throw error;}
  return Object.freeze({
    get available() {return !failed && !closed;},
    async open(options, snapshot = new Uint8Array()) {
      if (sessionOpen || !options || typeof options !== 'object' || !(snapshot instanceof Uint8Array) || snapshot.byteLength > 128 * 1024 * 1024) throw Error('INVALID_OPTIONS');
      sessionOpen = true;
      try {
        const {owner} = await send('open', {options, bytes:Buffer.from(snapshot).toString('base64')});
        if (!/^[0-9a-f]{32}$/.test(owner)) throw Error('INCOMPATIBLE_ENGINE');
        let controller;
        const port = {
          owner, version:SDK_VERSION,
          // Font recovery may use only bytes already held by this document's
          // resource owner. No filesystem path or ambient font source is read.
          fontSource:asset=>({key:`native-custody:${owner}:${asset.sha256}`,async read(report){
            const catalog=await controller.resources.list();
            const entry=catalog.entries.find(item=>item.kind===2 && item.sha256===asset.sha256 && BigInt(item.byteLength)===BigInt(asset.byteLength));
            if(!entry)throw Error('FONT_RESOURCE_UNAVAILABLE');
            const token=await controller.resources.token(entry.resourceId);if(!token)throw Error('FONT_RESOURCE_UNAVAILABLE');
            const bytes=new Uint8Array(await controller.resources.readBytes(token));
            if(bytes.length!==asset.byteLength)throw Error('FONT_RESOURCE_UNAVAILABLE');
            report(bytes.length,bytes.length);return bytes;
          }}),
          async request(command, args = {}, bytes) {
            if (bytes !== undefined && (!(bytes instanceof Uint8Array) || bytes.byteLength > 128 * 1024 * 1024)) throw Error('INVALID_BYTES');
            const result = await send('call', {request:{command, ...args}, bytes:Buffer.from(bytes ?? []).toString('base64')});
            if (!result?.reply || typeof result.bytes !== 'string') {failAll(); throw Error('INVALID_NATIVE_REPLY');}
            return {...result.reply, bytes:Uint8Array.from(Buffer.from(result.bytes, 'base64'))};
          },
          subscribe() {throw Error('SUBSCRIPTIONS_UNSUPPORTED');},
          async close() {await send('close'); sessionOpen = false;},
        };
        controller = createTransportController(port);
        const info = await controller.readBuildInfo();
        if (info.sdkVersion !== SDK_VERSION || info.apiVersion !== 1) {await controller.close(); throw Error('INCOMPATIBLE_ENGINE');}
        return controller;
      } catch (error) {failAll(); throw error;}
    },
    async readStore() {if (directory === undefined) throw Error('STORE_UNAVAILABLE'); return (await send('store.read')).state;},
    async writeStore(state) {if (directory === undefined) throw Error('STORE_UNAVAILABLE'); await send('store.write', {state});},
    async readManaged() {
      if (directory === undefined) throw Error('STORE_UNAVAILABLE');
      const result=await send('managed.read');return new Uint8Array(Buffer.from(result.bytes,'base64'));
    },
    async createManaged(bytes) {
      if(directory===undefined || !(bytes instanceof Uint8Array) || bytes.length>32*1024*1024) throw Error('INVALID_OPTIONS');
      return (await send('managed.create',{bytes:Buffer.from(bytes).toString('base64')})).sha256;
    },
    async replaceManaged(bytes,expected) {
      if(directory===undefined || !(bytes instanceof Uint8Array) || bytes.length>32*1024*1024 || !/^sha256:[0-9a-f]{64}$/.test(expected)) throw Error('INVALID_OPTIONS');
      return (await send('managed.replace',{bytes:Buffer.from(bytes).toString('base64'),expected})).sha256;
    },
    async close() {if (sessionOpen && !failed) throw Error('SESSION_ACTIVE'); closed = true; child.stdin.end(); await exited;},
  });
}

export async function createHeadlessController({library, options, snapshot = new Uint8Array(), python}) {
  const host = await createHeadlessHost({library, python});
  try {
    const controller = await host.open(options, snapshot);
    return Object.freeze({...controller, async close() {await controller.close(); await host.close();}});
  } catch (error) {await host.close().catch(() => {}); throw error;}
}

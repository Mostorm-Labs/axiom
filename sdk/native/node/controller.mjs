// Private source-profile adapter for a host-owned native process. No native
// handle or raw Session transport is returned to its caller.
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {fileURLToPath} from 'node:url';
import {createTransportController} from '../../api/internal/transport.mjs';
import {SDK_VERSION} from '../../api/axiom.mjs';

export async function createHeadlessController({library, options, snapshot = new Uint8Array(), python = 'python3'}) {
  if (typeof library !== 'string' || !library.startsWith('/') || !options || typeof options !== 'object' ||
      !(snapshot instanceof Uint8Array) || snapshot.byteLength > 128 * 1024 * 1024) throw Error('INVALID_OPTIONS');
  const child = spawn(python, ['-u', fileURLToPath(new URL('./worker.py', import.meta.url)), library],
    {stdio:['pipe','pipe','ignore']});
  const lines = createInterface({input:child.stdout, crlfDelay:Infinity});
  const pending = new Map();
  let nextId = 0, closed = false, failed = false;
  const failAll = () => {
    if (failed) return;
    failed = true;
    for (const p of pending.values()) {clearTimeout(p.timer); p.reject(Error('NATIVE_OUTCOME_UNKNOWN'));}
    pending.clear(); child.kill();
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
  try {
    const {owner} = await send('open', {options, bytes:Buffer.from(snapshot).toString('base64')});
    if (!/^[0-9a-f]{32}$/.test(owner)) throw Error('INCOMPATIBLE_ENGINE');
    const port = {
      owner, version:SDK_VERSION,
      async request(command, args = {}, bytes) {
        if (bytes !== undefined && (!(bytes instanceof Uint8Array) || bytes.byteLength > 128 * 1024 * 1024)) throw Error('INVALID_BYTES');
        const result = await send('call', {request:{command, ...args}, bytes:Buffer.from(bytes ?? []).toString('base64')});
        if (!result?.reply || typeof result.bytes !== 'string') {failAll(); throw Error('INVALID_NATIVE_REPLY');}
        return {...result.reply, bytes:Uint8Array.from(Buffer.from(result.bytes, 'base64'))};
      },
      subscribe() {throw Error('SUBSCRIPTIONS_UNSUPPORTED');},
      async close() {await send('close'); closed = true; child.stdin.end();},
    };
    const controller = createTransportController(port);
    const info = await controller.readBuildInfo();
    if (info.sdkVersion !== SDK_VERSION || info.apiVersion !== 1) {
      await controller.close();
      throw Error('INCOMPATIBLE_ENGINE');
    }
    return controller;
  } catch (error) {failAll(); throw error;}
}

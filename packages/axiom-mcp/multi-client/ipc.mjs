import { createServer } from 'node:net';
import { lstat, realpath, unlink } from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { timingSafeEqual } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const MAX = 12 * 1024 * 1024;
const fail = code => new Error(code);

// This is a same-user IPC boundary, not isolation from hostile processes with
// the same OS account. The parent directory must already be private.
export async function privateDirectory(dir) {
  if (process.platform === 'win32' || !path.isAbsolute(dir) || await realpath(dir) !== dir) throw fail('IPC_DIRECTORY_INVALID');
  const s = await lstat(dir);
  if (!s.isDirectory() || s.uid !== process.getuid() || (s.mode & 0o077)) throw fail('IPC_DIRECTORY_INVALID');
  return dir;
}

function acquireLock(dir) {
  return new Promise((resolve, reject) => {
    const child = spawn('python3', [fileURLToPath(new URL('./lock.py', import.meta.url)), path.join(dir, 'owner.lock')], {stdio:['pipe','pipe','ignore']});
    let ready = false, output = '';
    child.stdout.on('data', b => {
      output += b.toString();
      if (!ready && output === 'locked\n') { ready = true; resolve(child); }
    });
    child.once('error', reject);
    child.once('exit', () => { if (!ready) reject(fail('IPC_OWNER_BUSY')); });
  });
}

// Newline-framed MCP JSON. Once authenticated, each connection gets a fresh
// transport and a grant chosen by the owner, never by the connecting client.
export async function listenShared({ directory, grants, createSession }) {
  await privateDirectory(directory);
  if (!Array.isArray(grants) || !grants.length || grants.some(g => typeof g.token !== 'string' || Buffer.byteLength(g.token) < 32) || new Set(grants.map(g => g.token)).size !== grants.length) throw fail('IPC_CONFIG_INVALID');
  const lock = await acquireLock(directory);
  const socketPath = path.join(directory, 'broker.sock');
  let stopping = false;
  const sockets = new Set();
  const server = createServer(socket => {
    if (sockets.size >= 32) { socket.destroy(); return; }
    sockets.add(socket);
    let buffer = Buffer.alloc(0), authenticated = false, session, timer, closed = false, notified = false;
    let chain = Promise.resolve();
    const notifyClose = () => { if (!notified && session?.onclose) { notified = true; session.onclose(); } };
    const close = () => { closed = true; clearTimeout(timer); sockets.delete(socket); notifyClose(); };
    socket.on('error', () => {});
    socket.on('close', close);
    timer = setTimeout(() => socket.destroy(), 5000);
    socket.on('data', chunk => {
      buffer = Buffer.concat([buffer, chunk]);
      if (buffer.length > MAX) { socket.destroy(); return; }
      let i;
      while ((i = buffer.indexOf(10)) !== -1) {
        const line = buffer.subarray(0, i); buffer = buffer.subarray(i + 1);
        chain = chain.then(async () => {
          let message;
          try { message = JSON.parse(line.toString('utf8')); } catch { throw fail('IPC_INVALID'); }
          if (!authenticated) {
            const supplied = typeof message?.token === 'string' ? Buffer.from(message.token) : Buffer.alloc(0);
            const grant = grants.find(g => { const expected = Buffer.from(g.token); return supplied.length === expected.length && timingSafeEqual(supplied, expected); });
            if (!grant || Object.keys(message).length !== 1) throw fail('IPC_ACCESS_DENIED');
            authenticated = true; clearTimeout(timer);
            session = {
              onmessage: undefined, onclose: undefined, onerror: undefined,
              start: async () => {},
              send: async value => { if (socket.destroyed) throw fail('IPC_CLOSED'); const data = JSON.stringify(value) + '\n'; if (Buffer.byteLength(data) > MAX) throw fail('IPC_LIMIT'); socket.write(data); },
              close: async () => { socket.end(); },
            };
            await createSession(session, grant.policy);
            if (closed || socket.destroyed) { notifyClose(); return; }
            socket.write('{"ready":true}\n');
          } else {
            if (!message || message.jsonrpc !== '2.0' || !session?.onmessage) throw fail('IPC_INVALID');
            session.onmessage(message);
          }
        }).catch(() => socket.destroy());
      }
    });
  });
  const cleanup = async () => {
    if (stopping) return; stopping = true;
    for (const socket of sockets) socket.destroy();
    await new Promise(resolve => server.close(resolve));
    lock.stdin.end();
  };
  // Losing the lock invalidates the entire owner; stop before serving further work.
  lock.once('exit', () => { if (!stopping) { for (const socket of sockets) socket.destroy(); process.exit(1); } });
  try {
    // Only the holder of the kernel lock may remove a stale socket.
    try { const s = await lstat(socketPath); if (!s.isSocket() || s.uid !== process.getuid()) throw fail('IPC_SOCKET_INVALID'); await unlink(socketPath); } catch (e) { if (e.code !== 'ENOENT') throw e; }
    await new Promise((resolve, reject) => { server.once('error', reject); server.listen(socketPath, () => { server.off('error', reject); resolve(); }); });
    const { chmod } = await import('node:fs/promises');
    await chmod(socketPath, 0o600);
  } catch (e) { lock.stdin.end(); throw e; }
  return { close: cleanup, socketPath };
}

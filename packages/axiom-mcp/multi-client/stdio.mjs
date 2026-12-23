#!/usr/bin/env node
import { connect } from 'node:net';
import { lstat } from 'node:fs/promises';
import path from 'node:path';
import { privateDirectory } from './ipc.mjs';

const MAX = 12 * 1024 * 1024;
// Unknown tool calls are treated as potentially mutating on disconnect.
const reads = new Set(['live_targets', 'live_sessions', 'live_select', 'live_read', 'live_screenshot']);
const directory = process.argv[2], token = process.env.AXIOM_IPC_TOKEN;
if (process.argv.length !== 3 || typeof token !== 'string' || Buffer.byteLength(token) < 32) throw new Error('IPC_CONFIG_INVALID');
await privateDirectory(directory);
const socketPath = path.join(directory, 'broker.sock');
const stat = await lstat(socketPath);
if (!stat.isSocket() || stat.uid !== process.getuid() || (stat.mode & 0o077)) throw new Error('IPC_SOCKET_INVALID');
const socket = connect(socketPath);
const pending = new Map();
let ready = false, ended = false, input = Buffer.alloc(0), output = Buffer.alloc(0);
const authTimer = setTimeout(() => socket.destroy(),5000);
process.stdin.pause();
const stop = () => {
  if (ended) return; ended = true; clearTimeout(authTimer);
  for (const [id, request] of pending) {
    const message = request.write ? 'LIVE_WRITE_OUTCOME_UNKNOWN' : 'LIVE_TARGET_UNAVAILABLE';
    const response = request.tool ? {result:{isError:true,content:[{type:'text',text:message}]}} : {error:{code:-32000,message}};
    process.stdout.write(JSON.stringify({jsonrpc:'2.0',id,...response}) + '\n');
  }
  pending.clear(); process.stdin.pause(); process.stdout.end();
};
socket.on('error', stop);
socket.on('close', stop);
socket.on('connect', () => socket.write(JSON.stringify({token}) + '\n'));
socket.on('data', chunk => {
  output = Buffer.concat([output, chunk]);
  if (output.length > MAX) { socket.destroy(); return; }
  let index;
  while ((index = output.indexOf(10)) !== -1) {
    const line = output.subarray(0, index); output = output.subarray(index + 1);
    let message;
    try { message = JSON.parse(line.toString('utf8')); } catch { socket.destroy(); return; }
    if (!ready) {
      if (message?.ready !== true) { socket.destroy(); return; }
      ready = true; clearTimeout(authTimer); process.stdin.resume(); continue;
    }
    if (Object.hasOwn(message, 'id') && !message.method) pending.delete(message.id);
    process.stdout.write(Buffer.concat([line, Buffer.from('\n')]));
  }
});
process.stdin.on('data', chunk => {
  input = Buffer.concat([input, chunk]);
  if (input.length > MAX) { socket.destroy(); return; }
  let index;
  while ((index = input.indexOf(10)) !== -1) {
    const line = input.subarray(0, index); input = input.subarray(index + 1);
    let message;
    try { message = JSON.parse(line.toString('utf8')); } catch { socket.destroy(); return; }
    if (!message || message.jsonrpc !== '2.0') { socket.destroy(); return; }
    if (Object.hasOwn(message, 'id') && message.method) pending.set(message.id, {tool:message.method === 'tools/call',write:message.method === 'tools/call' && !reads.has(message.params?.name)});
    socket.write(Buffer.concat([line, Buffer.from('\n')]));
  }
});
process.stdin.on('end', () => socket.end());

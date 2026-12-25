import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes, randomUUID} from 'node:crypto';
import {createRequire} from 'node:module';
import path from 'node:path';
import WebSocket from 'ws';

const candidate = process.env.AXIOM_P0_MCP_PACKAGE_DIR;
test('real candidate MCP stdio with simulated RPC Agent', {skip: !candidate && 'set AXIOM_P0_MCP_PACKAGE_DIR to an isolated built candidate', timeout: 15000}, async () => {
  assert.ok(path.isAbsolute(candidate));
  const require = createRequire(path.join(candidate, 'package.json'));
  const {Client} = await import(require.resolve('@modelcontextprotocol/sdk/client/index.js'));
  const {StdioClientTransport} = await import(require.resolve('@modelcontextprotocol/sdk/client/stdio.js'));
  const token = randomBytes(32).toString('hex'), origin = 'http://127.0.0.1:49123';
  const transport = new StdioClientTransport({command: process.execPath, args: [path.join(candidate, 'dist/server.js'), '--live-port', '0', '--live-origin', origin], env: {AXIOM_LIVE_TOKEN: token}, stderr: 'pipe'});
  let diagnostics = '';
  const portReady = new Promise(resolve => transport.stderr.on('data', chunk => {
    diagnostics += chunk.toString();
    const match = diagnostics.match(/listening on 127\.0\.0\.1:(\d+)/);
    if (match) resolve(Number(match[1]));
  }));
  const client = new Client({name: 'p0-stdio-candidate', version: '1'});
  const sockets = [];
  const call = (name, args = {}) => client.callTool({name, arguments: args});
  const parse = result => { assert.notEqual(result.isError, true); return JSON.parse(result.content[0].text); };
  const message = socket => new Promise(resolve => socket.once('message', resolve));
  async function register(port) {
    const socket = new WebSocket(`ws://127.0.0.1:${port}/`, {origin}); sockets.push(socket);
    await new Promise((resolve,reject) => {socket.once('open',resolve);socket.once('error',reject);});
    const response = message(socket);
    socket.send(JSON.stringify({jsonrpc:'2.0',id:'r',method:'session.register',params:{protocol:'axiom-live/1',token,sessionId:'s',canvasId:'c',generation:randomUUID(),capabilities:['scene.read','scene.patch']}}));
    return {socket, target: {sessionId:'s',canvasId:'c',connectionId:JSON.parse((await response).toString()).result.connectionId}};
  }
  try {
    await client.connect(transport);
    const port = await portReady;
    const first = await register(port);
    assert.deepEqual(parse(await call('live_targets')), [first.target]);
    const basis = {stamp:'18446744073709551615',owner:'opaque'};
    const readRequest = message(first.socket);
    const read = call('live_read', {target:first.target});
    const readMessage = JSON.parse((await readRequest).toString());
    assert.equal(readMessage.method, 'scene.read');
    first.socket.send(JSON.stringify({jsonrpc:'2.0',id:readMessage.id,result:{basis}}));
    assert.deepEqual(parse(await read), {basis});
    const writeRequest = message(first.socket);
    const pending = call('live_patch', {target:first.target,basis,changes:[]});
    const write = JSON.parse((await writeRequest).toString());
    assert.equal(write.method, 'scene.patch'); assert.deepEqual(write.params.basis, basis);
    first.socket.terminate();
    const outcome = await pending;
    assert.equal(outcome.isError, true);
    assert.match(outcome.content[0].text, /LIVE_WRITE_OUTCOME_UNKNOWN/);
    assert.equal(outcome.content[0].text.includes(token), false);
    const second = await register(port);
    assert.notEqual(second.target.connectionId, first.target.connectionId);
    let count = 0;
    second.socket.on('message', raw => {
      const request = JSON.parse(raw.toString()); count++;
      assert.equal(request.method, 'scene.read');
      second.socket.send(JSON.stringify({jsonrpc:'2.0',id:request.id,result:{basis}}));
    });
    assert.deepEqual(parse(await call('live_read', {target:second.target})), {basis});
    assert.equal(count, 1);
    assert.equal(parse(await call('live_revoke', {target:second.target})).revoked, true);
    assert.equal((await call('live_read', {target:second.target})).isError, true);
    assert.equal(diagnostics.includes(token), false);
  } finally { for (const socket of sockets) socket.terminate(); await client.close(); }
});

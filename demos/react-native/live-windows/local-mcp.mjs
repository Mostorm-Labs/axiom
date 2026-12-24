import {createServer} from 'node:http';
import {timingSafeEqual} from 'node:crypto';
import {McpServer} from '@modelcontextprotocol/sdk/server/mcp.js';
import {StreamableHTTPServerTransport} from '@modelcontextprotocol/sdk/server/streamableHttp.js';
import {z} from 'zod';
import {LiveRpcServer} from './live-rpc.js';
import {registerLiveRpcTools} from './live-stdio.js';

// This process owns the board connection while Codex opens its own HTTP
// sessions for tool discovery and for the interactive conversation.
const [livePort, mcpPort] = process.argv.slice(2).map(Number);
const liveToken = process.env.AXIOM_LIVE_TOKEN ?? '';
const mcpToken = process.env.AXIOM_RNW_MCP_TOKEN ?? '';
const validPort = port => Number.isInteger(port) && port >= 1 && port <= 65535;
const tokenPattern = /^[a-f0-9]{64}$/;
if (!validPort(livePort) || !validPort(mcpPort) || livePort === mcpPort ||
    !tokenPattern.test(liveToken) || !tokenPattern.test(mcpToken) || liveToken === mcpToken) throw new Error('LIVE_CONFIG_INVALID');

const route = new LiveRpcServer(liveToken, new Set(['http://axiom-rnw.invalid']), false, undefined, true);
const host = `127.0.0.1:${mcpPort}`;
const authorization = Buffer.from(`Bearer ${mcpToken}`);
const maxBody = 12 * 1024 * 1024;
let active = 0;

function localToolRegistry(server) {
  return {registerTool(name, config, handler) {
    if (name !== 'live_patch' && name !== 'live_patch_atomic') return server.registerTool(name, config, handler);
    // Codex Code Mode can reliably project string items in a tool array.
    // Decode at this edge and leave scene semantics and basis checks to the SDK.
    const changes = z.array(z.string().describe('One ScenePatch object encoded as JSON text.')).max(4096);
    return server.registerTool(name, {...config, inputSchema:{...config.inputSchema, changes}}, async (args, extra) => {
      let patches;
      try {
        patches = args.changes.map(value => JSON.parse(value));
        if (patches.some(patch => !patch || Array.isArray(patch) || typeof patch !== 'object')) throw new Error();
        if (name === 'live_patch_atomic' && patches.some(patch =>
          patch.action !== 'add' || patch.after?.kind !== 'shape' || Object.keys(patch).length !== 2)) throw new Error();
      } catch { throw new Error('LIVE_ARGUMENTS_INVALID'); }
      return handler({...args, changes:patches}, extra);
    });
  }};
}

const listener = createServer(async (req, res) => {
  const supplied = Buffer.from(req.headers.authorization ?? '');
  if (req.headers.host !== host || (req.headers.origin && req.headers.origin !== `http://${host}`) ||
      supplied.length !== authorization.length || !timingSafeEqual(supplied, authorization)) {
    res.writeHead(403).end();
    return;
  }
  if (req.url !== '/mcp') { res.writeHead(404).end(); return; }
  if (req.method !== 'POST') { res.writeHead(405, {Allow:'POST'}).end(); return; }
  if (active >= 16) { res.writeHead(429).end(); return; }
  if (Number(req.headers['content-length']) > maxBody) { res.writeHead(413).end(); return; }
  ++active;
  let server;
  try {
    const chunks = [];
    let length = 0;
    for await (const chunk of req) {
      length += chunk.length;
      if (length > maxBody) { req.destroy(); return; }
      chunks.push(chunk);
    }
    const message = JSON.parse(Buffer.concat(chunks).toString('utf8'));
    server = new McpServer({name:'axiom-rnw-local-live', version:'1.0.0'});
    registerLiveRpcTools(localToolRegistry(server), route, {allow: (_target, permission) => permission !== 'revoke'});
    const transport = new StreamableHTTPServerTransport({sessionIdGenerator:undefined, enableJsonResponse:true});
    await server.connect(transport);
    await transport.handleRequest(req, res, message);
  } catch {
    if (!res.headersSent) res.writeHead(400).end();
  } finally {
    try { await server?.close(); } finally { --active; }
  }
});
try {
  await route.listen(livePort);
  await new Promise((resolve, reject) => {
    listener.once('error', reject);
    listener.listen(mcpPort, '127.0.0.1', resolve);
  });
} catch (error) {
  await route.close();
  throw error;
}
console.log('Axiom RNW local Live ready.');

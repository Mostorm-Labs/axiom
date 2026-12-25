import {createServer} from 'node:http';
import {timingSafeEqual} from 'node:crypto';
import {renameSync, writeFileSync} from 'node:fs';
import {McpServer} from '@modelcontextprotocol/sdk/server/mcp.js';
import {StreamableHTTPServerTransport} from '@modelcontextprotocol/sdk/server/streamableHttp.js';
import {z} from 'zod';
import {LiveRpcServer} from './live-rpc.js';
import {registerLiveRpcTools} from './live-stdio.js';
import {createSlowDraw, maxSlowDelay, maxSlowShapes, minSlowDelay, validSlowDelay} from './slow-draw.mjs';

// This process owns the board connection while Codex opens its own HTTP
// sessions for tool discovery and for the interactive conversation.
const args = process.argv.slice(2);
const [livePort, mcpPort] = args.slice(0, 2).map(Number);
const slowDelay = args.length === 3 ? Number(args[2]) : undefined;
const liveToken = process.env.AXIOM_LIVE_TOKEN ?? '';
const mcpToken = process.env.AXIOM_RNW_MCP_TOKEN ?? '';
const validPort = port => Number.isInteger(port) && port >= 1 && port <= 65535;
const tokenPattern = /^[a-f0-9]{64}$/;
if (!validPort(livePort) || !validPort(mcpPort) || livePort === mcpPort || args.length > 3 ||
    (slowDelay !== undefined && !validSlowDelay(slowDelay)) ||
    !tokenPattern.test(liveToken) || !tokenPattern.test(mcpToken) || liveToken === mcpToken) throw new Error('LIVE_CONFIG_INVALID');

const route = new LiveRpcServer(liveToken, new Set(['http://axiom-rnw.invalid']), false, undefined, true);
const progressFile = process.env.AXIOM_RNW_DRAW_PROGRESS;
const slowDraw = slowDelay === undefined ? undefined : createSlowDraw(route, (progress, basis, target) => {
  if (!progressFile || !basis?.documentId || !basis?.target) return;
  // The launcher shares this per-run presentation file with its RNW window only.
  const temporary = `${progressFile}.tmp`;
  writeFileSync(temporary, JSON.stringify({progress, connectionId:target.connectionId, documentId:basis.documentId, mount:basis.target, at:Date.now()}), 'utf8');
  renameSync(temporary, progressFile);
});
const host = `127.0.0.1:${mcpPort}`;
const authorization = Buffer.from(`Bearer ${mcpToken}`);
const maxBody = 12 * 1024 * 1024;
let active = 0;

function localToolRegistry(server, requestSignal) {
  return {registerTool(name, config, handler) {
    if (name === 'live_patch_atomic' && slowDraw) {
      const target = config.inputSchema.target;
      const text = value => ({content: [{type: 'text', text: JSON.stringify(value)}]});
      server.registerTool('live_draw_slow', {
        description: 'Demo only: add editable shapes one at a time, in array order, with a pause between commits. ' +
            'Pass the exact target from live_select and fresh basis from live_read. Each changes entry is a JSON string. ' +
            'Use exactly these fields, changing geometry, colors and a unique 32-digit lowercase hex ID per shape: ' +
            '{"action":"add","after":{"id":"c1c16694a88546fab318da778973647e","kind":"shape","shape":"ellipse",' +
            '"width":40,"height":40,"transform":[1,0,0,1,400,200],"style":{"fill":[1,0,0,1],"stroke":[0,0,0,1],' +
            '"fillEnabled":true,"strokeEnabled":false,"strokeWidth":1,"opacity":1}}}. ' +
            'Shapes: rectangle, ellipse, triangle, diamond, parallelogram. Omit delayMs to use the configured speed. ' +
            'Stops on conflict or lost board. Check the result. Do not repeat rejected or unknown writes.',
        inputSchema: {target, basis: z.any(),
          changes: z.array(z.string().max(2048).describe('JSON text for {action:"add",after:{id,kind:"shape",shape,width,height,transform,style}}. ' +
            'Use nonzero 32-digit lowercase hex IDs, a translation transform, and RGBA arrays with channels in 0–1.')).min(1).max(maxSlowShapes),
          delayMs: z.number().int().min(minSlowDelay).max(maxSlowDelay).optional()},
      }, async (input, extra) => text(await slowDraw.run({...input, delayMs: input.delayMs ?? slowDelay},
        AbortSignal.any([requestSignal, extra.signal]))));
      server.registerTool('live_draw_progress', {
        description: 'Read the current slow drawing phase, pending document-space landing point and last confirmed commit for this target.',
        inputSchema: {target},
      }, ({target}) => text(slowDraw.progress(target)));
      server.registerTool('live_draw_cancel', {
        description: 'Stop further slow drawing on this target. Confirmed commits remain and an in-flight write can still finish.',
        inputSchema: {target},
      }, ({target}) => text(slowDraw.cancel(target)));
    }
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
  const request = new AbortController();
  res.on('close', () => { if (!res.writableEnded) request.abort(); });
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
    registerLiveRpcTools(localToolRegistry(server, request.signal), route, {allow: (_target, permission) => permission !== 'revoke'});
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

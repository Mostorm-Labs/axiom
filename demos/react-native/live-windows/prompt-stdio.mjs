import {appendFileSync, existsSync} from 'node:fs';
import {writeFile} from 'node:fs/promises';
import {basename, dirname, join} from 'node:path';
import {createHash} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';
import {McpServer} from '@modelcontextprotocol/sdk/server/mcp.js';
import {StdioServerTransport} from '@modelcontextprotocol/sdk/server/stdio.js';
import {z} from 'zod';
import {LiveRpcServer} from './live-rpc.js';
import {registerLiveRpcTools} from './live-stdio.js';

const token = process.env.AXIOM_LIVE_TOKEN;
if (!/^[a-f0-9]{64}$/.test(token ?? '')) throw new Error('LIVE_CONFIG_INVALID');
delete process.env.AXIOM_LIVE_TOKEN;
const rpc = new LiveRpcServer(token, new Set(['http://axiom-rnw.invalid']), false, undefined, true);
// The opt-in native diagnostic file is created before this scoped MCP starts.
// Keep only counts, revisions and a digest for comparing consecutive readbacks.
const turn = /^axiom-rnw-codex-([a-f0-9]{32})$/.exec(basename(process.cwd()));
const log = turn && join(dirname(process.cwd()), 'axiom-rnw-turn-' + turn[1] + '.log');
const tracing = log && existsSync(log);
function trace(name, result, failed = false, timing) {
  if (!tracing) return;
  try {
    const objects = result?.scene?.objects;
    const record = {time:Date.now(), name, failed, ...timing, generation:result?.generation,
      applied:result?.results?.filter(row => row.status === 'applied').length, objects:objects?.length};
    if (objects) record.digest = createHash('sha256').update(JSON.stringify(objects)).digest('hex');
    if (result?.basis?.target) record.board = createHash('sha256')
      .update(JSON.stringify([result.basis.documentId,result.basis.target])).digest('hex').slice(0,16);
    appendFileSync(log + '.mcp', JSON.stringify(record) + '\n');
  } catch { /* A diagnostic failure must never change the tool result. */ }
}
try {
  const port = await rpc.listen(0);
  await writeFile('axiom-live.port', String(port), {flag:'wx', mode:0o600});

  // Hold MCP initialization until registration, then pin dispatch to that grant.
  const deadline = Date.now() + 25000;
  let target;
  while (!target && Date.now() < deadline) {
    const targets = rpc.targets();
    if (targets.length > 1) throw new Error('LIVE_TARGET_UNAVAILABLE');
    [target] = targets;
    if (!target) await delay(50);
  }
  if (!target) throw new Error('LIVE_TARGET_UNAVAILABLE');
  trace('board-registered');

  const server = new McpServer({name:'axiom-rnw-prompt-live', version:'0.1.0'});
  let canWrite = true;
  registerLiveRpcTools({registerTool(name, config, handler) {
    if (name !== 'live_patch' && name !== 'live_patch_atomic') {
      if (!tracing || !['live_targets','live_select','live_read'].includes(name)) return server.registerTool(name, config, handler);
      return server.registerTool(name, config, async (args, extra) => {
        const start = Date.now();
        try {
          const result = await handler(args, extra);
          try {
            const data = result.content[0].text;
            trace(name, name === 'live_read' ? JSON.parse(data) : null, !!result.isError,
              {elapsedMs:Date.now()-start, bytes:Buffer.byteLength(data)});
          } catch { trace(name, null, true); }
          return result;
        } catch (error) {
          trace(name, null, true, {elapsedMs:Date.now()-start});
          throw error;
        }
      });
    }
    // Give Codex a concrete array item type. Its tool transport encodes the
    // existing Live schema's unconstrained array items as strings.
    return server.registerTool(name, {...config, inputSchema:{...config.inputSchema,
      changes:z.array(z.string().describe('One complete ScenePatch object encoded as JSON text.')).max(4096),
    }}, async ({changes, ...args}, extra) => {
      let patches;
      try {
        patches = changes.map(value => JSON.parse(value));
        if (patches.some(patch => !patch || Array.isArray(patch) || typeof patch !== 'object')) throw new Error();
      } catch { trace('invalid-patch', null, true); throw new Error('LIVE_ARGUMENTS_INVALID'); }
      try {
        const result = await handler({...args, changes:patches}, extra);
        const receipt = JSON.parse(result.content[0].text);
        trace(name, receipt, receipt.status === 'failed');
        if (receipt.failed?.outcome === 'unknown') canWrite = false;
        return result;
      } catch (error) {
        trace(name, null, true);
        if (error?.message === 'LIVE_WRITE_OUTCOME_UNKNOWN') canWrite = false;
        throw error;
      }
    });
  }}, rpc, {allow: (other, permission) => (permission === 'read' || permission === 'write' && canWrite) &&
    other.sessionId === target.sessionId && other.canvasId === target.canvasId && other.connectionId === target.connectionId});
  const transport = new StdioServerTransport();
  transport.onclose = () => { void rpc.close(); };
  await server.connect(transport);
} catch (error) {
  await rpc.close();
  throw error;
}

import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { listenShared } from './ipc.mjs';

const validId = id => typeof id === 'string' && id.length > 0 && id.length <= 256;
const fail = () => { throw new Error('IPC_CONFIG_INVALID'); };

// Grants are owner-supplied, bound to the authenticated IPC connection, and
// never supplied by an MCP request. The RPC still validates connectionId.
export function validateGrants(grants) {
  if (!Array.isArray(grants) || !grants.length || grants.length > 32) fail();
  for (const grant of grants) {
    if (!grant || typeof grant.token !== 'string' || Buffer.byteLength(grant.token) < 32 || !Array.isArray(grant.targets) || grant.targets.length > 128) fail();
    for (const target of grant.targets) {
      if (!target || !validId(target.sessionId) || !validId(target.canvasId) || !Array.isArray(target.permissions) || !target.permissions.length || target.permissions.some(p => !['read','write','revoke'].includes(p))) fail();
    }
  }
  if (new Set(grants.map(g => g.token)).size !== grants.length) fail();
  return grants.map(g => ({token:g.token,policy:{targets:structuredClone(g.targets)}}));
}

export function createWriteGate(fenced = false) {
  const authorized = new Set(), versions = new Map();
  const key = target => JSON.stringify([target.sessionId,target.canvasId]);
  return {
    allow: target => !fenced || authorized.has(key(target)),
    version: target => versions.get(key(target)) ?? 0,
    authorize: target => { const id=key(target); authorized.add(id); versions.set(id,(versions.get(id) ?? 0)+1); },
  };
}

export async function startSharedOwner({directory, grants, rpc, registerTools, writeGate}) {
  const policies = validateGrants(grants);
  if (!rpc || typeof registerTools !== 'function') fail();
  return listenShared({directory,grants:policies,createSession:async(transport, policy) => {
    const server = new McpServer({name:'@mostorm/axiom-mcp-live',version:'0.3.0'});
    const reads = new Map(), pendingReads = new Map(), inFlight = new Set();
    const key = target => JSON.stringify([target.sessionId,target.canvasId,target.connectionId]);
    const allow = (target, permission) => {
      try {
        if (!target || !validId(target.sessionId) || !validId(target.canvasId) || !validId(target.connectionId) || !['read','write','revoke'].includes(permission)) return false;
        if (!policy.targets.some(t => t.sessionId === target.sessionId && t.canvasId === target.canvasId && t.permissions.includes(permission))) return false;
        if (writeGate && !writeGate.allow(target)) return false;
        if (writeGate && permission === 'write') {
          const id=key(target), fresh=reads.get(id);
          reads.delete(id);
          return fresh === writeGate.version(target);
        }
        return true;
      } catch { return false; }
    };
    registerTools(server,rpc,{allow});
    const send = transport.send;
    transport.send = async message => {
      if (Object.hasOwn(message,'id') && !message.method) inFlight.delete(message.id);
      const pending=pendingReads.get(message.id);
      if (pending) {
        pendingReads.delete(message.id);
        if (message.result && !message.result.isError && pending.version === writeGate.version(pending.target)) reads.set(key(pending.target),pending.version);
      }
      return send(message);
    };
    await server.connect(transport);
    if (writeGate) {
      const receive=transport.onmessage;
      let invalid=false;
      transport.onmessage = message => {
        if (invalid) return;
        if (Object.hasOwn(message,'id') && message.method) {
          if ((typeof message.id !== 'string' && !Number.isSafeInteger(message.id)) || inFlight.has(message.id)) { invalid=true; void transport.close(); return; }
          inFlight.add(message.id);
        }
        if (message.method === 'tools/call' && message.params?.name === 'live_read' && message.params.arguments?.target && Object.hasOwn(message,'id')) {
          const target=message.params.arguments.target;
          if (validId(target.sessionId) && validId(target.canvasId) && validId(target.connectionId)) pendingReads.set(message.id,{target,version:writeGate.version(target)});
        }
        receive(message);
      };
    }
  }});
}

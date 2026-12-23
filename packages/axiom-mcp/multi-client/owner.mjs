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

export async function startSharedOwner({directory, grants, rpc, registerTools}) {
  const policies = validateGrants(grants);
  if (!rpc || typeof registerTools !== 'function') fail();
  return listenShared({directory,grants:policies,createSession:async(transport, policy) => {
    const server = new McpServer({name:'@mostorm/axiom-mcp-live',version:'0.3.0'});
    const allow = (target, permission) => {
      try {
        if (!target || !validId(target.sessionId) || !validId(target.canvasId) || !validId(target.connectionId) || !['read','write','revoke'].includes(permission)) return false;
        return policy.targets.some(t => t.sessionId === target.sessionId && t.canvasId === target.canvasId && t.permissions.includes(permission));
      } catch { return false; }
    };
    registerTools(server,rpc,{allow});
    await server.connect(transport);
  }});
}

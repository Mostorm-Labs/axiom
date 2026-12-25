// Candidate-specific adapter for A's LiveRpcServer API. The suite tests this
// server with a mock WebSocket Agent; it does not exercise MCP stdio or Web.
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const modulePath = process.env.AXIOM_P0_LIVE_RPC_MODULE;
if (!modulePath || !path.isAbsolute(modulePath)) throw Error('Set absolute AXIOM_P0_LIVE_RPC_MODULE to the isolated candidate live-rpc.js');
const {LiveRpcServer} = await import(pathToFileURL(modulePath).href);
const codes = {LIVE_ACCESS_DENIED:-32001, LIVE_TARGET_UNAVAILABLE:-32002, LIVE_CAPABILITY_UNSUPPORTED:-32003, LIVE_LIMIT_EXCEEDED:-32004, LIVE_TIMEOUT:-32005, LIVE_WRITE_OUTCOME_UNKNOWN:-32006};
function convert(error) {
  if (error?.message in codes) error.code = codes[error.message];
  return error;
}
export async function createHarness({token, origin}) {
  const server = new LiveRpcServer(token, new Set([origin]));
  const port = await server.listen(0);
  return {
    url: `ws://127.0.0.1:${port}/`,
    targets: () => server.targets(),
    call(target, method, args) {
      try { return server.call(target, method, args).catch(error => {throw convert(error);}); }
      catch (error) { throw convert(error); }
    },
    revoke(target) { try { return server.revoke(target); } catch (error) { throw convert(error); } },
    close: () => server.close(),
  };
}

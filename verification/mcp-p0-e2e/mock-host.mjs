// A subprocess exercising the existing public MCP registration with a fake SDK.
import {createRequire} from 'node:module';
const require = createRequire(new URL('../../packages/axiom-mcp/package.json', import.meta.url));
const {McpServer} = await import(require.resolve('@modelcontextprotocol/sdk/server/mcp.js'));
const {StdioServerTransport} = await import(require.resolve('@modelcontextprotocol/sdk/server/stdio.js'));
const {createLiveBridge, registerLiveTools} = await import('../../packages/axiom-mcp/dist/index.js');
let generation = 1, allowed = true;
const basis = () => ({owner: 'mock', generation: String(generation), stamp: '18446744073709551615'});
const runtime = {
  async exportSceneJson() { return {scene: {version: 1, objects: []}, basis: basis()}; },
  async importSceneJson(scene, options) { return change(options, scene.objects.length); },
  async applyScenePatch(changes, options) { return change(options, changes.length); },
  async exportImage() { return {mimeType: 'image/png', bytes: Uint8Array.from([137,80,78,71,13,10,26,10]), width: 1, height: 1, generation: String(generation)}; },
};
function change(options, count) {
  if (JSON.stringify(options.basis) !== JSON.stringify(basis())) throw Error('STALE');
  generation++;
  return {status: 'applied', basis: basis(), results: Array.from({length: count}, () => ({status: 'applied'}))};
}
const server = new McpServer({name: 'p0-mock', version: '1'});
registerLiveTools(server, createLiveBridge(runtime, () => allowed));
server.registerTool('test_revoke', {inputSchema: {}}, async () => { allowed = false; return {content: [{type: 'text', text: 'revoked'}]}; });
server.registerTool('test_block', {inputSchema: {}}, async () => new Promise(() => {}));
await server.connect(new StdioServerTransport());

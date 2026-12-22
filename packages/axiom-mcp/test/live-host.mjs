import {McpServer} from '@modelcontextprotocol/sdk/server/mcp.js';
import {StdioServerTransport} from '@modelcontextprotocol/sdk/server/stdio.js';
import {createLiveBridge,registerLiveTools} from '@mostorm/axiom-mcp';
let generation=1, allowed=true;
const basis=()=>({owner:'test',generation:String(generation)});
const runtime={
  async exportSceneJson(){return {scene:{version:1,objects:[]},basis:basis()};},
  async importSceneJson(scene,options){if(options.basis.generation!==String(generation))throw Error('STALE');generation++;return {status:'applied',basis:basis(),results:[]};},
  async applyScenePatch(changes,options){if(options.basis.generation!==String(generation))throw Error('STALE');generation++;return {status:'applied',basis:basis(),results:[]};}
};
const server=new McpServer({name:'test-host',version:'1'});
registerLiveTools(server,createLiveBridge(runtime,()=>allowed));
server.registerTool('revoke',{inputSchema:{}},async()=>{allowed=false;return {content:[{type:'text',text:'revoked'}]};});
await server.connect(new StdioServerTransport());

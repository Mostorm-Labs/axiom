import { z } from 'zod';
import type { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import type { createLiveBridge } from './live.js';

// The owning host chooses this exact bridge and must enforce its own identity
// and authorization policy. No Runtime discovery or remote listener is added.
export function registerLiveTools(server: McpServer, bridge: ReturnType<typeof createLiveBridge>) {
  const result = (value:any) => ({content:[{type:'text' as const,text:JSON.stringify(value)}]});
  server.registerTool('live_read',{description:'Read the explicitly granted live Runtime and its complete basis.',inputSchema:{}},async()=>result(await bridge.read()));
  server.registerTool('live_import',{description:'Import through the granted Runtime using a current basis; inspect every item and any failed outcome.',inputSchema:{scene:z.any(),basis:z.any()}},async({scene,basis})=>result(await bridge.import(scene,basis)));
  server.registerTool('live_patch',{description:'Patch explicit before and after values through the granted Runtime using its current basis; inspect partial results.',inputSchema:{changes:z.array(z.any()).max(4096),basis:z.any()}},async({changes,basis})=>result(await bridge.patch(changes,basis)));
  server.registerTool('live_screenshot',{description:'Export a PNG of the authorized Runtime; image generation does not acknowledge presentation or persistence.',inputSchema:{}},async()=>{
    const image=await bridge.screenshot();
    return {content:[{type:'image' as const,mimeType:image.mimeType,data:Buffer.from(image.bytes).toString('base64')},
      {type:'text' as const,text:JSON.stringify({width:image.width,height:image.height,generation:image.generation})}]};
  });
}

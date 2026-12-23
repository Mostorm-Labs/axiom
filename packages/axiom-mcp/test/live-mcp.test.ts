import {test} from 'node:test';
import assert from 'node:assert/strict';
import {fileURLToPath} from 'node:url';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StdioClientTransport} from '@modelcontextprotocol/sdk/client/stdio.js';

test('published entry registers live tools and enforces authorization',async()=>{
  const c=new Client({name:'client',version:'1'});
  await c.connect(new StdioClientTransport({command:process.execPath,args:[fileURLToPath(new URL('./live-host.mjs',import.meta.url))],stderr:'pipe'}));
  try {
    const read:any=await c.callTool({name:'live_read',arguments:{}});const current=JSON.parse(read.content[0].text);
    const changed:any=await c.callTool({name:'live_patch',arguments:{basis:current.basis,changes:[]}});assert.notEqual(changed.isError,true);
    const stale:any=await c.callTool({name:'live_patch',arguments:{basis:current.basis,changes:[]}});assert.equal(stale.isError,true);
    await c.callTool({name:'revoke',arguments:{}});const denied:any=await c.callTool({name:'live_read',arguments:{}});assert.equal(denied.isError,true);
  }finally{await c.close();}
});

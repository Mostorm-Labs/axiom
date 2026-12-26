// Discover the actual opt-in TypeScript Live stdio entry via the official client.
import assert from 'node:assert/strict';
import {readFile,realpath} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const [sdkArg,serverArg]=process.argv.slice(2);
if(!serverArg) throw Error('usage: node live_stdio_probe.mjs <MCP SDK root> <built server.js>');
const sdk=await realpath(sdkArg),server=await realpath(serverArg);
const {Client}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/index.js')));
const {StdioClientTransport,getDefaultEnvironment}=await import(pathToFileURL(path.join(sdk,'dist/esm/client/stdio.js')));
const generated=JSON.parse(await readFile(new URL('../../tools/command-contract/generated/mcp-tools.json',import.meta.url)));
const client=new Client({name:'axiom-contract-stdio-probe',version:'1'});
try {
 await client.connect(new StdioClientTransport({command:process.execPath,args:[server,'--live-port','0','--live-origin','http://127.0.0.1:4187'],env:{...getDefaultEnvironment(),AXIOM_LIVE_TOKEN:'w13-disposable-token-0123456789abcdef'},stderr:'pipe'}));
 const actual=(await client.listTools()).tools;
 const live=generated.filter(t=>t.domain==='live');
 assert.deepEqual(new Set(actual.map(x=>x.name)),new Set([...live.map(x=>x.name),'live_sessions','live_select']));
 for(const item of live) assert.equal(actual.find(x=>x.name===item.name)?.description,item.description,item.name);
 const args={target:{sessionId:'absent',canvasId:'absent',connectionId:'absent'},basis:{},groupId:'1'.repeat(32),batchId:'2'.repeat(32),transform:{objectIds:['3'.repeat(32)],matrix:[1,0,0,1,1,0]}};
 for(const name of ['live_intent_preview','live_intent_transform']) {
   const result=await client.callTool({name,arguments:args});
   assert(result.isError,JSON.stringify(result));assert.match(result.content[0].text,/LIVE_TARGET_UNAVAILABLE/);
 }
 console.log(JSON.stringify({entry:'opt-in TypeScript Live stdio',contractTools:live.length,extensions:2,descriptions:'match',calls:'both registered tools reject absent target before dispatch'}));
} finally {await client.close();}

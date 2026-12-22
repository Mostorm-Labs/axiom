// Real MCP client: all scene mutations and the final scene write go through stdio.
import {mkdir, readFile, writeFile} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import assert from 'node:assert/strict';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StdioClientTransport} from '@modelcontextprotocol/sdk/client/stdio.js';
const dir=path.resolve(process.argv[2]);
await mkdir(dir,{recursive:true});
const server=fileURLToPath(new URL('../dist/server.js',import.meta.url));
const connect=async(args)=>{const client=new Client({name:'axiom-mcp-flow-demo',version:'1'});await client.connect(new StdioClientTransport({command:process.execPath,args:['--experimental-strip-types',server,'--directory',dir,...args],stderr:'pipe'}));return client;};
const log=[];
const call=async(client,name,args={})=>{const r=await client.callTool({name,arguments:args});if(r.isError)throw Error(r.content[0].text);const value=JSON.parse(r.content[0].text);log.push({name,args,result:value});return value;};
const id=n=>n.toString(16).padStart(32,'0');
const base=(n,x,y)=>({id:id(n),transform:[1,0,0,1,x,y]});
const style=fill=>({fill,stroke:[0.20,0.28,0.39,1],fillEnabled:true,strokeEnabled:true,strokeWidth:2,opacity:1});
const shape=(n,x,y,w,h,kind,fill)=>({...base(n,x,y),kind:'shape',shape:kind,width:w,height:h,style:style(fill)});
const text=(n,x,y,width,content)=>({...base(n,x,y),kind:'text',width,content,fontId:'bd33d3f01e91dea357eb3d95bbcfd0f5'});
const link=(n,a,ap,b,bp)=>({...base(n,0,0),kind:'connector',start:{objectId:id(a),port:ap},end:{objectId:id(b),port:bp},routing:2,bend:0,startMarker:1,endMarker:2,style:{stroke:{color:[0.22,0.30,0.42,1],width:2},opacity:1}});
const objects=[
 shape(1,70,160,220,96,'rectangle',[0.88,0.93,1,1]),
 shape(2,410,138,210,140,'diamond',[1,0.95,0.80,1]),
 shape(3,760,160,220,96,'rectangle',[0.86,0.96,0.89,1]),
 shape(4,405,405,220,96,'rectangle',[1,0.89,0.88,1]),
 text(10,70,60,700,'LOGIN  /  AUTHENTICATION FLOW'),
 text(11,104,194,180,'Enter account and password'),
 text(12,447,199,160,'Valid credentials?'),
 text(13,803,194,160,'Enter application'),
 text(14,447,439,165,'Show error and retry'),
 link(20,1,2,2,4),link(21,2,2,3,4),link(22,2,3,4,1),link(23,4,4,1,3),
 text(30,670,174,65,'YES'),text(31,535,326,65,'NO'),text(32,150,376,100,'RETRY'),
];
const client=await connect(['--target','unused.axiom.json','--output','login.axiom.json']);
try {
 const initial=await call(client,'new_board');
 const result=await call(client,'patch_board',{revision:initial.revision,changes:objects.map(after=>({action:'add',after}))});
 assert.equal(result.results.length,objects.length);
 await call(client,'save_as',{revision:result.revision});
} finally {await client.close();}
const reopen=await connect(['--target','login.axiom.json']);
try {const read=await call(reopen,'open_board');assert.deepEqual(read.scene,{version:1,objects});}finally{await reopen.close();}
await writeFile(path.join(dir,'mcp-calls.json'),JSON.stringify(log,null,2)+'\n');
console.log(JSON.stringify({scene:path.join(dir,'login.axiom.json'),calls:path.join(dir,'mcp-calls.json'),objects:objects.length}));

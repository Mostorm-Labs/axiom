import {writeFile} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import assert from 'node:assert/strict';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StdioClientTransport} from '@modelcontextprotocol/sdk/client/stdio.js';
const dir=path.resolve(process.argv[2]),server=fileURLToPath(new URL('../dist/server.js',import.meta.url));
const connect=async(args)=>{const c=new Client({name:'axiom-mcp-adjust',version:'1'});await c.connect(new StdioClientTransport({command:process.execPath,args:['--experimental-strip-types',server,'--directory',dir,...args],stderr:'pipe'}));return c;};
const log=[];const call=async(c,name,args={})=>{const r=await c.callTool({name,arguments:args});if(r.isError)throw Error(r.content[0].text);const v=JSON.parse(r.content[0].text);log.push({name,args,result:v});return v;};
const c=await connect(['--target','login.axiom.json','--output','login-final.axiom.json']);
let expected;
try {const {scene,revision}=await call(c,'open_board');const before=scene.objects.find(o=>o.kind==='text'&&o.content==='RETRY');const after={...before,transform:[1,0,0,1,215,380]};const result=await call(c,'patch_board',{revision,changes:[{action:'update',before,after}]});await call(c,'save_as',{revision:result.revision});expected=scene.objects.map(o=>o.id===before.id?after:o);}finally{await c.close();}
const reopened=await connect(['--target','login-final.axiom.json']);try{const actual=await call(reopened,'open_board');assert.deepEqual(actual.scene.objects,expected);}finally{await reopened.close();}
await writeFile(path.join(dir,'mcp-adjust-calls.json'),JSON.stringify(log,null,2)+'\n');

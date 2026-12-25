#!/usr/bin/env node
import { McpServer } from '@modelcontextprotocol/sdk/server/mcp.js';
import { StdioServerTransport } from '@modelcontextprotocol/sdk/server/stdio.js';
import { z } from 'zod';
import { realpath, stat } from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { randomUUID, createHash } from 'node:crypto';
import { isDeepStrictEqual } from 'node:util';
import { fileURLToPath } from 'node:url';
import path from 'node:path';
import { validateSceneJson } from '@mostorm/axiom';
import { commandDescriptions } from './command-descriptions.js';

const args = process.argv.slice(2);
if (args[0] === '--live-port') {
  const { startLiveStdio } = await import('./live-stdio.js');
  await startLiveStdio(args);
} else {
const validName = (name: string) => /^[A-Za-z0-9_-]+\.axiom\.json$/.test(name);
if ((args.length !== 4 && args.length !== 6) || args[0] !== '--directory' || args[2] !== '--target' ||
    !path.isAbsolute(args[1]) || !validName(args[3]) || (args.length === 6 &&
    (args[4] !== '--output' || !validName(args[5]) || args[5] === args[3])))
  throw new Error('Usage: server --directory <absolute directory> --target <name.axiom.json> [--output <different-name.axiom.json>]');
const directory = await realpath(args[1]);
const identity = await stat(directory, { bigint:true });
if (!identity.isDirectory()) throw new Error('Directory required');
const helper = fileURLToPath(new URL('./files.py', import.meta.url));
async function fileOp(op: 'read'|'create', name: string, text?: string): Promise<any> {
  return await new Promise((resolve, reject) => {
    const child = spawn('python3', [helper], {stdio:['pipe','pipe','pipe']});
    const out: Buffer[] = [], err: Buffer[] = [];
    child.stdout.on('data', chunk => out.push(chunk));
    child.stderr.on('data', chunk => err.push(chunk));
    child.on('error', () => reject(new Error('FILE_OPERATION_FAILED')));
    child.on('close', code => {
      const reported = Buffer.concat(err).toString().trim();
      const allowed = new Set(['AUTHORIZED_DIRECTORY_CHANGED','INVALID_FILE','FILE_TOO_LARGE','INVALID_JSON','DUPLICATE_KEY','OUTPUT_EXISTS','FILE_READ_ERROR','FILE_WRITE_ERROR','FILE_WRITE_OUTCOME_UNKNOWN','FILE_OPERATION_FAILED']);
      if (code !== 0) return reject(new Error(allowed.has(reported) ? reported : (op === 'create' ? 'FILE_WRITE_OUTCOME_UNKNOWN' : 'FILE_OPERATION_FAILED')));
      try { resolve(JSON.parse(Buffer.concat(out).toString())); } catch { reject(new Error(op === 'create' ? 'FILE_WRITE_OUTCOME_UNKNOWN' : 'FILE_OPERATION_FAILED')); }
    });
    child.stdin.end(JSON.stringify({op,name,text,directory,dev:String(identity.dev),ino:String(identity.ino)}));
  });
}
async function readScene() {
  const {text} = await fileOp('read', args[3]);
  let scene: any;
  try { scene = JSON.parse(text); } catch { throw new Error('INVALID_JSON'); }
  validateSceneJson(scene);
  return {scene,version:createHash('sha256').update(text,'utf8').digest('hex')};
}
const textResult = (value: any) => ({content:[{type:'text' as const,text:JSON.stringify(value)}]});
let scene: any = null;
let revision = '';
let pending: Promise<unknown> = Promise.resolve();
const serial = <T>(fn:()=>Promise<T>):Promise<T | {isError:true; content:{type:'text'; text:string}[]}> => {
  const next = pending.then(fn); pending = next.catch(()=>{});
  return next.catch((error: unknown) => {
    const candidate = error && typeof error === 'object' && 'code' in error ? (error as {code:unknown}).code : error instanceof Error ? error.message : '';
    const code = typeof candidate === 'string' && /^[A-Z][A-Z0-9_]*$/.test(candidate) ? candidate : 'INTERNAL_ERROR';
    return {isError:true as const, content:[{type:'text' as const,text:code}]};
  });
};
const fresh = () => {revision=randomUUID();};
const requireRevision = (expected:string) => {
  if (!scene) throw new Error('NO_OPEN_BOARD');
  if (expected !== revision) throw new Error('STALE');
};
const server = new McpServer({name:'@mostorm/axiom-mcp',version:'0.7.0'});
server.registerTool('create_board',{description:commandDescriptions.create_board,inputSchema:{}},async()=>serial(async()=>{
  await fileOp('create',args[3],'{"version":1,"objects":[]}\n');
  return textResult({status:'saved'});
}));
server.registerTool('query_board',{description:commandDescriptions.query_board,inputSchema:{id:z.string().optional()}},async({id})=>serial(async()=>{
  const {scene:value}=await readScene();
  return textResult(id === undefined ? value : {...value,objects:value.objects.filter((o:any)=>o.id===id)});
}));
server.registerTool('new_board',{description:commandDescriptions.new_board,inputSchema:{}},async()=>serial(async()=>{
  scene={version:1,objects:[]};fresh();return textResult({scene,revision});
}));
server.registerTool('open_board',{description:commandDescriptions.open_board,inputSchema:{}},async()=>serial(async()=>{
  const loaded=await readScene();scene=loaded.scene;fresh();return textResult({scene,revision,sourceVersion:loaded.version});
}));
server.registerTool('check_source',{description:commandDescriptions.check_source,inputSchema:{sourceVersion:z.string().regex(/^[0-9a-f]{64}$/)}},async({sourceVersion})=>serial(async()=>{
  const current=await readScene();return textResult({matches:current.version===sourceVersion,sourceVersion:current.version});
}));
server.registerTool('query_draft',{description:commandDescriptions.query_draft,inputSchema:{id:z.string().optional()}},async({id})=>serial(async()=>{
  if(!scene)throw new Error('NO_OPEN_BOARD');
  return textResult({scene:id===undefined?scene:{...scene,objects:scene.objects.filter((o:any)=>o.id===id)},revision});
}));
server.registerTool('patch_board',{description:commandDescriptions.patch_board,inputSchema:{revision:z.string(),changes:z.array(z.any()).max(4096)}},async({revision:expected,changes})=>serial(async()=>{
  requireRevision(expected);
  const candidate=structuredClone(scene), results=[];
  for(const c of changes) {
    if(!c || !['add','update','remove'].includes(c.action))throw new Error('INVALID_PATCH');
    const before=c.before, after=c.after, object=c.action==='add'?after:before;
    if(!object || typeof object.id!=='string' || (c.action==='update' && (!after || after.id!==before.id)))throw new Error('INVALID_PATCH');
    const index=candidate.objects.findIndex((o:any)=>o.id===object.id);
    if(c.action==='add') {
      if(index>=0) {if(isDeepStrictEqual(candidate.objects[index],after)){results.push({id:object.id,status:'alreadyApplied'});continue;}throw new Error('CONFLICT');}
      candidate.objects.push(after);
    } else if(index<0) {
      if(c.action==='remove'){results.push({id:object.id,status:'alreadyAbsent'});continue;}throw new Error('CONFLICT');
    } else if(c.action==='update' && isDeepStrictEqual(candidate.objects[index],after)) {results.push({id:object.id,status:'alreadyApplied'});continue;}
    else {
      if(!isDeepStrictEqual(candidate.objects[index],before))throw new Error('CONFLICT');
      if(c.action==='remove')candidate.objects.splice(index,1);else candidate.objects[index]=after;
    }
    results.push({id:object.id,status:'applied'});
  }
  validateSceneJson(candidate);
  if(results.some(r=>r.status==='applied')){scene=candidate;fresh();}
  return textResult({revision,results});
}));
server.registerTool('save_as',{description:commandDescriptions.save_as,inputSchema:{revision:z.string()}},async({revision:expected})=>serial(async()=>{
  requireRevision(expected);if(!args[5])throw new Error('OUTPUT_NOT_AUTHORIZED');
  return textResult(await fileOp('create',args[5],JSON.stringify(scene,null,2)+'\n'));
}));
await server.connect(new StdioServerTransport());
}

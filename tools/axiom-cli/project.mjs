// Opt-in source-profile CLI host. This uses the same exclusive owner and
// filesystem adapter as the local Headless service; it owns no document state.
import {createHash} from 'node:crypto';
import {constants} from 'node:fs';
import {mkdtemp,open,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {decodeProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {authorizeProjectDirectory} from '../../sdk/native/node/project-files.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const fail=code=>{throw Error(code);};
const hash=bytes=>'sha256:'+createHash('sha256').update(bytes).digest('hex');
const LIMIT=32*1024*1024;
const id=x=>typeof x==='string' && /^[0-9a-f]{32}$/.test(x) && !/^0+$/.test(x);

function parse(argv) {
  const [action,...rest]=argv;
  if(!['inspect','add-shape','transform'].includes(action)) fail('USAGE');
  const values={},resources=[];
  for(let i=0;i<rest.length;i+=2) {
    const key=rest[i],value=rest[i+1];
    if(!['--directory','--input','--output','--library','--resource','--shape','--transform'].includes(key) || value===undefined || value==='') fail('USAGE');
    if(key==='--resource') {if(resources.length>=64)fail('USAGE');resources.push(value);}
    else {if(Object.hasOwn(values,key))fail('USAGE');values[key]=value;}
  }
  for(const key of ['--directory','--input','--library']) if(!values[key])fail('USAGE');
  if(action==='inspect' && (values['--output'] || values['--shape'] || values['--transform']))fail('USAGE');
  if(action==='add-shape' && (!values['--output'] || !values['--shape'] || values['--transform']))fail('USAGE');
  if(action==='transform' && (!values['--output'] || !values['--transform'] || values['--shape']))fail('USAGE');
  if(!path.isAbsolute(values['--directory']) || !path.isAbsolute(values['--library']) || resources.some(x=>!path.isAbsolute(x)))fail('USAGE');
  let input;
  try {input=JSON.parse(values[action==='add-shape'?'--shape':'--transform']??'null');}catch{fail('USAGE');}
  if(action==='add-shape' && (!input || typeof input!=='object' || Array.isArray(input) || !id(input.objectId) || Object.keys(input).some(k=>!['objectId','kind','bounds','style'].includes(k))))fail('USAGE');
  if(action==='transform' && (!input || typeof input!=='object' || Array.isArray(input) || Object.keys(input).some(k=>!['objectIds','matrix'].includes(k)) || !Array.isArray(input.objectIds) || !input.objectIds.length || input.objectIds.length>4096 || !input.objectIds.every(id) || new Set(input.objectIds).size!==input.objectIds.length || !Array.isArray(input.matrix) || input.matrix.length!==6 || !input.matrix.every(Number.isFinite)))fail('USAGE');
  return {action,values,resources,input};
}

async function resourceFile(name) {
  const file=await open(name,constants.O_RDONLY|constants.O_NOFOLLOW|constants.O_NONBLOCK);
  try {
    const before=await file.stat({bigint:true});
    if(!before.isFile() || before.size>BigInt(LIMIT))fail('RESOURCE_INVALID');
    const bytes=new Uint8Array(await file.readFile()),after=await file.stat({bigint:true});
    if(before.dev!==after.dev || before.ino!==after.ino || before.size!==after.size || before.mtimeNs!==after.mtimeNs || before.ctimeNs!==after.ctimeNs)fail('RESOURCE_CHANGED');
    return bytes;
  } finally {await file.close();}
}

async function main() {
  const {action,values,resources,input}=parse(process.argv.slice(2));
  const files=await authorizeProjectDirectory(values['--directory']);
  const source=await files.read(values['--input']), project=await decodeProjectBundle(source.bytes);
  const supplied=new Map();let total=0;
  for(const name of resources) {const data=await resourceFile(name);total+=data.length;if(total>LIMIT)fail('RESOURCE_TOO_LARGE');supplied.set(hash(data),data);}
  const directory=await mkdtemp(path.join(await realpath(tmpdir()),'axiom-project-cli-'));
  let host,owner,preserve=false,published=false;
  try {
    host=await createHeadlessHost({library:values['--library'],directory});
    owner=await createExclusiveOwner({host,documentId:project.manifest.documentId});
    await owner.openProject(source.bytes,entry=>supplied.get(entry.sha256));owner.authorize();
    const basis=await owner.controller.readSceneBasis(),index=await owner.controller.readSceneIndex();
    const catalog=await owner.controller.resources.list();
    if(action==='inspect') return {ok:true,sourceSha256:source.sha256,index,resources:catalog.entries.map(({resourceId,kind,sha256,byteLength})=>({resourceId,kind,sha256,byteLength}))};
    const result=action==='add-shape' ? await owner.controller.createShape({...input,generation:basis.generation}) : await owner.controller.transformObjects({...input,generation:basis.generation});
    const bytes=await owner.exportProject(), saved=await files.create(values['--output'],bytes);
    published=true;
    return {ok:true,result,sourceSha256:source.sha256,output:values['--output'],outputSha256:saved.sha256};
  } catch(error) {
    preserve=owner?.mode==='blocked' || ['PROJECT_PUBLISH_OUTCOME_UNKNOWN','NATIVE_OUTCOME_UNKNOWN'].includes(error?.message);
    if(preserve) error.recoveryDirectory=directory;
    throw error;
  } finally {
    try {if(owner) await owner.close();else if(host)await host.close();}
    catch(error) {preserve=true;const failure=Error(published?'PROJECT_PUBLISH_OUTCOME_UNKNOWN':'OWNER_CLOSE_FAILED');failure.recoveryDirectory=directory;throw failure;}
    if(!preserve)await rm(directory,{recursive:true,force:true});
  }
}

try {process.stdout.write(JSON.stringify(await main())+'\n');}
catch(error) {
  const code=typeof error?.message==='string'&&/^[A-Z][A-Z0-9_]{0,63}$/.test(error.message)?error.message:'PROJECT_FAILED';
  process.stderr.write(JSON.stringify({ok:false,code,...(error.recoveryDirectory?{recoveryDirectory:error.recoveryDirectory}:{})})+'\n');process.exitCode=1;
}

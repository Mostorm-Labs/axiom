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
  if(!['inspect','add-shape','transform','managed-import','managed-inspect','managed-add-shape','managed-transform'].includes(action)) fail('USAGE');
  const managed=action.startsWith('managed-'), importing=action==='managed-import', inspect=action==='inspect'||action==='managed-inspect';
  const add=action==='add-shape'||action==='managed-add-shape', transform=action==='transform'||action==='managed-transform';
  const values={},resources=[];
  for(let i=0;i<rest.length;i+=2) {
    const key=rest[i],value=rest[i+1];
    if(!['--directory','--input','--output','--library','--resource','--shape','--transform','--store','--document','--expected'].includes(key) || value===undefined || value==='') fail('USAGE');
    if(key==='--resource') {if(resources.length>=64)fail('USAGE');resources.push(value);}
    else {if(Object.hasOwn(values,key))fail('USAGE');values[key]=value;}
  }
  const allowed=managed ? (importing ? ['--directory','--input','--library','--store'] : ['--library','--store','--document',...(inspect?[]:['--expected',add?'--shape':'--transform'])]) : ['--directory','--input','--library',...(inspect?[]:['--output',add?'--shape':'--transform'])];
  if(Object.keys(values).some(key=>!allowed.includes(key)) || allowed.some(key=>!values[key]))fail('USAGE');
  if(!importing && managed && resources.length)fail('USAGE');
  if(!path.isAbsolute(values['--library']) || (values['--directory'] && !path.isAbsolute(values['--directory'])) || (managed && !path.isAbsolute(values['--store'])) || resources.some(x=>!path.isAbsolute(x)))fail('USAGE');
  if(managed && !importing && !id(values['--document']))fail('USAGE');
  let input;
  try {input=JSON.parse(values[add?'--shape':'--transform']??'null');}catch{fail('USAGE');}
  if(add && (!input || typeof input!=='object' || Array.isArray(input) || !id(input.objectId) || Object.keys(input).some(k=>!['objectId','kind','bounds','style'].includes(k))))fail('USAGE');
  if(transform && (!input || typeof input!=='object' || Array.isArray(input) || Object.keys(input).some(k=>!['objectIds','matrix'].includes(k)) || !Array.isArray(input.objectIds) || !input.objectIds.length || input.objectIds.length>4096 || !input.objectIds.every(id) || new Set(input.objectIds).size!==input.objectIds.length || !Array.isArray(input.matrix) || input.matrix.length!==6 || !input.matrix.every(Number.isFinite)))fail('USAGE');
  let expected;
  if(values['--expected']) {try {expected=JSON.parse(values['--expected']);}catch{fail('USAGE');}if(!expected || typeof expected!=='object' || Array.isArray(expected) || Object.keys(expected).sort().join(',')!=='documentId,managedId,sha256,version' || !id(expected.documentId) || !id(expected.managedId) || typeof expected.version!=='string' || !/^[1-9][0-9]{0,19}$/.test(expected.version) || !/^sha256:[0-9a-f]{64}$/.test(expected.sha256))fail('USAGE');}
  return {action,values,resources,input,managed,importing,inspect,add,expected};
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

async function indexSummary(controller) {
  try {return {index:await controller.readSceneIndex()};}
  catch(error) {
    if(error?.code!=='UNSUPPORTED')throw error;
    const query=await controller.queryObjects();
    return {index:null,indexStatus:'unsupported',visibleIndex:{generation:query.generation,objects:query.objects.map(({objectId,kind})=>({objectId,kind}))}};
  }
}

async function main() {
  const args=parse(process.argv.slice(2));
  if(args.managed)return managedMain(args);
  const {action,values,resources,input}=args;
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
    const basis=await owner.controller.readSceneBasis();
    const catalog=await owner.controller.resources.list();
    if(action==='inspect') return {ok:true,sourceSha256:source.sha256,...await indexSummary(owner.controller),resources:catalog.entries.map(({resourceId,kind,sha256,byteLength})=>({resourceId,kind,sha256,byteLength}))};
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

const publicStamp=({managedId,documentId,version,sha256})=>({managedId,documentId,version,sha256});
async function managedMain({values,resources,input,importing,inspect,add,expected}) {
  let source,project,supplied;
  if(importing) {
    const files=await authorizeProjectDirectory(values['--directory']);
    source=await files.read(values['--input']);project=await decodeProjectBundle(source.bytes);
    supplied=new Map();let total=0;
    for(const name of resources) {const data=await resourceFile(name);total+=data.length;if(total>LIMIT)fail('RESOURCE_TOO_LARGE');supplied.set(hash(data),data);}
  }
  let host,owner;
  try {
    host=await createHeadlessHost({library:values['--library'],directory:values['--store']});
    owner=await createExclusiveOwner({host,documentId:importing?project.manifest.documentId:values['--document']});
    if(importing) {await owner.openProject(source.bytes,entry=>supplied.get(entry.sha256));owner.authorize();return {ok:true,managed:publicStamp(await owner.importManaged()),sourceSha256:source.sha256};}
    if(owner.mode==='blocked')fail('RECOVERY_REQUIRED');
    await owner.resume();owner.authorize();const lease=owner.managedLease(),managed=publicStamp(lease);
    if(inspect) {await owner.readManaged(lease);return {ok:true,managed,...await indexSummary(owner.controller),resources:(await owner.controller.resources.list()).entries.map(({resourceId,kind,sha256,byteLength})=>({resourceId,kind,sha256,byteLength}))};}
    if(JSON.stringify(expected)!==JSON.stringify(managed)) {
      if(!expected || Object.keys(managed).some(key=>expected[key]!==managed[key]))fail('MANAGED_VERSION_CONFLICT');
    }
    const basis=await owner.controller.readSceneBasis();
    const result=add ? await owner.controller.createShape({...input,generation:basis.generation}) : await owner.controller.transformObjects({...input,generation:basis.generation});
    return {ok:true,result,managed:publicStamp(await owner.saveManaged(lease))};
  } catch(error) {
    if(owner?.mode==='blocked' || error?.message==='MANAGED_OUTCOME_UNKNOWN')error.recoveryDirectory=values['--store'];
    throw error;
  } finally {if(owner)await owner.close();else if(host)await host.close();}
}

try {process.stdout.write(JSON.stringify(await main())+'\n');}
catch(error) {
  const code=typeof error?.message==='string'&&/^[A-Z][A-Z0-9_]{0,63}$/.test(error.message)?error.message:'PROJECT_FAILED';
  process.stderr.write(JSON.stringify({ok:false,code,...(error.recoveryDirectory?{recoveryDirectory:error.recoveryDirectory}:{})})+'\n');process.exitCode=1;
}

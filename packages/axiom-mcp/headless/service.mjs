// Explicit local source-profile example. Administration uses the trusted
// stdin/stdout pipe; a managed lease returned there is a bearer secret. Gateway
// credentials are supplied on stdin and are never passed on argv or echoed.
import {createInterface} from 'node:readline';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createHeadlessHost} from '../../../sdk/native/node/controller.mjs';
import {createExclusiveOwner} from './owner.mjs';
import {createHeadlessGatewayAgent} from './agent.mjs';
import {authorizeProjectDirectory} from '../../../sdk/native/node/project-files.mjs';

let host, owner, gateway, agent, config, projectDirectory, finished=false;
const decodeProjectBytes=value=>{
  if(typeof value!=='string' || value.length>44*1024*1024 || value.length%4!==0) throw Error('INVALID_REQUEST');
  const bytes=Buffer.from(value,'base64');
  if(bytes.toString('base64')!==value) throw Error('INVALID_REQUEST');
  return new Uint8Array(bytes);
};
const reply=(id,result,error)=>process.stdout.write(JSON.stringify(error?{id,error}:{id,result})+'\n');
const stopAgent=()=>{agent?.stop();agent=undefined;};
async function cleanup() {
  if(finished)return;finished=true;stopAgent();
  if(gateway)await gateway.close().catch(()=>{});
  if(owner)await owner.close().catch(()=>{});else if(host)await host.close().catch(()=>{});
}
async function startAgent(explicit=false) {
  if(explicit) await owner.grant(); else owner.authorize();
  agent=createHeadlessGatewayAgent({owner,origin:config.origin,sessionId:config.board.sessionId,canvasId:config.board.canvasId});
  agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:config.browserToken});
}
async function command(message) {
  if(message.action==='start'&&!host) {
    config=message.config;
    if(!config || typeof config!=='object')throw Error('INVALID_CONFIG');
    if(config.projectDirectory!==undefined) projectDirectory=await authorizeProjectDirectory(config.projectDirectory);
    host=await createHeadlessHost({library:config.library,directory:config.directory,onFailure:()=>{owner?.revoke();stopAgent();}});
    owner=await createExclusiveOwner({host,documentId:config.documentId});
    if(owner.mode==='blocked')throw Error('RECOVERY_REQUIRED');
    gateway=await startLoopbackGateway({origin:config.origin,browsers:[{...config.board,token:config.browserToken,peerId:config.peerId}],clients:config.clients});
    if(owner.mode==='stored') {await owner.resume();if(config.autoAuthorize===true && !owner.revoked) await startAgent();}
    return {port:gateway.port,mode:owner.mode,nextRevision:owner.nextRevision};
  }
  if(!owner||!gateway)throw Error('NOT_STARTED');
  if(message.action==='openProject' || message.action==='openProjectFile') {
    if(!Array.isArray(message.resources) || message.resources.length>4096) throw Error('INVALID_REQUEST');
    const resources=new Map();let total=0;
    for(const item of message.resources) {
      if(!item || !/^sha256:[0-9a-f]{64}$/.test(item.sha256) || typeof item.bytes!=='string' || resources.has(item.sha256)) throw Error('INVALID_REQUEST');
      const bytes=decodeProjectBytes(item.bytes);total+=bytes.length;if(total>32*1024*1024)throw Error('REQUEST_TOO_LARGE');
      resources.set(item.sha256,bytes);
    }
    let source;
    if(message.action==='openProjectFile') {
      if(!projectDirectory)throw Error('PROJECT_DIRECTORY_UNAVAILABLE');
      source=await projectDirectory.read(message.name);
    } else source={bytes:decodeProjectBytes(message.project)};
    await owner.openProject(source.bytes,entry=>resources.get(entry.sha256));
    if(message.authorize===true)await startAgent(true);
    return {mode:owner.mode,...(source.sha256?{sourceSha256:source.sha256}:{})};
  }
  if(message.action==='exportProject') return {project:Buffer.from(await owner.exportProject()).toString('base64')};
  // These actions are available only to the trusted stdin administrator. The
  // lease is a bearer capability and is never sent to the Gateway clients.
  if(message.action==='importManaged') return {managed:await owner.importManaged()};
  if(message.action==='managedLease') return {managed:owner.managedLease()};
  if(message.action==='readManaged') return {project:Buffer.from(await owner.readManaged(message.managed)).toString('base64')};
  if(message.action==='saveManaged') return {managed:await owner.saveManaged(message.managed)};
  if(message.action==='saveProjectAs') {
    if(!projectDirectory)throw Error('PROJECT_DIRECTORY_UNAVAILABLE');
    const bytes=await owner.exportProject(), result=await projectDirectory.create(message.name,bytes);
    return {status:'saved',sha256:result.sha256};
  }
  if(message.action==='beginBrowser') {await owner.beginBrowser();return {nextRevision:owner.nextRevision};}
  if(message.action==='takeFromBrowser') {
    await owner.takeFromBrowser(async revision=>{if(message.checkpoint?.restore?.documentRevision!==revision)throw Error('CHECKPOINT_INVALID');return message.checkpoint;});
    if(message.authorize===true)await startAgent(true);return {mode:owner.mode};
  }
  if(message.action==='authorize') {if(agent)throw Error('ALREADY_STARTED');await startAgent(true);return {mode:owner.mode};}
  if(message.action==='revoke') {stopAgent();await owner.revokeDurably();return {mode:owner.mode};}
  if(message.action==='giveToBrowser') {const checkpoint=await owner.giveToBrowser(stopAgent);return {checkpoint,nextRevision:owner.nextRevision};}
  if(message.action==='status') return {mode:owner.mode,authorized:owner.authorized,agent:agent?.state??'stopped',target:agent?.target??null};
  if(message.action==='stop') {await cleanup();return {};}
  throw Error('INVALID_ACTION');
}
let tail=Promise.resolve();
const lines=createInterface({input:process.stdin,crlfDelay:Infinity});
lines.on('line',line=>{
  tail=tail.then(async()=>{
    let message;
    try {
      if(line.length>64*1024*1024)throw Error('REQUEST_TOO_LARGE');
      message=JSON.parse(line);if(!message||!Number.isSafeInteger(message.id))throw Error('INVALID_REQUEST');
      const value=await command(message);reply(message.id,value);
      if(message.action==='stop')lines.close();
    } catch(error) {
      const code=['RECOVERY_REQUIRED','INVALID_CONFIG','INVALID_REQUEST','REQUEST_TOO_LARGE','NOT_STARTED','ALREADY_STARTED','CHECKPOINT_INVALID','OWNER_UNAVAILABLE','OWNER_BUSY',
        'PROJECT_INVALID','PROJECT_VERSION_UNSUPPORTED','PROJECT_SNAPSHOT_REJECTED','PROJECT_RESOURCE_CORRUPT','PROJECT_RESOURCE_MISSING','PROJECT_RESOURCE_MISMATCH',
        'PROJECT_TOO_LARGE','PROJECT_CHANGED','PROJECT_DIRECTORY_UNAVAILABLE','PROJECT_DIRECTORY_INVALID','PROJECT_DIRECTORY_CHANGED',
        'PROJECT_NAME_INVALID','PROJECT_FILE_INVALID','PROJECT_FILE_CHANGED','PROJECT_FILE_EXISTS','PROJECT_FILE_IO_FAILED','PROJECT_PUBLISH_OUTCOME_UNKNOWN',
        'CHECKPOINT_DOCUMENT_MISMATCH','REVISION_EXHAUSTED','MANAGED_NOT_IMPORTED','MANAGED_ALREADY_IMPORTED','MANAGED_ALREADY_EXISTS',
        'MANAGED_LEASE_STALE','MANAGED_VERSION_CONFLICT','MANAGED_SOURCE_CHANGED','MANAGED_FILE_MISSING','MANAGED_FILE_INVALID',
        'MANAGED_OUTCOME_UNKNOWN'].includes(error?.message)?error.message:'HOST_FAILED';
      reply(message?.id??null,undefined,code);
      if(!owner||!gateway){await cleanup();lines.close();process.exitCode=1;}
    }
  }).catch(async()=>{await cleanup();lines.close();process.exitCode=1;});
});
lines.on('close',()=>{void tail.then(cleanup);});

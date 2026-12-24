// Explicit local source-profile example. Trusted administration arrives only
// on stdin; credentials are never passed on argv or written to stdout.
import {createInterface} from 'node:readline';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createHeadlessHost} from '../../../sdk/native/node/controller.mjs';
import {createExclusiveOwner} from './owner.mjs';
import {createHeadlessGatewayAgent} from './agent.mjs';

let host, owner, gateway, agent, config, finished=false;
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
    host=await createHeadlessHost({library:config.library,directory:config.directory,onFailure:()=>{owner?.revoke();stopAgent();}});
    owner=await createExclusiveOwner({host,documentId:config.documentId});
    if(owner.mode==='blocked')throw Error('RECOVERY_REQUIRED');
    gateway=await startLoopbackGateway({origin:config.origin,browsers:[{...config.board,token:config.browserToken,peerId:config.peerId}],clients:config.clients});
    if(owner.mode==='stored') {await owner.resume();if(config.autoAuthorize===true && !owner.revoked) await startAgent();}
    return {port:gateway.port,mode:owner.mode,nextRevision:owner.nextRevision};
  }
  if(!owner||!gateway)throw Error('NOT_STARTED');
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
      const code=['RECOVERY_REQUIRED','INVALID_CONFIG','INVALID_REQUEST','REQUEST_TOO_LARGE','NOT_STARTED','ALREADY_STARTED','CHECKPOINT_INVALID','OWNER_UNAVAILABLE'].includes(error?.message)?error.message:'HOST_FAILED';
      reply(message?.id??null,undefined,code);
      if(!owner||!gateway){await cleanup();lines.close();process.exitCode=1;}
    }
  }).catch(async()=>{await cleanup();lines.close();process.exitCode=1;});
});
lines.on('close',()=>{void tail.then(cleanup);});

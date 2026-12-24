import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes} from 'node:crypto';
import {mkdtemp,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createHeadlessGatewayAgent} from '../headless/agent.mjs';
import {createExclusiveOwner} from '../headless/owner.mjs';
import {createHeadlessHost,createHeadlessController} from '../../../sdk/native/node/controller.mjs';
import {captureCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';

const sdk=process.env.AXIOM_W5_NATIVE_SDK;
const library=sdk && path.join(sdk,'lib/axiom.framework/axiom');
const documentId='1234567890abcdef1234567890abcdef', options={documentId,permission:'localSingleUser'};
const board={sessionId:'w5-session',canvasId:'w5-board',permissions:['read','write']};
const origin='http://127.0.0.1:43081';
const token=()=>randomBytes(32).toString('hex');
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const result=r=>{if(r.isError) throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};
const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};

test('real MCP gateway uses headless Runtime after exclusive handoff and restart', {skip:!sdk && 'set AXIOM_W5_NATIVE_SDK',timeout:30000}, async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-mcp-')));
  const browserToken=token(),clientToken=token(),peerToken=token(),readToken=token();
  const config={origin,browsers:[{...board,token:browserToken,peerId:'device-a'}],clients:[
    {token:clientToken,targets:[board]},{token:peerToken,targets:[board]},
    {token:readToken,targets:[{...board,permissions:['read']}]}]};
  let host,owner,browser,gateway,agent,client,peer,readonly,hold=false,release,committed=false,writes=0;
  const connect=async credential=>{const c=new Client({name:'w5-test',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${credential}`}}}));return c;};
  const call=(c,name,args={})=>c.callTool({name,arguments:args});
  const start=async()=>{
    gateway=await startLoopbackGateway(config);owner.authorize();
    const wrapped={get authorized(){return owner.authorized;},revoke:()=>owner.revoke(),controller:{...owner.controller,
      async applyScenePatch(...args){writes++;const value=await owner.controller.applyScenePatch(...args);if(hold){hold=false;committed=true;await new Promise(resolve=>release=resolve);}return value;}}};
    agent=createHeadlessGatewayAgent({owner:wrapped,origin,sessionId:board.sessionId,canvasId:board.canvasId});
    agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken});
    for(let n=0;n<200&&agent.state!=='connected';n++) await delay(25);
    assert.equal(agent.state,'connected');client=await connect(clientToken);peer=await connect(peerToken);readonly=await connect(readToken);
    return result(await call(client,'live_targets'))[0];
  };
  const stop=async()=>{agent?.stop();await client?.close();await peer?.close();await readonly?.close();await gateway?.close();agent=client=peer=readonly=gateway=undefined;};
  try {
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.beginBrowser();
    browser=await createHeadlessController({library,options});
    await owner.takeFromBrowser(async revision=>{const saved=await captureCheckpoint(browser,documentId,revision);await browser.close();browser=undefined;return saved;});
    let target=await start();
    let read=result(await call(client,'live_read',{target}));
    assert((await call(peer,'live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}})).isError);
    const ro=result(await call(readonly,'live_read',{target}));
    assert((await call(readonly,'live_import',{target,basis:ro.basis,scene:{version:1,objects:[shape]}})).isError);
    assert.equal(result(await call(client,'live_import',{target,basis:read.basis,scene:{version:1,objects:[shape]}})).status,'applied');
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects.length,1);
    const screenshot=await call(client,'live_screenshot',{target});assert.equal(screenshot.content[0].mimeType,'image/png');
    const competing=result(await call(peer,'live_read',{target}));
    const moved={...read.scene.objects[0],transform:[1,0,0,1,50,30]};
    assert.equal(result(await call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:moved}]})).status,'applied');
    const conflict=await call(peer,'live_patch',{target,basis:competing.basis,changes:[]});assert(conflict.isError);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],50);
    hold=true;committed=false;const priorWrites=writes;
    const later={...read.scene.objects[0],transform:[1,0,0,1,80,30]};
    const interrupted=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:later}]});
    for(let n=0;n<200&&!committed;n++)await delay(25);assert(committed);
    const oldConnection=target;gateway.disconnectBrowser(browserToken);
    const unknown=await interrupted;assert(unknown.isError);assert.match(unknown.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);release();
    for(let n=0;n<200;n++){if(agent.target && agent.target.connectionId!==oldConnection.connectionId){target=agent.target;break;}await delay(25);}
    assert.notEqual(target.connectionId,oldConnection.connectionId);assert.equal(writes,priorWrites+1);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].transform[4],80);
    hold=true;committed=false;const beforeRevoke=writes;
    const final={...read.scene.objects[0],transform:[1,0,0,1,90,30]};
    const revokedWrite=call(client,'live_patch',{target,basis:read.basis,changes:[{action:'update',before:read.scene.objects[0],after:final}]});
    for(let n=0;n<200&&!committed;n++)await delay(25);assert(committed);
    owner.revoke();gateway.revokeBrowser(browserToken);
    const revoked=await revokedWrite;assert(revoked.isError);assert.match(revoked.content[0].text,/LIVE_WRITE_OUTCOME_UNKNOWN/);release();
    await delay(200);assert.equal(writes,beforeRevoke+1);assert((await call(client,'live_read',{target})).isError);
    const old=target;await stop();await owner.close();owner=undefined;host=undefined;
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.resume();
    target=await start();assert.notEqual(target.connectionId,old.connectionId);
    assert((await call(client,'live_read',{target:old})).isError);
    read=result(await call(client,'live_read',{target}));assert.equal(read.scene.objects[0].id,shape.id);assert.equal(read.scene.objects[0].transform[4],90);
    await gateway.revokeClient(clientToken);await assert.rejects(()=>call(client,'live_targets'));client=undefined;
  } finally {
    await stop();if(browser) await browser.close();if(owner) await owner.close();else if(host) await host.close();
    await rm(directory,{recursive:true,force:true});
  }
});

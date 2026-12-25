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

const sdk=process.env.AXIOM_W15_NATIVE_SDK,token=()=>randomBytes(32).toString('hex');
const value=r=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};
const delay=ms=>new Promise(r=>setTimeout(r,ms));
test('real native owner and MCP query and transform a nested identity', {skip:!sdk&&'set AXIOM_W15_NATIVE_SDK',timeout:30000},async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w15-native-'))),library=path.join(sdk,'lib/axiom.framework/axiom');
  const documentId='1234567890abcdef1234567890abcdef',board={sessionId:'s',canvasId:'c',permissions:['read','write']};
  const browserToken=token(),clientToken=token(),origin='http://127.0.0.1:43157';let host,owner,controller,gateway,agent,client;
  try {
    controller=await createHeadlessController({library,options:{documentId,permission:'localSingleUser'}});
    const a=await controller.createShape({kind:'rectangle',bounds:{x:10,y:20,width:30,height:40}});
    const b=await controller.createShape({kind:'ellipse',bounds:{x:80,y:20,width:30,height:40}});
    const keep=await controller.createShape({kind:'rectangle',bounds:{x:160,y:20,width:30,height:40}});
    const group=await controller.groupObjects({objectIds:[a.objectId,b.objectId],generation:(await controller.readState()).generation});
    host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});await owner.beginBrowser();
    await owner.takeFromBrowser(async revision=>{const checkpoint=await captureCheckpoint(controller,documentId,revision);await controller.close();controller=undefined;return checkpoint;});owner.authorize();
    gateway=await startLoopbackGateway({origin,browsers:[{...board,token:browserToken,peerId:'w15'}],clients:[{token:clientToken,targets:[board]}]});
    agent=createHeadlessGatewayAgent({owner,origin,sessionId:'s',canvasId:'c'});agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browserToken});
    for(let i=0;i<200&&agent.state!=='connected';i++)await delay(25);assert.equal(agent.state,'connected');
    client=new Client({name:'w15-native',version:'1'});await client.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clientToken}`}}}));
    const call=(name,args={})=>client.callTool({name,arguments:args}),target=value(await call('live_targets'))[0];
    const before=value(await call('live_objects',{target,filter:{parentId:group.objectId,kind:'shape'}}));
    assert.deepEqual(new Set(before.objects.map(o=>o.objectId)),new Set([a.objectId,b.objectId]));
    const all=value(await call('live_objects',{target}));assert.equal(all.objects.length,4);
    assert.deepEqual(value(await call('live_objects',{target,filter:{objectId:keep.objectId}})).objects,[all.objects.find(o=>o.objectId===keep.objectId)]);
    const basis=value(await call('live_project_basis',{target})).basis;
    const changed=value(await call('live_project_transform',{target,basis,transform:{objectIds:[a.objectId],matrix:[1,0,0,1,5,0]}}));assert.equal(changed.changed,true);
    assert((await call('live_project_transform',{target,basis,transform:{objectIds:[a.objectId],matrix:[1,0,0,1,5,0]}})).isError);
    const after=value(await call('live_objects',{target}));
    assert.equal(after.objects.find(o=>o.objectId===a.objectId).transform[4],all.objects.find(o=>o.objectId===a.objectId).transform[4]+5);
    assert.deepEqual(after.objects.filter(o=>o.objectId!==a.objectId),all.objects.filter(o=>o.objectId!==a.objectId));
  } finally {agent?.stop();await client?.close();await gateway?.close();if(controller)await controller.close();if(owner)await owner.close();else if(host)await host.close();await rm(directory,{recursive:true,force:true});}
});

import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes} from 'node:crypto';
import {mkdir,mkdtemp,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import WebSocket from 'ws';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createHeadlessHost,createHeadlessController} from '../../../sdk/native/node/controller.mjs';
import {captureCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';
import {createExclusiveOwner} from '../headless/owner.mjs';
import {createLiveAgent} from '../../axiom-live/index.mjs';
import {createWebCommandClient} from '../../../sdk/web/axiom.mjs';

const sdk=process.env.AXIOM_W5_NATIVE_SDK, library=sdk&&path.join(sdk,'lib/axiom.framework/axiom');
const origin='http://127.0.0.1:43082',token=()=>randomBytes(32).toString('hex');
const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const value=r=>{if(r.isError)throw Error(r.content?.[0]?.text);return JSON.parse(r.content[0].text);};

test('two real Headless documents retain per-session grants and revoke independently', {skip:!sdk&&'set AXIOM_W5_NATIVE_SDK',timeout:30000},async()=>{
  const root=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w5-multi-')));
  const boards=[{sessionId:'s-a',canvasId:'c-a',permissions:['read','write']},{sessionId:'s-b',canvasId:'c-b',permissions:['read','write']}];
  const docs=['11111111111111111111111111111111','22222222222222222222222222222222'];
  const browsers=[token(),token()],clients=[token(),token()],hosts=[],owners=[],agents=[],connections=[];let gateway;
  try {
    for(let i=0;i<2;i++){
      const directory=path.join(root,String(i));await mkdir(directory,{mode:0o700});
      const host=await createHeadlessHost({library,directory});hosts.push(host);
      const owner=await createExclusiveOwner({host,documentId:docs[i]});owners.push(owner);await owner.beginBrowser();
      const browser=await createHeadlessController({library,options:{documentId:docs[i],permission:'localSingleUser'}});
      await owner.takeFromBrowser(async revision=>{const checkpoint=await captureCheckpoint(browser,docs[i],revision);await browser.close();return checkpoint;});owner.authorize();
    }
    gateway=await startLoopbackGateway({origin,browsers:boards.map((b,i)=>({...b,token:browsers[i],peerId:'device-'+i})),clients:boards.map((b,i)=>({token:clients[i],targets:[b]}))});
    class OriginSocket extends WebSocket {constructor(url){super(url,{origin});}}
    for(let i=0;i<2;i++){
      const agent=createLiveAgent({controller:owners[i].controller,sessionId:boards[i].sessionId,canvasId:boards[i].canvasId,
        sessionName:'same',canvasName:'same',WebSocket:OriginSocket,commands:createWebCommandClient(),authorize:()=>owners[i].authorized});agents.push(agent);
      agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browsers[i],gateway:true});
      const c=new Client({name:'w5-isolation',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clients[i]}`}}}));connections.push(c);
    }
    for(let n=0;n<200&&!agents.every(a=>a.state==='connected');n++)await delay(25);
    assert(agents.every(a=>a.state==='connected'));
    const call=(i,name,args={})=>connections[i].callTool({name,arguments:args});
    const a=value(await call(0,'live_targets')),b=value(await call(1,'live_targets'));
    assert.equal(a.length,1);assert.equal(b.length,1);assert.equal(a[0].sessionId,boards[0].sessionId);assert.equal(b[0].sessionId,boards[1].sessionId);
    for(let i=0;i<2;i++) {const sessions=value(await call(i,'live_sessions'));assert.equal(sessions.length,1);assert.equal(sessions[0].canvases[0].sessionName,'same');assert.equal(sessions[0].canvases[0].canvasName,'same');}
    assert((await call(0,'live_read',{target:b[0]})).isError);assert((await call(1,'live_read',{target:a[0]})).isError);
    const readA=value(await call(0,'live_read',{target:a[0]})),readB=value(await call(1,'live_read',{target:b[0]}));
    const watch=value(await call(0,'live_selection_subscribe',{target:a[0]}));
    assert.equal(watch.type,'snapshot');assert.deepEqual(watch.state.roots,[]);
    assert((await call(1,'live_selection_poll',{subscription:watch.subscription})).isError);
    assert((await call(1,'live_patch',{target:b[0],basis:readA.basis,changes:[]})).isError);
    assert.equal(readB.basis.documentId,docs[1]);
    const shape={id:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
      style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
    assert.equal(value(await call(0,'live_import',{target:a[0],basis:readA.basis,scene:{version:1,objects:[shape]}})).status,'applied');
    assert((await call(0,'live_import',{target:a[0],basis:readA.basis,scene:{version:1,objects:[shape]}})).isError);
    assert.equal(value(await call(0,'live_read',{target:a[0]})).scene.objects[0].id,shape.id);
    const objects=value(await call(0,'live_objects',{target:a[0],filter:{objectId:shape.id,kind:'shape'}}));
    assert.equal(objects.basis.documentId,docs[0]);assert.equal(objects.objects.length,1);assert.equal(objects.objects[0].parentId,null);
    assert.equal(value(await call(0,'live_selection_poll',{subscription:watch.subscription})).type,'unchanged');
    assert.deepEqual(value(await call(1,'live_read',{target:b[0]})).scene.objects,[]);
    // A new W12 grant must not revive a token even if the Agent socket was not stopped.
    owners[0].revoke();owners[0].authorize();
    assert((await call(0,'live_selection_poll',{subscription:watch.subscription})).isError);
    const regrantedWatch=value(await call(0,'live_selection_subscribe',{target:a[0]}));
    assert.equal(regrantedWatch.type,'snapshot');assert.deepEqual(regrantedWatch.state.roots,[]);
    owners[0].revoke();agents[0].stop();assert((await call(0,'live_read',{target:a[0]})).isError);
    assert((await call(0,'live_selection_poll',{subscription:regrantedWatch.subscription})).isError);
    owners[0].authorize();agents[0].start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browsers[0],gateway:true});
    for(let n=0;n<200&&agents[0].state!=='connected';n++)await delay(25);
    assert.equal(agents[0].state,'connected');const replacement=value(await call(0,'live_targets'))[0];
    assert.notEqual(replacement.connectionId,a[0].connectionId);
    assert((await call(0,'live_selection_poll',{subscription:watch.subscription})).isError);
    assert((await call(0,'live_patch',{target:replacement,basis:readA.basis,changes:[]})).isError);
    const fresh=value(await call(0,'live_read',{target:replacement}));
    assert.equal(fresh.scene.objects[0].id,shape.id);
    assert(!(await call(0,'live_patch',{target:replacement,basis:fresh.basis,changes:[]})).isError);
    owners[0].revoke();gateway.revokeBrowser(browsers[0]);assert((await call(0,'live_read',{target:replacement})).isError);
    assert.equal(value(await call(1,'live_read',{target:b[0]})).basis.documentId,docs[1]);
  } finally {
    for(const agent of agents)agent.stop();for(const c of connections)await c.close();if(gateway)await gateway.close();
    for(const owner of owners)await owner.close();for(let i=owners.length;i<hosts.length;i++)await hosts[i].close();
    await rm(root,{recursive:true,force:true});
  }
});

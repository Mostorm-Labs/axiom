import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes} from 'node:crypto';
import {mkdir,mkdtemp,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {Client} from '@modelcontextprotocol/sdk/client/index.js';
import {StreamableHTTPClientTransport} from '@modelcontextprotocol/sdk/client/streamableHttp.js';
import {startLoopbackGateway} from '../dist/gateway.js';
import {createHeadlessHost,createHeadlessController} from '../../../sdk/native/node/controller.mjs';
import {captureCheckpoint} from '../../../sdk/native/node/checkpoint.mjs';
import {createExclusiveOwner} from '../headless/owner.mjs';
import {createHeadlessGatewayAgent} from '../headless/agent.mjs';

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
    for(let i=0;i<2;i++){
      const agent=createHeadlessGatewayAgent({owner:owners[i],origin,sessionId:boards[i].sessionId,canvasId:boards[i].canvasId});agents.push(agent);
      agent.start({url:`ws://127.0.0.1:${gateway.port}/agent`,token:browsers[i]});
      const c=new Client({name:'w5-isolation',version:'1'});await c.connect(new StreamableHTTPClientTransport(new URL(`http://127.0.0.1:${gateway.port}/mcp`),{requestInit:{headers:{Authorization:`Bearer ${clients[i]}`}}}));connections.push(c);
    }
    for(let n=0;n<200&&!agents.every(a=>a.state==='connected');n++)await delay(25);
    assert(agents.every(a=>a.state==='connected'));
    const call=(i,name,args={})=>connections[i].callTool({name,arguments:args});
    const a=value(await call(0,'live_targets')),b=value(await call(1,'live_targets'));
    assert.equal(a.length,1);assert.equal(b.length,1);assert.equal(a[0].sessionId,boards[0].sessionId);assert.equal(b[0].sessionId,boards[1].sessionId);
    assert((await call(0,'live_read',{target:b[0]})).isError);assert((await call(1,'live_read',{target:a[0]})).isError);
    const readA=value(await call(0,'live_read',{target:a[0]})),readB=value(await call(1,'live_read',{target:b[0]}));
    assert((await call(1,'live_patch',{target:b[0],basis:readA.basis,changes:[]})).isError);
    assert.equal(readB.basis.documentId,docs[1]);
    owners[0].revoke();gateway.revokeBrowser(browsers[0]);assert((await call(0,'live_read',{target:a[0]})).isError);
    assert.equal(value(await call(1,'live_read',{target:b[0]})).basis.documentId,docs[1]);
  } finally {
    for(const agent of agents)agent.stop();for(const c of connections)await c.close();if(gateway)await gateway.close();
    for(const owner of owners)await owner.close();for(let i=owners.length;i<hosts.length;i++)await hosts[i].close();
    await rm(root,{recursive:true,force:true});
  }
});

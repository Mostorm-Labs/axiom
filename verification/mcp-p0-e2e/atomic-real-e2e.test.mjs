import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes,createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {createRequire} from 'node:module';
import path from 'node:path';
import {withBrowser} from './browser-harness.mjs';

const sdk=process.env.AXIOM_P0_WEB_SDK, agent=process.env.AXIOM_P0_AGENT_PATH, candidate=process.env.AXIOM_P0_MCP_PACKAGE_DIR, fixture=process.env.AXIOM_P0_LOCAL_FIXTURE;
const html=`<!doctype html><meta charset="utf-8"><div id="mount" style="width:800px;height:600px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs';import {createLiveAgent} from '/agent.mjs';
try {
 const runtime=await createRuntime({mount:document.getElementById('mount'),documentId:'19700000000000000000000000000003',permission:'localSingleUser'});
 let agent, atomicCalls=0, incrementalCalls=0, failures=[], capabilityVisible=true;
 const controller={readBuildInfo:()=>{const info=runtime.readBuildInfo();return capabilityVisible?info:{...info,features:{...info.features,scenePatchAtomic:0}};},exportSceneJson:()=>runtime.exportSceneJson(),exportImage:(...a)=>runtime.exportImage(...a),
  async importSceneJson(...a){incrementalCalls++;return runtime.importSceneJson(...a);},async applyScenePatch(...a){incrementalCalls++;return runtime.applyScenePatch(...a);},
  async applyScenePatchAtomic(...a){atomicCalls++;try{return await runtime.applyScenePatchAtomic(...a);}catch(e){failures.push(e?.code||'UNKNOWN');throw e;}}};
 window.p0={start:(url,token,atomic)=>{capabilityVisible=atomic;agent=createLiveAgent({controller,sessionId:'atomic-session',canvasId:'atomic-canvas',reconnectDelay:200});agent.start({url,token});},
  stop:()=>agent?.stop(),target:()=>agent?.target,undo:()=>runtime.undo(),redo:()=>runtime.redo(),build:()=>runtime.readBuildInfo(),counts:()=>({atomicCalls,incrementalCalls,failures})};
}catch(e){window.p0error=String(e?.message||e);}
</script>`;
async function waitFor(evaluate,expression){for(let i=0;i<600;i++){const v=await evaluate(expression);if(v)return v;await new Promise(r=>setTimeout(r,50));}throw Error('browser state timeout');}

test('real atomic MCP, browser Agent and matching Web Runtime', {skip:!(sdk&&agent&&candidate&&fixture)&&'set SDK, Agent, MCP package and local fixture environment paths',timeout:240000},async()=>{
  assert.ok([sdk,agent,candidate,fixture].every(path.isAbsolute));
  const bytes=await readFile(fixture), scene=JSON.parse(bytes);assert.equal(scene.objects.length,325);
  const shapes=scene.objects.filter(o=>o.kind==='shape'), strokes=scene.objects.filter(o=>o.kind==='roundStroke');
  assert.equal(shapes.length,309);assert.equal(strokes.length,16);
  const wasmSha256=createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex');
  const agentSha256=createHash('sha256').update(await readFile(agent)).digest('hex');
  const require=createRequire(path.join(candidate,'package.json'));
  const {Client}=await import(require.resolve('@modelcontextprotocol/sdk/client/index.js'));
  const {StdioClientTransport}=await import(require.resolve('@modelcontextprotocol/sdk/client/stdio.js'));
  const token=randomBytes(32).toString('hex');
  await withBrowser({sdk,agent,html},async({origin,evaluate,browserVersion})=>{
    const transport=new StdioClientTransport({command:process.execPath,args:[path.join(candidate,'dist/server.js'),'--live-port','0','--live-origin',origin],env:{AXIOM_LIVE_TOKEN:token},stderr:'pipe'});
    let logs='';const portReady=new Promise(resolve=>transport.stderr.on('data',chunk=>{logs+=chunk.toString();const match=logs.match(/listening on 127\.0\.0\.1:(\d+)/);if(match)resolve(Number(match[1]));}));
    const client=new Client({name:'p0-atomic-real',version:'1'});
    const call=(name,args={})=>client.callTool({name,arguments:args});
    const value=r=>{assert.notEqual(r.isError,true,r.content?.[0]?.text);return JSON.parse(r.content.find(c=>c.type==='text').text);};
    const denied=(r,code)=>{assert.equal(r.isError,true);assert.match(r.content[0].text,new RegExp(code));assert.equal(r.content[0].text.includes(token),false);};
    let url,target;
    const read=async()=>value(await call('live_read',{target}));
    const atomic=async(objects,basis)=>call('live_patch_atomic',{target,basis,changes:objects.map(after=>({action:'add',after}))});
    try {
      await client.connect(transport);url=`ws://127.0.0.1:${await portReady}/`;
      const build=await evaluate('window.p0.build()');assert.equal(build.features.scenePatchAtomic,1);
      await evaluate(`window.p0.start(${JSON.stringify(url)},${JSON.stringify(token)},true)`);
      target=await waitFor(evaluate,'window.p0.target()');
      let current=await read();assert.equal(current.scene.objects.length,0);
      const template={id:'10000000000000000000000000000001',kind:'shape',shape:'rectangle',transform:[1,0,0,1,10,10],width:8,height:8,style:{fill:[1,0.5,0,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:1,opacity:1}};
      const synthetic=Array.from({length:325},(_,i)=>({...template,id:(0x1000+i).toString(16).padStart(32,'0'),transform:[1,0,0,1,(i%25)*12,Math.floor(i/25)*12]}));
      const inserted=value(await atomic(synthetic,current.basis));assert.equal(inserted.status,'applied');assert.equal(inserted.results.length,325);assert.ok(inserted.commit);
      current=await read();assert.equal(current.scene.objects.length,325);
      await evaluate('window.p0.undo()');current=await read();assert.equal(current.scene.objects.length,0);
      await evaluate('window.p0.redo()');current=await read();assert.equal(current.scene.objects.length,325);
      await evaluate('window.p0.undo()');current=await read();assert.equal(current.scene.objects.length,0);
      const boundary=Array.from({length:4096},(_,i)=>({...template,id:(0x10000+i).toString(16).padStart(32,'0'),transform:[1,0,0,1,(i%64)*12,Math.floor(i/64)*12]}));
      const maxBatch=value(await atomic(boundary,current.basis));assert.equal(maxBatch.status,'applied');assert.equal(maxBatch.results.length,4096);
      current=await read();assert.equal(current.scene.objects.length,4096);
      await evaluate('window.p0.undo()');current=await read();assert.equal(current.scene.objects.length,0);
      const initialGeneration=current.generation;
      const initialCounts=await evaluate('window.p0.counts()');
      const oversized=await atomic(Array.from({length:4097},()=>template),current.basis);
      assert.equal(oversized.isError,true);assert.deepEqual(await evaluate('window.p0.counts()'),initialCounts);
      current=await read();assert.equal(current.generation,initialGeneration);
      denied(await atomic([synthetic[0],synthetic[0]],current.basis),'LIVE_WRITE_OUTCOME_UNKNOWN');
      const duplicateCounts=await evaluate('window.p0.counts()');
      assert.equal(duplicateCounts.failures.at(-1),'DUPLICATE_ID');assert.equal(duplicateCounts.incrementalCalls,initialCounts.incrementalCalls);
      current=await read();assert.equal(current.scene.objects.length,0);assert.equal(current.generation,initialGeneration);
      const beforeCounts=await evaluate('window.p0.counts()');
      const beforeRejectedGeneration=current.generation;
      denied(await atomic(scene.objects,current.basis),'LIVE_WRITE_OUTCOME_UNKNOWN');
      const afterFailure=await evaluate('window.p0.counts()');
      assert.equal(afterFailure.atomicCalls,beforeCounts.atomicCalls+1);assert.equal(afterFailure.incrementalCalls,beforeCounts.incrementalCalls);
      assert.equal(afterFailure.failures.at(-1),'UNSUPPORTED_ATOMIC');
      current=await read();assert.equal(current.scene.objects.length,0);assert.equal(current.generation,beforeRejectedGeneration);
      const shapeResult=value(await atomic(shapes,current.basis));assert.equal(shapeResult.status,'applied');assert.equal(shapeResult.results.length,309);
      current=await read();assert.equal(current.scene.objects.length,309);
      await evaluate('window.p0.undo()');current=await read();assert.equal(current.scene.objects.length,0);
      const mixed=value(await call('live_import',{target,basis:current.basis,scene}));assert.equal(mixed.status,'applied');assert.equal(mixed.results.length,325);
      current=await read();assert.equal(current.scene.objects.length,325);
      const image=await call('live_screenshot',{target});assert.notEqual(image.isError,true);
      const png=image.content.find(c=>c.type==='image'),meta=JSON.parse(image.content.find(c=>c.type==='text').text);
      const decoded=await evaluate(`(async()=>{const bytes=Uint8Array.from(atob(${JSON.stringify(png.data)}),c=>c.charCodeAt(0));const b=await createImageBitmap(new Blob([bytes],{type:'image/png'}));const c=document.createElement('canvas');c.width=b.width;c.height=b.height;const ctx=c.getContext('2d');ctx.drawImage(b,0,0);const data=ctx.getImageData(0,0,c.width,c.height).data;let visible=0;for(let i=3;i<data.length;i+=4)if(data[i])visible++;return {width:b.width,height:b.height,visible};})()`);
      assert.equal(decoded.width,meta.width);assert.equal(decoded.height,meta.height);assert.ok(decoded.visible>0);
      const old=target;await evaluate('window.p0.stop()');
      await evaluate(`window.p0.start(${JSON.stringify(url)},${JSON.stringify(token)},false)`);
      target=await waitFor(evaluate,'window.p0.target()');assert.notEqual(target.connectionId,old.connectionId);
      current=await read();const counts=await evaluate('window.p0.counts()');
      denied(await atomic([template],current.basis),'LIVE_CAPABILITY_UNSUPPORTED');
      assert.deepEqual(await evaluate('window.p0.counts()'),counts);
      assert.equal((await read()).scene.objects.length,325);
      assert.ok((await readFile(fixture)).equals(bytes),'local source must remain unchanged');
      console.log(JSON.stringify({browser:browserVersion,build,wasmSha256,agentSha256,syntheticAtomic:[325,4096],realAtomicShapes:309,realMixedRejected:325,realIncremental:325,decoded}));
    } finally {await evaluate('window.p0.stop()').catch(()=>{});await client.close();}
  });
});

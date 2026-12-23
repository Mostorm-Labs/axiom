import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes} from 'node:crypto';
import {createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {createRequire} from 'node:module';
import path from 'node:path';
import {withBrowser} from './browser-harness.mjs';

const sdk=process.env.AXIOM_P0_WEB_SDK, agent=process.env.AXIOM_P0_AGENT_PATH, candidate=process.env.AXIOM_P0_MCP_PACKAGE_DIR;
const html=`<!doctype html><meta charset="utf-8"><div id="mount" style="width:700px;height:500px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs'; import {createLiveAgent} from '/agent.mjs';
try {
 const runtime=await createRuntime({mount:document.getElementById('mount'),documentId:'19700000000000000000000000000002',permission:'localSingleUser'});
 let gate, release, arrived=false, completed=0, failures=[];
 const controller={exportSceneJson:()=>runtime.exportSceneJson(),importSceneJson:(...a)=>runtime.importSceneJson(...a),exportImage:(...a)=>runtime.exportImage(...a),
  async applyScenePatch(...a){if(gate){arrived=true;await gate;gate=null;}try{const result=await runtime.applyScenePatch(...a);completed++;return result;}catch(e){failures.push(e?.code||'UNKNOWN');throw e;}}};
 const agent=createLiveAgent({controller,sessionId:'p0-session',canvasId:'p0-canvas',reconnectDelay:200});
 window.p0={start:(url,token)=>agent.start({url,token}),stop:()=>agent.stop(),target:()=>agent.target,state:()=>agent.state,
  arm:()=>{arrived=false;gate=new Promise(r=>release=r);},arrived:()=>arrived,release:()=>release(),completed:()=>completed,failures:()=>failures,inspect:()=>runtime.exportSceneJson(),build:()=>runtime.readBuildInfo(),
  externalMove:async()=>{const read=await runtime.exportSceneJson();const before=read.scene.objects[0];const after={...before,transform:[...before.transform.slice(0,4),before.transform[4]+3,before.transform[5]]};return runtime.applyScenePatch([{action:'update',before,after}],{basis:read.basis});}};
}catch(e){window.p0error=String(e?.message||e);}
</script>`;
const shape={id:'10000000000000000000000000000001',kind:'shape',shape:'rectangle',transform:[1,0,0,1,30,30],width:100,height:70,
  style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}};
const changed=(object,dx)=>({...object,transform:[...object.transform.slice(0,4),object.transform[4]+dx,object.transform[5]]});
async function waitFor(evaluate,expression) {for(let i=0;i<300;i++){const v=await evaluate(expression);if(v)return v;await new Promise(r=>setTimeout(r,50));}throw Error('browser state timeout');}

test('real stdio to A server, B browser Agent, and Web Runtime', {skip:!(sdk&&agent&&candidate)&&'set AXIOM_P0_WEB_SDK, AXIOM_P0_AGENT_PATH and AXIOM_P0_MCP_PACKAGE_DIR',timeout:60000}, async()=>{
  assert.ok(path.isAbsolute(candidate));
  const require=createRequire(path.join(candidate,'package.json'));
  const {Client}=await import(require.resolve('@modelcontextprotocol/sdk/client/index.js'));
  const {StdioClientTransport}=await import(require.resolve('@modelcontextprotocol/sdk/client/stdio.js'));
  const token=randomBytes(32).toString('hex');
  const wasmSha256=createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex');
  const agentSha256=createHash('sha256').update(await readFile(agent)).digest('hex');
  const serverSha256=createHash('sha256').update(await readFile(path.join(candidate,'dist/live-rpc.js'))).digest('hex');
  await withBrowser({sdk,agent,html},async({origin,evaluate,browserVersion})=>{
    const transport=new StdioClientTransport({command:process.execPath,args:[path.join(candidate,'dist/server.js'),'--live-port','0','--live-origin',origin],env:{AXIOM_LIVE_TOKEN:token},stderr:'pipe'});
    let logs='';const portReady=new Promise(resolve=>transport.stderr.on('data',chunk=>{logs+=chunk.toString();const m=logs.match(/listening on 127\.0\.0\.1:(\d+)/);if(m)resolve(Number(m[1]));}));
    const client=new Client({name:'p0-real-web-e2e',version:'1'});
    const call=(name,args={})=>client.callTool({name,arguments:args});
    const value=result=>{assert.notEqual(result.isError,true,result.content?.[0]?.text);return JSON.parse(result.content.find(x=>x.type==='text').text);};
    const error=(result,code)=>{assert.equal(result.isError,true);assert.match(result.content[0].text,new RegExp(code));assert.equal(result.content[0].text.includes(token),false);};
    let url;
    try {
      await client.connect(transport);const port=await portReady;url=`ws://127.0.0.1:${port}/`;
      await evaluate(`window.p0.start(${JSON.stringify(url)},${JSON.stringify(token)})`);
      const first=await waitFor(evaluate,'window.p0.target()');
      assert.deepEqual(value(await call('live_targets')),[first]);
      const empty=value(await call('live_read',{target:first}));assert.equal(empty.scene.objects.length,0);
      const imported=value(await call('live_import',{target:first,basis:empty.basis,scene:{version:1,objects:[shape]}}));
      assert.equal(imported.status,'applied');assert.equal(imported.results[0].status,'applied');
      const before=value(await call('live_read',{target:first}));const object=before.scene.objects[0];
      assert.equal(object.id,shape.id);
      const p1={target:first,basis:before.basis,changes:[{action:'update',before:object,after:changed(object,10)}]};
      const p2={target:first,basis:before.basis,changes:[{action:'update',before:object,after:changed(object,20)}]};
      const concurrent=await Promise.all([call('live_patch',p1),call('live_patch',p2)]);
      assert.equal(concurrent.filter(r=>!r.isError).length,1);assert.equal(concurrent.filter(r=>r.isError).length,1);
      assert.equal(value(concurrent.find(r=>!r.isError)).status,'applied');
      error(concurrent.find(r=>r.isError),'LIVE_BUSY_NOT_DISPATCHED');
      assert.deepEqual(await evaluate('window.p0.failures()'),[]);
      const captured=value(await call('live_read',{target:first}));
      assert.ok([40,50].includes(captured.scene.objects[0].transform[4]));
      assert.equal((await evaluate('window.p0.externalMove()')).status,'applied');
      const staleObject=captured.scene.objects[0];
      error(await call('live_patch',{target:first,basis:captured.basis,changes:[{action:'update',before:staleObject,after:changed(staleObject,4)}]}),'LIVE_WRITE_OUTCOME_UNKNOWN');
      assert.deepEqual(await evaluate('window.p0.failures()'),['STALE']);
      const reread=value(await call('live_read',{target:first}));
      assert.equal(reread.scene.objects[0].transform[4],staleObject.transform[4]+3);
      const image=await call('live_screenshot',{target:first});assert.notEqual(image.isError,true);
      const png=image.content.find(c=>c.type==='image'),meta=JSON.parse(image.content.find(c=>c.type==='text').text);
      assert.equal(png.mimeType,'image/png');assert.equal(meta.generation,reread.generation);
      const decoded=await evaluate(`(async()=>{const data=Uint8Array.from(atob(${JSON.stringify(png.data)}),c=>c.charCodeAt(0));const b=await createImageBitmap(new Blob([data],{type:'image/png'}));const c=document.createElement('canvas');c.width=b.width;c.height=b.height;const ctx=c.getContext('2d');ctx.drawImage(b,0,0);const p=ctx.getImageData(0,0,c.width,c.height).data;let colored=0;for(let i=0;i<p.length;i+=4)if(p[i+3]&&p[i]!==p[i+1])colored++;return {width:b.width,height:b.height,colored};})()`);
      assert.equal(decoded.width,meta.width);assert.equal(decoded.height,meta.height);assert.ok(decoded.colored>0);
      const completion=await evaluate('window.p0.completed()');
      await evaluate('window.p0.arm()');
      const timeoutObject=reread.scene.objects[0], timeoutAfter=changed(timeoutObject,5);
      const timeoutWrite=call('live_patch',{target:first,basis:reread.basis,changes:[{action:'update',before:timeoutObject,after:timeoutAfter}]});
      await waitFor(evaluate,'window.p0.arrived()');
      error(await timeoutWrite,'LIVE_WRITE_OUTCOME_UNKNOWN');
      error(await call('live_read',{target:first}),'LIVE_BUSY_NOT_DISPATCHED');
      await evaluate('window.p0.release()');
      await waitFor(evaluate,`window.p0.completed()===${completion+1}`);
      let afterTimeout;
      for(let attempt=0;attempt<50;attempt++) {const result=await call('live_read',{target:first});if(!result.isError){afterTimeout=value(result);break;}error(result,'LIVE_BUSY_NOT_DISPATCHED');await new Promise(r=>setTimeout(r,20));}
      assert.ok(afterTimeout,'late response must release in-flight slot');
      assert.equal(afterTimeout.scene.objects[0].transform[4],timeoutAfter.transform[4]);
      await evaluate('window.p0.arm()');
      const current=afterTimeout.scene.objects[0], after=changed(current,7);
      const inflight=call('live_patch',{target:first,basis:afterTimeout.basis,changes:[{action:'update',before:current,after}]});
      await waitFor(evaluate,'window.p0.arrived()');
      await evaluate('window.p0.stop()');
      error(await inflight,'LIVE_WRITE_OUTCOME_UNKNOWN');
      error(await call('live_read',{target:first}),'LIVE_TARGET_UNAVAILABLE');
      error(await call('live_patch',p1),'LIVE_TARGET_UNAVAILABLE');
      await evaluate('window.p0.release()');
      await waitFor(evaluate,`window.p0.completed()===${completion+2}`);
      await evaluate(`window.p0.start(${JSON.stringify(url)},${JSON.stringify(token)})`);
      const second=await waitFor(evaluate,'window.p0.target()');assert.notEqual(second.connectionId,first.connectionId);
      const fresh=value(await call('live_read',{target:second}));
      assert.equal(fresh.scene.objects[0].transform[4],after.transform[4]);
      assert.equal(await evaluate('window.p0.completed()'),completion+2,'dispatched writes were not replayed');
      assert.equal(value(await call('live_revoke',{target:second})).revoked,true);
      error(await call('live_read',{target:second}),'LIVE_TARGET_UNAVAILABLE');
      error(await call('live_patch',{...p1,target:second}),'LIVE_TARGET_UNAVAILABLE');
      assert.equal((await evaluate('window.p0.inspect()')).scene.objects[0].transform[4],after.transform[4]);
      assert.equal(await evaluate('window.p0.completed()'),completion+2,'denied requests did not execute');
      await evaluate('window.p0.stop()');
      assert.equal(logs.includes(token),false);
      console.log(JSON.stringify({browser:browserVersion,build:await evaluate('window.p0.build()'),wasmSha256,agentSha256,serverSha256,decoded,unknownWrite:'no replay; committed once after disconnect'}));
    } finally {await evaluate('window.p0.stop()').catch(()=>{});await client.close();}
  });
});

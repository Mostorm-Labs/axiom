import {test} from 'node:test';
import assert from 'node:assert/strict';
import {randomBytes,createHash} from 'node:crypto';
import {readFile} from 'node:fs/promises';
import {createRequire} from 'node:module';
import path from 'node:path';
import {withBrowser} from '../mcp-p0-e2e/browser-harness.mjs';

const sdk=process.env.AXIOM_P1_WEB_SDK, candidate=process.env.AXIOM_P1_MCP_PACKAGE_DIR, agent=process.env.AXIOM_P1_AGENT_PATH;
const html=`<!doctype html><meta charset="utf-8"><div id="a" style="width:300px;height:300px"></div><div id="b" style="width:300px;height:300px"></div><script type="module">
import {createRuntime} from '/sdk/axiom.mjs';import {createLiveAgent} from '/agent.mjs';
try {
 const runtimes=await Promise.all(['a','b'].map((name,i)=>createRuntime({mount:document.getElementById(name),documentId:i?'19700000000000000000000000000002':'19700000000000000000000000000001',permission:'localSingleUser'})));
 class NamedSocket extends WebSocket {send(data){const msg=JSON.parse(data);if(msg.method==='session.register'){msg.params.sessionName='same';msg.params.canvasName='same';}super.send(JSON.stringify(msg));}}
 const agents=runtimes.map((controller,i)=>createLiveAgent({controller,sessionId:'session',canvasId:i?'board-b':'board-a',WebSocket:NamedSocket,reconnectDelay:100}));
 window.p0={start:(i,url,token)=>agents[i].start({url,token}),stop:i=>agents[i].stop(),target:i=>agents[i].target,inspect:i=>runtimes[i].exportSceneJson(),build:()=>runtimes[0].readBuildInfo()};
}catch(e){window.p0error=String(e?.message||e);}
</script>`;
const shape=(id,x)=>({id,kind:'shape',shape:'rectangle',transform:[1,0,0,1,x,30],width:50,height:50,style:{fill:[0.9,0.8,0.2,1],stroke:[0,0,0,1],fillEnabled:true,strokeEnabled:true,strokeWidth:4,opacity:1}});
async function waitFor(evaluate,expression) {for(let i=0;i<300;i++){const value=await evaluate(expression);if(value)return value;await new Promise(r=>setTimeout(r,30));}throw Error('browser state timeout');}

test('real two-board MCP routing, selection, reconnection and isolated revocation', {skip:!(sdk&&candidate&&agent)&&'set AXIOM_P1_WEB_SDK, AXIOM_P1_MCP_PACKAGE_DIR and AXIOM_P1_AGENT_PATH',timeout:60000}, async()=>{
  for(const p of [sdk,candidate,agent]) assert.ok(path.isAbsolute(p));
  const require=createRequire(path.join(candidate,'package.json'));
  const {Client}=await import(require.resolve('@modelcontextprotocol/sdk/client/index.js'));
  const {StdioClientTransport}=await import(require.resolve('@modelcontextprotocol/sdk/client/stdio.js'));
  const token=randomBytes(32).toString('hex');
  await withBrowser({sdk,agent,html},async({origin,evaluate,browserVersion})=>{
    const transport=new StdioClientTransport({command:process.execPath,args:[path.join(candidate,'dist/server.js'),'--live-port','0','--live-origin',origin],env:{AXIOM_LIVE_TOKEN:token},stderr:'pipe'});
    let logs='';const portReady=new Promise(resolve=>transport.stderr.on('data',chunk=>{logs+=chunk.toString();const m=logs.match(/listening on 127\.0\.0\.1:(\d+)/);if(m)resolve(Number(m[1]));}));
    const client=new Client({name:'p1-two-boards',version:'1'});
    const call=(name,args={})=>client.callTool({name,arguments:args});
    const value=result=>{assert.notEqual(result.isError,true,result.content?.[0]?.text);return JSON.parse(result.content.find(x=>x.type==='text').text);};
    const error=(result,code)=>{assert.equal(result.isError,true);assert.match(result.content[0].text,new RegExp(code));};
    try {
      await client.connect(transport);const url=`ws://127.0.0.1:${await portReady}/`;
      for(const i of [0,1]) await evaluate(`window.p0.start(${i},${JSON.stringify(url)},${JSON.stringify(token)})`);
      const a=await waitFor(evaluate,'window.p0.target(0)'),b=await waitFor(evaluate,'window.p0.target(1)');
      const sessions=value(await call('live_sessions'));assert.equal(sessions.length,1);assert.equal(sessions[0].canvases.length,2);
      assert.ok(sessions[0].canvases.every(c=>c.sessionName==='same'&&c.canvasName==='same'));
      assert.deepEqual(value(await call('live_select',{target:a})),a);assert.deepEqual(value(await call('live_select',{target:b})),b);
      error(await call('live_select',{target:{...a,canvasId:b.canvasId}}),'LIVE_TARGET_UNAVAILABLE');
      const a0=value(await call('live_read',{target:a})), b0=value(await call('live_read',{target:b}));
      const aShape=shape('10000000000000000000000000000001',10),bShape=shape('10000000000000000000000000000002',100);
      assert.equal(value(await call('live_import',{target:a,basis:a0.basis,scene:{version:1,objects:[aShape]}})).status,'applied');
      assert.equal(value(await call('live_import',{target:b,basis:b0.basis,scene:{version:1,objects:[bShape]}})).status,'applied');
      const ar=value(await call('live_read',{target:a})),br=value(await call('live_read',{target:b}));
      assert.equal(ar.scene.objects[0].id,aShape.id);assert.equal(br.scene.objects[0].id,bShape.id);
      error(await call('live_patch',{target:a,basis:br.basis,changes:[]}),'LIVE_BASIS_MISMATCH_NOT_DISPATCHED');
      await evaluate('window.p0.stop(0)');
      error(await call('live_read',{target:a}),'LIVE_TARGET_UNAVAILABLE');
      await evaluate(`window.p0.start(0,${JSON.stringify(url)},${JSON.stringify(token)})`);
      const a2=await waitFor(evaluate,'window.p0.target(0)');assert.notEqual(a.connectionId,a2.connectionId);
      error(await call('live_select',{target:a}),'LIVE_TARGET_UNAVAILABLE');
      error(await call('live_patch',{target:a2,basis:ar.basis,changes:[]}),'LIVE_READ_REQUIRED_NOT_DISPATCHED');
      assert.deepEqual(value(await call('live_select',{target:a2})),a2);
      assert.equal(value(await call('live_read',{target:a2})).scene.objects[0].id,aShape.id);
      assert.equal(value(await call('live_revoke',{target:a2})).revoked,true);
      error(await call('live_read',{target:a2}),'LIVE_TARGET_UNAVAILABLE');
      assert.equal(value(await call('live_read',{target:b})).scene.objects[0].id,bShape.id);
      assert.equal((await evaluate('window.p0.inspect(0)')).scene.objects[0].id,aShape.id);
      assert.equal((await evaluate('window.p0.inspect(1)')).scene.objects[0].id,bShape.id);
      assert.equal(logs.includes(token),false);
      console.log(JSON.stringify({browser:browserVersion,build:await evaluate('window.p0.build()'),wasmSha256:createHash('sha256').update(await readFile(path.join(sdk,'axiom.wasm'))).digest('hex')}));
    } finally {for(const i of [0,1]) await evaluate(`window.p0.stop(${i})`).catch(()=>{});await client.close();}
  });
});

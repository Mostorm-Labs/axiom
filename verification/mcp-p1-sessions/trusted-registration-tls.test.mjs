import {test} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import {createRequire} from 'node:module';
import {pathToFileURL} from 'node:url';
import path from 'node:path';

const hostRoot=process.env.AXIOM_P1_51_HOST, candidate=process.env.AXIOM_P1_MCP_PACKAGE_DIR;
test('verified 51 mTLS host and 49 wire registration over loopback', {skip:!(hostRoot&&candidate)}, async()=>{
  const {createLoopbackTlsHost}=await import(pathToFileURL(path.join(hostRoot,'tls-host.mjs')));
  const {createTestCertificates}=await import(pathToFileURL(path.join(hostRoot,'test/test-certificates.mjs')));
  const require=createRequire(path.join(candidate,'package.json'));
  const {WebSocket,WebSocketServer}=require('ws');
  const {LiveRpcServer}=await import(pathToFileURL(path.join(candidate,'dist/live-rpc.js')));
  const {load,cleanup}=createTestCertificates();
  let adapter,host,client;const rpc=new LiveRpcServer('isolated-test-only-token-32-bytes-long',new Set(['http://localhost']));
  try {
    let peerReady;const peerPromise=new Promise(resolve=>{peerReady=resolve;});
    let saved={version:1,devices:[]};
    host=await createLoopbackTlsHost({credentials:{key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')},
      store:{load:async()=>structuredClone(saved),save:async value=>{saved=structuredClone(value);}},WebSocketServer,
      rpc:{enableTrustedTransport:policy=>(adapter=rpc.enableTrustedTransport(policy))},onPeer:peer=>peerReady(peer)});
    const port=await host.listen(0);
    client=new WebSocket(`wss://127.0.0.1:${port}/axiom`,{ca:load('ca.crt'),key:load('a.key'),cert:load('a.crt')});
    await once(client,'open');const peer=await peerPromise;
    const board={sessionId:'session',canvasId:'board'};await host.pair(peer.handle);await host.grantBoard(peer.handle,board);
    let target;adapter.beginRegistration(peer.handle,{onRegistered:t=>{target=t;}});
    const ack=once(client,'message');client.send(JSON.stringify({jsonrpc:'2.0',id:'r1',method:'session.register',params:{protocol:'axiom-live-trusted/1',...board,generation:'g',capabilities:['scene.read']}}));
    const [data]=await ack;const result=JSON.parse(data.toString()).result;
    assert.equal(result.protocol,'axiom-live-trusted/1');assert.equal(target.connectionId,result.connectionId);
    const request=once(client,'message'),read=rpc.call(target,'scene.read');const [bytes]=await request;
    client.send(JSON.stringify({jsonrpc:'2.0',id:JSON.parse(bytes.toString()).id,result:{basis:{owner:'real-tls'}}}));
    assert.equal((await read).basis.owner,'real-tls');
    const revoked=host.revokeDevice(peer.handle);assert.throws(()=>rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);await revoked;
  } finally {if(client)client.terminate();if(host)await host.close();await rpc.close();cleanup();}
});

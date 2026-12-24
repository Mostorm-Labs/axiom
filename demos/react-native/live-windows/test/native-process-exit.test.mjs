import test from 'node:test';
import assert from 'node:assert/strict';
import {createHash,X509Certificate} from 'node:crypto';
import {createRequire} from 'node:module';
import {fileURLToPath,pathToFileURL} from 'node:url';
import {fork} from 'node:child_process';
import {once} from 'node:events';
import {createTestCertificates} from './test-certificates.mjs';
import {createLoopbackTlsHost} from '../tls-host.mjs';

const root=(process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('process exit closes the simulated native adapter connection', {skip:!root,timeout:20000}, async () => {
  const {LiveRpcServer}=await import(pathToFileURL(`${root}/live-rpc.ts`).href);
  const {WebSocketServer}=createRequire(`${root}/package.json`)('ws');
  const {load,cleanup}=createTestCertificates(),hash=cert=>createHash('sha256').update(new X509Certificate(cert).raw).digest('hex');
  const client=hash(load('a.crt')),server=hash(load('server.crt')),board='1'.repeat(32);
  let stored={version:1,devices:[{peerId:client,boards:[{sessionId:client,canvasId:board}]}]},policy,host,child,resolveTarget;
  const store={load:async()=>structuredClone(stored),save:async value=>{stored=structuredClone(value);}};
  const rpc=new LiveRpcServer('test-only-local-token-at-least-32-bytes',new Set(['http://localhost']));
  const proxy={enableTrustedTransport(value){policy=value;return rpc.enableTrustedTransport(value);}},accepted=[];
  try {
    const targetReady=new Promise(resolve=>{resolveTarget=resolve;});
    host=await createLoopbackTlsHost({credentials:{key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt')},
      store,WebSocketServer,rpc:proxy,wireRegistration:true,onPeer:peer=>accepted.push(policy.resolve(peer.handle).socket),onRegistered:resolveTarget});
    const port=await host.listen(0);
    child=fork(fileURLToPath(new URL('./native-adapter-child.mjs',import.meta.url)),[],{stdio:['ignore','ignore','pipe','ipc'],env:process.env});
    const ready=once(child,'message');
    child.send({port,client,server,board,ca:load('ca.crt').toString(),key:load('a.key').toString(),cert:load('a.crt').toString()});
    assert.equal((await ready)[0],'ready');const target=await targetReady;
    assert.deepEqual(rpc.select(target),target);
    const socketClosed=once(accepted.at(-1),'close'),exited=once(child,'exit');child.send('exit');
    const [code]=await exited;await socketClosed;assert.equal(code,0);
    assert.throws(()=>rpc.select(target),/LIVE_TARGET_UNAVAILABLE/);
  } finally {if(child && child.exitCode===null) child.kill();if(host)await host.close();await rpc.close();cleanup();}
});

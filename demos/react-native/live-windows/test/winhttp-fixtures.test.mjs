import test from 'node:test';
import assert from 'node:assert/strict';
import {createRequire} from 'node:module';
import {once} from 'node:events';
import {createTestCertificates} from './test-certificates.mjs';
import {startFixtures} from './winhttp-fixtures.mjs';

const root=(process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src');
test('isolated WinHTTP fixtures provide echo, redirect and disconnect endpoints', {skip:!root}, async () => {
  const {WebSocket,WebSocketServer}=createRequire(`${root}/package.json`)('ws');
  const {load,cleanup}=createTestCertificates();let fixture;
  const options={ca:load('ca.crt'),key:load('a.key'),cert:load('a.crt')};
  try {
    fixture=await startFixtures({key:load('server.key'),cert:load('server.crt'),ca:load('ca.crt'),WebSocketServer});
    const echo=new WebSocket(`wss://127.0.0.1:${fixture.ports.echo}/axiom`,options);await once(echo,'open');
    const message=once(echo,'message');echo.send('axiom-loopback-probe');assert.equal((await message)[0].toString(),'axiom-loopback-probe');echo.terminate();
    const redirect=new WebSocket(`wss://127.0.0.1:${fixture.ports.redirect}/axiom`,options);
    const status=await new Promise((resolve,reject)=>{redirect.once('unexpected-response',(_req,response)=>{response.resume();resolve(response.statusCode);});redirect.once('error',reject);});
    assert.equal(status,302);redirect.terminate();
    const dropping=new WebSocket(`wss://127.0.0.1:${fixture.ports.disconnect}/axiom`,options);await once(dropping,'open');await once(dropping,'close');
  } finally {if(fixture)await fixture.close();cleanup();}
});

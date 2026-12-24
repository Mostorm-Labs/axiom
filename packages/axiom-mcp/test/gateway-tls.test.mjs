import {test} from 'node:test';
import assert from 'node:assert/strict';
import {mkdtemp,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {execFileSync,spawnSync} from 'node:child_process';

test('real browser and MCP client over isolated HTTPS/WSS', {skip:!process.env.AXIOM_W4_WEB_SDK&&'set AXIOM_W4_WEB_SDK',timeout:180000},async()=>{
  const root=await mkdtemp(path.join(tmpdir(),'axiom-w4-tls-'));
  try {
    const cert=path.join(root,'cert.pem'),key=path.join(root,'key.pem');
    execFileSync('openssl',['req','-x509','-newkey','rsa:2048','-nodes','-keyout',key,'-out',cert,'-days','1','-subj','/CN=127.0.0.1','-addext','subjectAltName=IP:127.0.0.1'],{stdio:'ignore'});
    const env={...process.env,AXIOM_W4_TLS_CERT:cert,AXIOM_W4_TLS_KEY:key,NODE_EXTRA_CA_CERTS:cert};delete env.NODE_TEST_CONTEXT;
    const run=spawnSync(process.execPath,['--test','test/gateway-browser.test.mjs'],{cwd:path.resolve(import.meta.dirname,'..'),stdio:'inherit',timeout:150000,env});
    assert.equal(run.error,undefined);assert.equal(run.status,0);
  } finally {await rm(root,{recursive:true,force:true,maxRetries:30,retryDelay:250});}
});

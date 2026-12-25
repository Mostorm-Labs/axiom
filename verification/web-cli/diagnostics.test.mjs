import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {access,mkdtemp,mkdir,readdir,rm,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {diagnostics,localPath} from './diagnostics.mjs';

test('diagnostic buffers are bounded and local paths omit queries',()=>{
  const trace=diagnostics();
  for(const bucket of ['client','server','lifecycle','failures'])for(let i=0;i<300;i++)trace.add(bucket,{time:i,event:'request'});
  const result=JSON.parse(trace.dump());
  assert.equal(result.client.length,256);assert.equal(result.dropped.client,44);
  assert.equal(result.server.length,256);assert.equal(result.dropped.server,44);
  assert.equal(result.lifecycle.length,64);assert.equal(result.dropped.lifecycle,236);
  assert.equal(result.failures.length,64);assert.equal(result.dropped.failures,236);
  assert.equal(localPath('http://127.0.0.1:123/sdk/x.mjs?token=secret','http://127.0.0.1:123'),'/sdk/x.mjs');
  assert.equal(localPath('http://example.com/sdk/x.mjs','http://127.0.0.1:123'),null);
  assert.equal(localPath('http://127.0.0.1:123/private/path','http://127.0.0.1:123'),'<other>');
});

const chrome=process.env.AXIOM_W2_CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
let chromeAvailable=true;try{await access(chrome);}catch{chromeAvailable=false;}
for(const mode of ['missing-module','early-exit']) {
  test(`default browser test retains diagnostics and cleans up: ${mode}`,{skip:process.platform==='win32'&&mode==='early-exit'?'POSIX fixture':!chromeAvailable?'set AXIOM_W2_CHROME':false,timeout:150000},async()=>{
    const root=await mkdtemp(path.join(tmpdir(),'axiom-diagnostics-fixture-'));
    try {
      const sdk=path.join(root,'sdk'),work=path.join(root,'work');await mkdir(sdk);await mkdir(work);
      await writeFile(path.join(sdk,'axiom.mjs'),"import './missing.mjs?token=secret-fixture'; export function createWebCommandClient() {}\n");
      await writeFile(path.join(sdk,'axiom.d.mts'),'');await writeFile(path.join(sdk,'axiom.wasm'),'');
      const env={...process.env,AXIOM_W1_WEB_SDK:sdk,AXIOM_W2_CHROME:chrome,TMPDIR:work,TMP:work,TEMP:work};
      delete env.NODE_TEST_CONTEXT;
      if(mode==='early-exit')env.PYTHON=path.resolve('verification/web-cli/fixtures/early-server-exit.py');
      const child=spawn(process.execPath,['--test','verification/web-cli/browser.test.mjs'],{env,stdio:['ignore','pipe','pipe']});
      let output='';child.stdout.on('data',x=>output+=x);child.stderr.on('data',x=>output+=x);
      const [code,signal]=await new Promise((resolve,reject)=>{child.once('error',reject);child.once('close',(c,s)=>resolve([c,s]));});
      assert.notEqual(code,0,output);assert.equal(signal,null);
      const line=output.split('\n').find(x=>x.includes('AXIOM_WEB_CLI_DIAGNOSTICS '));assert.ok(line,output);
      const d=JSON.parse(line.slice(line.indexOf('AXIOM_WEB_CLI_DIAGNOSTICS ')+26));
      assert.match(d.coverage,/worker-target requests may be absent/);
      assert(d.lifecycle.some(x=>x.event==='sdk_load'));assert(d.lifecycle.some(x=>x.event==='browser_exit' && x.code===0 && x.signal===null));
      assert(d.lifecycle.some(x=>x.event==='server_exit'));assert(d.lifecycle.some(x=>x.event==='temporary_remove_complete'));
      assert(d.server.some(x=>x.event==='accept'));assert(d.server.some(x=>x.event==='request'));assert(d.server.some(x=>x.event==='response'));
      if(mode==='missing-module') {
        assert(d.failures.some(x=>x.path==='/sdk/missing.mjs' && x.status===404));
        assert(d.server.some(x=>x.event==='response' && x.path==='/sdk/missing.mjs' && x.status===404));
        assert(d.server.some(x=>x.event==='server_end'));
        assert(d.lifecycle.some(x=>x.event==='server_exit' && x.code===0 && x.signal===null));
      } else {
        assert(d.server.some(x=>x.event==='fixture_exit'));
        assert(d.lifecycle.some(x=>x.event==='server_exit' && x.code===23));
        assert(d.failures.some(x=>x.path==='/sdk/axiom.mjs'));
      }
      assert.match(output,/Starting SDK/);assert.doesNotMatch(JSON.stringify(d),/secret-fixture/);
      assert(!JSON.stringify(d).includes(root));assert.deepEqual(await readdir(work),[]);
      const primary=output.match(/AssertionError \[ERR_ASSERTION\]:[^\n]*/)?.[0];assert.ok(primary,output);
      console.log('SIMULATED_PRIMARY '+mode+' '+primary);
      console.log('SIMULATED_FAILURE '+mode+' '+JSON.stringify(d));
    } finally {await rm(root,{recursive:true,force:true});}
  });
}

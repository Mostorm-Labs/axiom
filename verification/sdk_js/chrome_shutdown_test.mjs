import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import test from 'node:test';
import {closeChrome} from './chrome_shutdown.mjs';

function runChild(code) {
  const child=spawn(process.execPath,['-e',code],{stdio:['ignore','ignore','pipe']});
  let stderr='';child.stderr.on('data',chunk=>stderr+=chunk);
  return {child,diagnostics:()=>({stderr})};
}

test('records stderr emitted after nonzero browser exit and still fails',async()=>{
  const code=`const {spawn}=require('node:child_process');
    spawn(process.execPath,['-e',"setTimeout(()=>process.stderr.write('late diagnostic\\\\n'),200)"],{stdio:['ignore','ignore',2]});
    process.stderr.write('early diagnostic\\n');process.exitCode=2;`;
  const {child,diagnostics}=runChild(code),observation={};
  await assert.rejects(closeChrome(child,()=>{},diagnostics,observation,5000),/Chrome exit: 2\/null/);
  assert.deepEqual(observation.browserExit,{code:2,signal:null});
  assert.match(observation.shutdown.stderr,/early diagnostic/);
  assert.match(observation.shutdown.stderr,/late diagnostic/);
});

test('zero exit passes and retains diagnostics',async()=>{
  const {child,diagnostics}=runChild("process.stderr.write('success diagnostic\\n')"),observation={};
  await closeChrome(child,()=>{},diagnostics,observation,5000);
  assert.deepEqual(observation.browserExit,{code:0,signal:null});
  assert.match(observation.shutdown.stderr,/success diagnostic/);
});

test('a process that does not exit fails at the deadline',async()=>{
  const {child,diagnostics}=runChild('setInterval(()=>{},1000)'),observation={};
  try{await assert.rejects(closeChrome(child,()=>{},diagnostics,observation,100),/Chrome exit timeout/);}
  finally{child.kill();}
});

test('Chrome probe saves full stderr beyond the diagnostic tail', {skip:process.platform==='win32'}, async()=>{
  const fs=await import('node:fs/promises');
  const os=await import('node:os');
  const path=await import('node:path');
  const {launchChrome}=await import('../../tools/release/chrome_probe.mjs');
  const dir=await fs.mkdtemp(path.join(os.tmpdir(),'axiom-stderr-test-'));
  try{
    const fixture=path.join(dir,'fake.mjs'),executable=path.join(dir,'fake-chrome'),log=path.join(dir,'stderr.log');
    await fs.writeFile(fixture,`import fs from 'node:fs';import path from 'node:path';
      const profile=process.argv.find(x=>x.startsWith('--user-data-dir=')).slice('--user-data-dir='.length);
      fs.writeFileSync(path.join(profile,'DevToolsActivePort'),'12345\\n');
      const timer=setInterval(()=>{if(fs.existsSync(path.join(profile,'finish'))){clearInterval(timer);process.stderr.write('X'.repeat(70000),()=>process.exit(2));}},10);`);
    await fs.writeFile(executable,`#!/bin/sh\nexec '${process.execPath}' '${fixture}' "$@"\n`,{mode:0o755});
    const started=await launchChrome(executable,path.join(dir,'profile'),{stderrPath:log});
    await fs.writeFile(path.join(dir,'profile','finish'),'');
    await new Promise(resolve=>started.browser.once('close',resolve));
    await started.finishDiagnostics();
    assert.equal((await fs.readFile(log)).length,70000);
    assert.equal(started.diagnostics().stderr.length,32768);
    assert.equal(started.diagnostics().exitCode,2);
  }finally{await fs.rm(dir,{recursive:true,force:true});}
});

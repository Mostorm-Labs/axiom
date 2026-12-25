import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdtemp,mkdir,readFile,rename,rm,symlink,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {authorizeProjectDirectory} from '../../sdk/native/node/project-files.mjs';
import {spawn} from 'node:child_process';
import {fileURLToPath} from 'node:url';

test('authorized reads and no-replace save-as protect the source and competing targets',async()=>{
  const parent=await mkdtemp(path.join(tmpdir(),'axiom-w6-files-'));
  // macOS often exposes /tmp through a symlink; use its physical path.
  const {realpath}=await import('node:fs/promises');const actual=await realpath(parent),dir=path.join(actual,'projects');
  try {
    await mkdir(dir);await writeFile(path.join(dir,'原件.axiom'),Buffer.from('source'));
    const files=await authorizeProjectDirectory(dir),before=await files.read('原件.axiom');
    assert.equal(Buffer.from(before.bytes).toString(),'source');
    const outcomes=await Promise.allSettled([files.create('copy.axiom',Uint8Array.of(1)),files.create('copy.axiom',Uint8Array.of(2))]);
    assert.equal(outcomes.filter(x=>x.status==='fulfilled').length,1);
    assert.match(outcomes.find(x=>x.status==='rejected').reason.message,/PROJECT_FILE_EXISTS/);
    assert.equal((await readFile(path.join(dir,'copy.axiom'))).length,1);
    await assert.rejects(files.create('原件.axiom',Uint8Array.of(7)),/PROJECT_FILE_EXISTS/);
    assert.equal((await readFile(path.join(dir,'原件.axiom'))).toString(),'source');
    await symlink('原件.axiom',path.join(dir,'link.axiom'));
    await assert.rejects(files.read('link.axiom'),/PROJECT_FILE_IO_FAILED/);
    await assert.rejects(files.create('../escape.axiom',Uint8Array.of(1)),/PROJECT_NAME_INVALID/);
    await rename(dir,path.join(actual,'old'));await mkdir(dir);
    await assert.rejects(files.create('other.axiom',Uint8Array.of(1)),/PROJECT_DIRECTORY_CHANGED/);
  } finally {await rm(actual,{recursive:true,force:true});}
});

test('a directory sync failure after publish reports unknown without replacing the source',async()=>{
  const {realpath,stat}=await import('node:fs/promises');
  const parent=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-fault-')));
  try {
    await writeFile(path.join(parent,'source.axiom'),'source');
    const info=await stat(parent,{bigint:true}),helper=fileURLToPath(new URL('../../sdk/native/node/project-files.py',import.meta.url));
    const injection=`import os,runpy,sys\nreal=os.fsync\ncount=0\ndef fault(fd):\n global count\n count+=1\n if count==2: raise OSError('injected directory sync failure')\n return real(fd)\nos.fsync=fault\nrunpy.run_path(sys.argv[1],run_name='__main__')`;
    const child=spawn('python3',['-c',injection,helper],{stdio:['pipe','pipe','pipe']});let output='';
    child.stdout.on('data',chunk=>output+=chunk);
    const ended=new Promise(resolve=>child.on('close',resolve));
    child.stdin.end(JSON.stringify({op:'create',directory:parent,identity:{dev:String(info.dev),ino:String(info.ino)},name:'copy.axiom',bytes:Buffer.from('copy').toString('base64')}));
    assert.equal(await ended,1);assert.equal(JSON.parse(output).error,'PROJECT_PUBLISH_OUTCOME_UNKNOWN');
    assert.equal((await readFile(path.join(parent,'source.axiom'))).toString(),'source');
    assert.equal((await readFile(path.join(parent,'copy.axiom'))).toString(),'copy');
    const files=await authorizeProjectDirectory(parent);
    await assert.rejects(files.create('copy.axiom',Uint8Array.of(1)),/PROJECT_FILE_EXISTS/);
  } finally {await rm(parent,{recursive:true,force:true});}
});

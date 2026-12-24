import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdtemp,mkdir,readFile,rename,rm,symlink,writeFile} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {authorizeProjectDirectory} from '../../sdk/native/node/project-files.mjs';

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

import test from 'node:test';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdtemp, readFile, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {twoStep} from '../../skills/axiom-scene/templates/two-step.mjs';

test('W6 CLI applies parameterized templates in a real Runtime and renders them', async () => {
  const cli=process.env.AXIOM_W9_CLI;
  assert(cli, 'set AXIOM_W9_CLI to the matching SDK-backed W6 CLI');
  const dir=await mkdtemp(path.join(tmpdir(),'axiom-w9-'));
  const run=(...args)=>JSON.parse(execFileSync(cli,args,{encoding:'utf8'}));
  try {
    for (const [style,first,second] of [['calm','Discover','Deliver'],['warm','Sketch','Review']]) {
      const patch=path.join(dir,style+'-patch.json'),empty=path.join(dir,style+'-empty.json');
      const scene=path.join(dir,style+'.axiom.json'),png=path.join(dir,style+'.png');
      execFileSync(process.execPath,[fileURLToPath(new URL('../../skills/axiom-scene/templates/two-step.mjs',import.meta.url)),style,first,second,patch]);
      assert.equal(run('scene','new','--output',empty).ok,true);
      assert.equal(run('scene','patch',empty,'--changes',patch,'--output',scene).ok,true);
      const objects=run('scene','query',scene).objects;
      assert.deepEqual(objects.filter(o=>o.kind==='text').map(o=>o.content),[first,second]);
      assert.equal(objects.length,5);
      assert.deepEqual(objects[0].style.fill,style==='calm'?[0.87,0.93,1,1]:[1,0.91,0.75,1]);
      assert.deepEqual(objects[4].start,{objectId:objects[0].id,port:2});
      assert.deepEqual(objects[4].end,{objectId:objects[1].id,port:4});
      assert.equal(run('scene','render',scene,'--bounds','0,0,460,190','--output',png).ok,true);
      assert.deepEqual((await readFile(png)).subarray(0,8),Buffer.from('89504e470d0a1a0a','hex'));
      assert.throws(()=>run('scene','patch',empty,'--changes',patch,'--output',scene));
    }
    assert.throws(()=>twoStep({style:'missing',first:'One',second:'Two'}));
    assert.throws(()=>twoStep({style:'calm',first:'A'.repeat(13),second:'Two'}));
  } finally { await rm(dir,{recursive:true,force:true}); }
});

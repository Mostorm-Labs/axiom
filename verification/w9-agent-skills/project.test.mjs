import test from 'node:test';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {copyFile, mkdtemp, readFile, realpath, rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';

test('W6 project CLI saves an external project as a new file and reopens it', {timeout:180000}, async () => {
  const cli=process.env.AXIOM_W9_CLI, sdk=process.env.AXIOM_W9_NATIVE_SDK;
  assert(cli && sdk,'set AXIOM_W9_CLI and AXIOM_W9_NATIVE_SDK');
  const dir=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w9-project-')));
  const library=path.join(sdk,'lib/axiom.framework/axiom');
  const local=p=>fileURLToPath(new URL(p,import.meta.url));
  const env={...process.env,AXIOM_CLI_PROJECT_HELPER:local('../../tools/axiom-cli/project.mjs')};
  let host,controller;
  try {
    await copyFile(local('../w6-project/fixtures/axis-web.axiom'),path.join(dir,'source.axiom'));
    const original=await readFile(path.join(dir,'source.axiom'));
    const base=['--directory',dir,'--input','source.axiom','--library',library,'--resource',local('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf')];
    const shape={objectId:'cccccccccccccccccccccccccccccccd',kind:'rectangle',bounds:{x:45,y:50,width:35,height:25}};
    const call=(...args)=>JSON.parse(execFileSync(cli,['project',...args],{env,encoding:'utf8'}));
    assert.equal(call('add-shape',...base,'--shape',JSON.stringify(shape),'--output','copy.axiom').result.objectId,shape.objectId);
    assert.deepEqual(await readFile(path.join(dir,'source.axiom')),original);
    host=await createHeadlessHost({library});
    controller=(await openProjectBundle(host,new Uint8Array(await readFile(path.join(dir,'copy.axiom'))))).controller;
    assert.equal((await controller.readShape(shape.objectId)).id,shape.objectId);
    assert.equal((await controller.resources.list()).entries.length,3);
  } finally {
    if(controller) await controller.close();
    if(host) await host.close();
    await rm(dir,{recursive:true,force:true});
  }
});

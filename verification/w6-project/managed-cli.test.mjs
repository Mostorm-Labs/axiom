import test from 'node:test';
import assert from 'node:assert/strict';
import {execFile} from 'node:child_process';
import {promisify} from 'node:util';
import {copyFile,mkdtemp,mkdir,readFile,realpath,rm} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK,sample=process.env.AXIOM_W6_PROJECT_SAMPLE,binary=process.env.AXIOM_W6_CLI;
test('C++ source-profile CLI imports and saves only an explicitly managed copy', {skip:(!sdk||!sample||!binary)&&'set W6 Native SDK, project sample and CLI',timeout:180000},async()=>{
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-managed-cli-'))),store=path.join(directory,'store');await mkdir(store,{mode:0o700});
  const library=path.join(sdk,'lib/axiom.framework/axiom'),helper=fileURLToPath(new URL('../../tools/axiom-cli/project.mjs',import.meta.url));
  const font=fileURLToPath(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url));
  const run=promisify(execFile),env={...process.env,AXIOM_CLI_PROJECT_HELPER:helper};let host,controller;
  try {
    await copyFile(sample,path.join(directory,'source.axiom'));const original=await readFile(path.join(directory,'source.axiom'));
    const call=async(args)=>JSON.parse((await run(binary,['project',...args],{env})).stdout);
    const imported=await call(['managed-import','--directory',directory,'--input','source.axiom','--library',library,'--store',store,'--resource',font]);
    assert(!('lease' in imported.managed));
    const base=['--store',store,'--library',library,'--document',imported.managed.documentId],shape={objectId:'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc',kind:'rectangle',bounds:{x:40,y:40,width:30,height:20}};
    const saved=await call(['managed-add-shape',...base,'--expected',JSON.stringify(imported.managed),'--shape',JSON.stringify(shape)]);
    const bytes=await readFile(path.join(store,'project.axiom'));
    await assert.rejects(run(binary,['project','managed-add-shape',...base,'--expected',JSON.stringify(imported.managed),'--shape',JSON.stringify(shape)],{env}),error=>/MANAGED_VERSION_CONFLICT/.test(error.stderr));
    assert.deepEqual(await readFile(path.join(store,'project.axiom')),bytes);
    const inspected=await call(['managed-inspect',...base]);assert.deepEqual(inspected.managed,saved.managed);assert.equal(inspected.index.objects.length,3);assert.equal(inspected.resources.length,3);
    assert.deepEqual(await readFile(path.join(directory,'source.axiom')),original);
    host=await createHeadlessHost({library});controller=(await openProjectBundle(host,new Uint8Array(bytes))).controller;
    assert.equal((await controller.readState()).objects,3);assert.equal((await controller.readShape(shape.objectId)).id,shape.objectId);
  } finally {if(controller)await controller.close();if(host)await host.close();await rm(directory,{recursive:true,force:true});}
});

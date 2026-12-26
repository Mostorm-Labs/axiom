// Generate a small real AXMB fixture from the installed old SDK. This uses
// the application's project adapter; it is not a public SDK entry point.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {realpath,writeFile} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';
const [consumerArg,sdkArg,outputArg]=process.argv.slice(2);
if(!outputArg)throw Error('usage: create-old-fixture.mjs OLD_CONSUMER OLD_SDK NEW_OUTPUT');
const consumer=await realpath(consumerArg),sdk=await realpath(sdkArg),output=path.resolve(outputArg);
const nodeRoot=path.join(consumer,'node_modules/@mostorm/axiom-headless-local/sdk/native/node');
const {createHeadlessHost}=await import(pathToFileURL(path.join(nodeRoot,'controller.mjs')));
const {captureProjectBundle}=await import(pathToFileURL(path.join(nodeRoot,'project-bundle.mjs')));
const documentId='1234567890abcdef1234567890abcdef';
const host=await createHeadlessHost({library:path.join(sdk,process.platform==='win32'?'bin/axiom.dll':'lib/axiom.framework/axiom')});let controller;
try {
  controller=await host.open({documentId,permission:'localSingleUser'});
  const info=await controller.readBuildInfo();assert.equal(info.sourceRevision,'e9c8bfa4af681ff7f34978ee4f5573715bd18e85');assert.equal(info.sdkVersion,'2.10.0.0');assert.equal(info.dirty,false);
  const bytes=await captureProjectBundle(controller,documentId,'1');
  assert.equal(Buffer.from(bytes.subarray(0,4)).toString(),'AXMB');
  await writeFile(output,bytes,{flag:'wx'});
  console.log(JSON.stringify({sourceRevision:info.sourceRevision,sha256:createHash('sha256').update(bytes).digest('hex')}));
} finally {if(controller)await controller.close();await host.close();}

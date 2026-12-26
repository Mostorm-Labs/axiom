// Bind a W5-generated input to the committed synthetic W6 source and producer
// result, then independently inspect it through the installed Native Runtime.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFile,realpath} from 'node:fs/promises';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const [consumerArg,sdkArg,fixtureArg,generatedArg,producerArg,windowsRevision]=process.argv.slice(2);
const windows=process.platform==='win32';
const expected=windows?windowsRevision:'099372fee96a421a025acc50fbe95712770a3edb';
assert.match(expected,/^[a-f0-9]{40}$/);
if(!producerArg)throw Error('usage: verify-fresh-input.mjs CONSUMER SDK FIXTURE GENERATED PRODUCER_JSON');
const consumer=await realpath(consumerArg),sdk=await realpath(sdkArg);
const fixture=await readFile(fixtureArg),generated=await readFile(generatedArg),producer=JSON.parse(await readFile(producerArg,'utf8'));
const sha=b=>createHash('sha256').update(b).digest('hex');
const sourceSha='65e2261dd6565641eaca58964f98724641e6dc97697469e5e1b93ef9fab44a6b';
assert.equal(sha(fixture),sourceSha);assert.equal(producer.sourceHash,sourceSha);
assert.deepEqual(producer.phases.map(p=>p.label),['old','new','rollback']);
assert.deepEqual(producer.phases.map(p=>[p.before,p.after]),[[2,3],[3,4],[4,5]]);
assert.equal(sha(generated),producer.phases[1].outputSha256);
const root=path.join(consumer,'node_modules/@mostorm/axiom-headless-local/sdk/native/node');
const {createHeadlessHost}=await import(pathToFileURL(path.join(root,'controller.mjs')));
const {openProjectBundle,decodeProjectBundle}=await import(pathToFileURL(path.join(root,'project-bundle.mjs')));
const font=await readFile(path.join(consumer,'node_modules/@mostorm/axiom-headless-local/assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf'));
assert.equal(sha(font),'2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b');
const sourceBundle=await decodeProjectBundle(new Uint8Array(fixture)),newBundle=await decodeProjectBundle(new Uint8Array(generated));
assert.equal(sourceBundle.manifest.documentId,'481914a27d4e4ea882028dd146bd0123');
assert.equal(newBundle.manifest.documentId,sourceBundle.manifest.documentId);
for(const [key,bytes] of sourceBundle.blobs)assert.deepEqual(newBundle.blobs.get(key),bytes);
const expectedBlobs=['sha256:2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b',
  'sha256:574ab04d4598e048edf2c4f579664ff9865a8db729fd0db01a774cc9e9b38247',
  'sha256:dc57afaaae6b549662646ed700ead425358d30c5eff61a6b3368eea2b33fe0c9'];
assert.deepEqual([...newBundle.blobs.keys()].sort(),expectedBlobs);
const library=path.join(sdk,windows?'bin/axiom.dll':'lib/axiom.framework/axiom');
async function inspect(bytes,resolveResource) {
  const host=await createHeadlessHost({library});let controller;
  try {
    controller=(await openProjectBundle(host,new Uint8Array(bytes),{resolveResource})).controller;
    const info=await controller.readBuildInfo();assert.equal(info.sourceRevision,expected);assert.equal(info.dirty,false);
    if(windows){assert.equal(info.sdkVersion,'2.11.0.0');assert.equal(info.platform,'windows');}
    const state=await controller.readState(),objects=await controller.queryObjects(),resources=await controller.resources.list();
    const shapes={};for(const obj of objects.objects.filter(o=>o.kind==='shape'))shapes[obj.objectId]=await controller.readShape(obj.objectId);
    const png=(await controller.exportImage({format:'png'})).bytes;
    return {documentId:state.documentId,objects:objects.objects,resources:resources.entries.map(({resourceId,kind,revision,byteLength,sha256})=>({resourceId,kind,revision,byteLength,sha256})),shapes,pngSha256:sha(png)};
  } finally {if(controller)await controller.close();await host.close();}
}
const prior=await inspect(fixture,async e=>e.resourceId==='0202fc00000000000000000000000000'?new Uint8Array(font):undefined);
const current=await inspect(generated);
assert.equal(prior.documentId,current.documentId);assert.equal(prior.objects.length,2);assert.equal(current.objects.length,4);
for(const obj of prior.objects)assert.deepEqual(current.objects.find(x=>x.objectId===obj.objectId),obj);
for(const [id,x] of [['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',90],['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbc',115]]) {
  const shape=current.shapes[id];assert(shape);assert.equal(shape.shape,'rectangle');assert.equal(shape.width,20);assert.equal(shape.height,20);
  assert.deepEqual(shape.transform,[1,0,0,1,x,40]);
}
const normalize=items=>items.map(({resourceId,kind,revision,byteLength,sha256})=>({resourceId,kind,revision,byteLength,sha256})).sort((a,b)=>a.resourceId.localeCompare(b.resourceId));
assert.deepEqual(normalize(current.resources),normalize(prior.resources));
assert.notEqual(current.pngSha256,prior.pngSha256);
console.log(JSON.stringify({sourceSha256:sourceSha,inputSha256:producer.phases[1].outputSha256,documentId:current.documentId,
  revision:newBundle.manifest.documentRevision,objects:current.objects,shapes:current.shapes,resources:normalize(current.resources),
  blobHashes:expectedBlobs,pngSha256:current.pngSha256,sourcePngSha256:prior.pngSha256}));

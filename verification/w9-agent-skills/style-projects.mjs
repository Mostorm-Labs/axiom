// An explicit, single-writer source-profile verification consumer of W6.
// The output directory must not exist; all project publications use W6's
// authorized directory/no-replace adapter. It is not an editing executor.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {mkdir, readFile, realpath, writeFile} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {captureProjectBundle, decodeProjectBundle, openProjectBundle} from '../../sdk/native/node/project-bundle.mjs';
import {authorizeProjectDirectory} from '../../sdk/native/node/project-files.mjs';

const cli=process.env.AXIOM_W9_CLI, sdk=process.env.AXIOM_W9_NATIVE_SDK;
if(!cli || !sdk || process.argv.length!==3) throw Error('Set AXIOM_W9_CLI and AXIOM_W9_NATIVE_SDK; pass one fresh output directory');
const dir=path.resolve(process.argv[2]);
await mkdir(dir); // Refuse an existing directory, including a symlink.
const directory=await realpath(dir), files=await authorizeProjectDirectory(directory);
const library=path.join(sdk,'lib/axiom.framework/axiom');
const sdkManifest=JSON.parse(await readFile(path.join(sdk,'native-manifest.json'),'utf8'));
const revision=execFileSync('git',['rev-parse','HEAD'],{encoding:'utf8'}).trim();
assert.equal(sdkManifest.source_revision,revision,'matching Native SDK revision');
assert.equal(sdkManifest.dirty,false,'clean Native SDK');
const generator=fileURLToPath(new URL('../../skills/axiom-scene/templates/two-step.mjs',import.meta.url));
const hash=b=>createHash('sha256').update(b).digest('hex');
const file=n=>path.join(directory,n);
const call=(...args)=>JSON.parse(execFileSync(cli,args,{encoding:'utf8'}));
const resourceSummary=c=>c.entries.map(({resourceId,sha256,byteLength})=>({resourceId,sha256,byteLength})).sort((a,b)=>a.resourceId.localeCompare(b.resourceId));
const pngOptions={format:'png',bounds:[0,0,460,190],background:[1,1,1,1],padding:0};
// Synthetic 1x1 PNG already used by the W5 resource roundtrip test.
const imageBytes=Uint8Array.from([137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130]);
const stable=({generation,...rest})=>rest;
async function readKnown(c) {
  const objects=(await c.queryObjects()).objects;
  return {
    visible:objects.map(({objectId,kind,transform,bounds})=>({objectId,kind,transform,bounds})),
    shapes:await Promise.all(['1','2'].map(async n=>stable(await c.readShape(n.padStart(32,'0'))))),
    texts:await Promise.all(['3','4'].map(async n=>stable(await c.readPlainText(n.padStart(32,'0'))))),
    connector:stable(await c.readSimpleConnector('5'.padStart(32,'0'))),
  };
}
const summary=[];

for (const [style,first,second,changed,documentId] of [
  ['calm','Discover','Deliver','Explore','19000000000000000000000000000001'],
  ['warm','Sketch','Review','Plan','19000000000000000000000000000002'],
]) {
  const patch=file(style+'-patch.json'), empty=file(style+'-empty.axiom.json'), source=file(style+'-source.axiom.json');
  execFileSync(process.execPath,[generator,style,first,second,patch]);
  call('scene','new','--output',empty);
  call('scene','patch',empty,'--changes',patch,'--output',source);
  const sourceBytes=await readFile(source), sourceHash=hash(sourceBytes), scene=JSON.parse(sourceBytes);
  let host,controller;
  try {
    host=await createHeadlessHost({library});
    controller=await host.open({documentId,permission:'localSingleUser'});
    const basis=await controller.readSceneBasis();
    const result=await controller.importSceneJson(scene,{basis});
    assert.equal(result.status,'applied'); assert.equal(result.results.length,5);
    assert.deepEqual(result.results.map(({id,status})=>({id,status})),
      scene.objects.map(({id})=>({id,status:'applied'})));
    assert(result.results.every(item=>item.commit?.operationId));
    const committed=(await controller.exportSceneJson()).scene;
    assert.equal(committed.objects.length,5);
    assert.deepEqual(committed.objects.map(({id,kind})=>({id,kind})),scene.objects.map(({id,kind})=>({id,kind})));
    for (let n=0;n<2;n++) {
      assert.deepEqual(committed.objects[n].style.fill,scene.objects[n].style.fill.map(Math.fround));
      assert.deepEqual(committed.objects[n].style.stroke,scene.objects[n].style.stroke.map(Math.fround));
      assert.deepEqual(committed.objects[n].transform,scene.objects[n].transform);
    }
    assert.deepEqual(committed.objects.filter(o=>o.kind==='text').map(o=>o.content),[first,second]);
    assert.deepEqual(committed.objects[4].start,scene.objects[4].start);
    assert.deepEqual(committed.objects[4].end,scene.objects[4].end);
    const resources=resourceSummary(await controller.resources.list());
    const preview=await controller.exportImage(pngOptions);
    assert.equal(preview.mimeType,'image/png');
    const initial=await captureProjectBundle(controller,documentId,'1');
    assert.equal(Buffer.from(initial.subarray(0,4)).toString('ascii'),'AXMB');
    const bundle=await decodeProjectBundle(initial);
    for (const resource of resources) assert(bundle.blobs.has(resource.sha256));
    await files.create(style+'.axiom',initial);
    await assert.rejects(files.create(style+'.axiom',initial),/PROJECT_FILE_EXISTS/);
    await controller.close();controller=undefined;await host.close();host=undefined;

    host=await createHeadlessHost({library});
    controller=(await openProjectBundle(host,(await files.read(style+'.axiom')).bytes)).controller;
    const reopened=await controller.exportSceneJson();
    assert.deepEqual(reopened.scene,committed); // Includes IDs, transforms, styles, labels and bindings.
    assert.deepEqual(resourceSummary(await controller.resources.list()),resources);
    const reopenedPreview=await controller.exportImage(pngOptions);
    assert.equal(hash(reopenedPreview.bytes),hash(preview.bytes));
    await writeFile(file(style+'-reopened.png'),reopenedPreview.bytes,{flag:'wx'});

    const before=reopened.scene.objects.find(o=>o.kind==='text' && o.content===first);
    assert(before);
    const after={...before,content:changed};
    const edit=await controller.applyScenePatch([{action:'update',before,after}],{basis:reopened.basis});
    assert.equal(edit.status,'applied');
    const edited=(await controller.exportSceneJson()).scene;
    assert.deepEqual(edited.objects,committed.objects.map(o=>o.id===before.id?after:o));
    const editedPreview=await controller.exportImage(pngOptions);
    assert.notEqual(hash(editedPreview.bytes),hash(reopenedPreview.bytes));
    const editedProject=await captureProjectBundle(controller,documentId,'2',bundle);
    await files.create(style+'-edited.axiom',editedProject);
    await writeFile(file(style+'-edited.png'),editedPreview.bytes,{flag:'wx'});
    await controller.close();controller=undefined;await host.close();host=undefined;

    host=await createHeadlessHost({library});
    controller=(await openProjectBundle(host,(await files.read(style+'-edited.axiom')).bytes)).controller;
    assert.deepEqual((await controller.exportSceneJson()).scene,edited);
    assert.deepEqual(resourceSummary(await controller.resources.list()),resources);
    assert.equal(hash((await controller.exportImage(pngOptions)).bytes),hash(editedPreview.bytes));

    // Exercise a real, referenced non-embedded resource in the same styled
    // document. With an image it is no longer representable as Scene JSON, so
    // inspect known objects individually rather than exporting a partial scene.
    const image=await controller.importImage(imageBytes,'image/png');
    const selected=await controller.readSelectedImage();
    assert.equal(selected.objectId,image.objectId);
    const withResource=resourceSummary(await controller.resources.list());
    assert.equal(withResource.length,1);
    assert.equal(withResource[0].resourceId,selected.content.resourceId);
    assert.equal(withResource[0].sha256,'sha256:'+hash(imageBytes));
    const known=await readKnown(controller);
    assert.equal(known.visible.length,6);
    assert(known.visible.some(o=>o.objectId===image.objectId && o.kind==='image'));
    await assert.rejects(controller.exportSceneJson());
    const resourcePreview=await controller.exportImage({...pngOptions,bounds:[0,0,460,300]});
    const resourceProject=await captureProjectBundle(controller,documentId,'3',bundle);
    const resourceBundle=await decodeProjectBundle(resourceProject);
    assert.deepEqual(resourceBundle.blobs.get(withResource[0].sha256),imageBytes);
    await files.create(style+'-resource.axiom',resourceProject);
    await controller.close();controller=undefined;await host.close();host=undefined;
    host=await createHeadlessHost({library});
    controller=(await openProjectBundle(host,(await files.read(style+'-resource.axiom')).bytes)).controller;
    assert.deepEqual(await readKnown(controller),known);
    assert.deepEqual(resourceSummary(await controller.resources.list()),withResource);
    const token=await controller.resources.token(withResource[0].resourceId);
    assert.deepEqual(await controller.resources.readBytes(token),imageBytes);
    assert.equal(hash((await controller.exportImage({...pngOptions,bounds:[0,0,460,300]})).bytes),hash(resourcePreview.bytes));
    await writeFile(file(style+'-resource.png'),resourcePreview.bytes,{flag:'wx'});
    const current=await controller.readState();
    const update=await controller.updateTextObject({objectId:'3'.padStart(32,'0'),content:first,generation:current.generation});
    assert.equal(update.changed,true);
    assert.equal((await controller.readPlainText('3'.padStart(32,'0'))).content,first);
    assert.deepEqual(resourceSummary(await controller.resources.list()),withResource);
    assert.equal(hash(await readFile(source)),sourceHash);
    assert.equal(hash((await files.read(style+'.axiom')).bytes),hash(initial));
    summary.push({style,sourceHash,projectHash:hash(initial),editedProjectHash:hash(editedProject),
      previewHash:hash(reopenedPreview.bytes),editedPreviewHash:hash(editedPreview.bytes),
      objects:committed.objects.map(({id,kind,content,fontId})=>({id,kind,content,fontId})),resources,
      blobHashes:bundle.manifest.blobs.map(b=>b.hash),labels:[first,second],editedLabel:changed,
      referencedImage:{objectId:image.objectId,resourceId:selected.content.resourceId,resources:withResource,
        projectHash:hash(resourceProject),previewHash:hash(resourcePreview.bytes)}});
  } finally {
    if(controller) await controller.close();
    if(host) await host.close();
  }
}
await writeFile(file('evidence.json'),JSON.stringify({sdkSource:revision,cases:summary},null,2)+'\n',{flag:'wx'});
console.log(JSON.stringify(summary,null,2));

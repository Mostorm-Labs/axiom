// Diagnostic harness, not the document editor. The scene is a temporary copy.
import { createRuntime } from './sdk/axiom.mjs'
const status = document.createElement('pre')
status.style.cssText = 'color:white;background:#222;margin:0;padding:8px;white-space:pre-wrap'
const mount = document.createElement('div')
mount.style.cssText = 'width:100%;height:650px;background:white'
document.body.append(status, mount)
try {
  const input = await (await fetch('./login.axiom.json')).json()
  const sdk = await createRuntime({ mount, documentId: '19500000000000000000000000000001', permission: 'localSingleUser' })
  const font = await sdk.fonts.load('noto-sans-latin')
  const defaults = sdk.text.readCreationDefaults()
  const build = sdk.readBuildInfo()
  if (input.objects.filter(o => o.kind === 'text').some(o => o.fontId !== font.fontId)) throw Error('font identity mismatch')
  const result = await sdk.importSceneJson(input, { basis: await sdk.readSceneBasis() })
  if (result.status !== 'applied') throw Error('import incomplete')
  await sdk.text.create(20, 240, 200)
  await sdk.text.replace('New text font probe')
  const interactiveFont = sdk.text.read().format.font
  await sdk.text.finish()
  await sdk.undo()
  const node = input.objects.filter(o => o.kind === 'shape')[2]
  const [label, editedLabel] = input.objects.filter(o => o.kind === 'text')
  await sdk.transformObjects({ objectIds: [node.id], matrix: [1, 0, 0, 1, 0, 30], generation: sdk.readState().generation })
  await sdk.undo()
  if ((await sdk.exportSceneJson()).scene.objects.find(o => o.id === node.id)?.transform[5] !== node.transform[5]) throw Error('undo mismatch')
  await sdk.redo()
  await sdk.text.edit(editedLabel.id)
  await sdk.text.selectAll()
  await sdk.text.replace('Identity verified')
  await sdk.text.finish()
  const after = { ...label, content: 'Credentials entered' }
  const patch = await sdk.applyScenePatch([{ action: 'update', before: label, after }], { basis: await sdk.readSceneBasis() })
  if (patch.status !== 'applied') throw Error('patch incomplete')
  const output = (await sdk.exportSceneJson()).scene
  if (output.objects.find(o => o.id === label.id)?.content !== after.content ||
      output.objects.find(o => o.id === editedLabel.id)?.content !== 'Identity verified' ||
      output.objects.find(o => o.id === editedLabel.id)?.fontId !== font.fontId ||
      output.objects.find(o => o.id === node.id)?.transform[5] !== node.transform[5] + 30) throw Error('edit mismatch')
  for (const connector of input.objects.filter(o => o.kind === 'connector')) {
    const actual = output.objects.find(o => o.id === connector.id)
    if (actual?.start.objectId !== connector.start.objectId || actual?.end.objectId !== connector.end.objectId) throw Error('binding mismatch')
  }
  await sdk.fitContent()
  await new Promise(resolve => setTimeout(resolve, 1000))
  status.textContent = `SDK frame probe passed: SDK ${build.sdkVersion} revision ${build.sourceRevision} dirty=${build.dirty}; imported font ${font.fontId}; interactive font ${interactiveFont}; defaults ${JSON.stringify(defaults)}. Imported ${result.results.length} objects, moved node, undo/redo, edited and patched text, retained bindings. This is not the Orca document editor or Axis.`
} catch (error) {
  status.textContent = `SDK frame probe failed: ${error?.stack ?? error}`
  console.error(error)
}
// Request the document only after the result is ready so plugin shot captures it.
await orca.document.get()

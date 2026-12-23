import { assert, mockEditorHost, test } from 'orca/testing'
import { decode, mergeScenes, openSession, type Scene } from './sync'

const scene = (a: string, b: string): Scene => ({ version: 1, objects: [{ id: 'a', text: a }, { id: 'b', text: b }] })
test('merges independent object changes', () => {
  const result = mergeScenes(scene('a', 'b'), scene('A', 'b'), scene('a', 'B'))
  assert.equal(result.ok, true)
  if (result.ok) assert.equal(JSON.stringify(result.scene), JSON.stringify(scene('A', 'B')))
})
test('preserves all versions on overlapping edits', () => {
  const base = scene('a', 'b'), outside = scene('A', 'b'), mine = scene('mine', 'b')
  const result = mergeScenes(base, outside, mine)
  assert.equal(result.ok, false)
  if (!result.ok) { assert.equal(result.base, base); assert.equal(result.outside, outside); assert.equal(result.mine, mine) }
})
test('refuses concurrent structural edits', () => {
  const base = scene('a', 'b'), outside = scene('A', 'b'), mine = scene('a', 'b')
  mine.objects.reverse()
  assert.equal(mergeScenes(base, outside, mine).ok, false)
})
test('conflicting host edits are not serialized over outside data', async () => {
  const base = scene('a', 'b'), mine = scene('mine', 'b'), outside = scene('outside', 'b')
  const host = mockEditorHost({ text: JSON.stringify(base) })
  const doc = await openSession()
  doc.change({ kind: 'scene', scene: mine })
  host.conflictNext(JSON.stringify(outside))
  try { await doc.flush() } catch { /* Conflict must not overwrite outside. */ }
  assert.equal(host.text, JSON.stringify(outside))
  assert.equal(doc.value.kind, 'conflict')
  doc.dispose(); host.dispose()
})
test('after a verified non-overlapping merge the host receives both edits once', async () => {
  const base = scene('a', 'b'), mine = scene('mine', 'b'), outside = scene('a', 'outside')
  const host = mockEditorHost({ text: JSON.stringify(base) })
  const doc = await openSession()
  let replacements = 0
  doc.onReplace(value => {
    replacements++
    if (value.kind !== 'conflict' || value.base.kind !== 'scene' || value.outside.kind !== 'scene' || value.mine.kind !== 'scene') return
    const result = mergeScenes(value.base.scene, value.outside.scene, value.mine.scene)
    if (result.ok) doc.change({ kind: 'scene', scene: result.scene })
  })
  doc.change({ kind: 'scene', scene: mine })
  host.conflictNext(JSON.stringify(outside))
  try { await doc.flush() } catch {}
  await doc.flush()
  assert.equal(JSON.stringify(JSON.parse(host.text!)), JSON.stringify(scene('mine', 'outside')))
  assert.equal(replacements, 1)
  assert.equal(host.edits.length, 2)
  doc.dispose(); host.dispose()
})
test('invalid outside content remains untouched on conflict', async () => {
  const host = mockEditorHost({ text: JSON.stringify(scene('a', 'b')) })
  const doc = await openSession()
  doc.change({ kind: 'scene', scene: scene('mine', 'b') })
  host.conflictNext('{broken')
  try { await doc.flush() } catch {}
  assert.equal(host.text, '{broken')
  assert.equal(doc.value.kind, 'conflict')
  doc.dispose(); host.dispose()
})
test('invalid JSON is retained verbatim for recovery', () => {
  const result = decode('{broken')
  assert.equal(result.kind, 'invalid')
  if (result.kind === 'invalid') assert.equal(result.raw, '{broken')
})
test('float32 normalization alone is not a concurrent edit', () => {
  const base: Scene = { version: 1, objects: [{ id: 'a', opacity: 0.9 }, { id: 'b', text: 'old' }] }
  const mine: Scene = { version: 1, objects: [{ id: 'a', opacity: Math.fround(0.9) }, { id: 'b', text: 'mine' }] }
  const outside: Scene = { version: 1, objects: [{ id: 'a', opacity: 0.8 }, { id: 'b', text: 'old' }] }
  assert.equal(mergeScenes(base, outside, mine).ok, true)
})
test('a differently formatted equivalent outside document reaches the session', async () => {
  const initial = scene('a', 'b')
  const host = mockEditorHost({ text: JSON.stringify(initial) })
  const doc = await openSession()
  let replacements = 0
  doc.onReplace(value => {
    replacements++
    assert.equal(value.kind, 'scene')
    if (value.kind === 'scene') assert.equal(JSON.stringify(value.scene), JSON.stringify(initial))
  })
  host.replace(JSON.stringify(initial, null, 2))
  await Promise.resolve()
  assert.equal(replacements, 1)
  assert.equal(host.edits.length, 0)
  doc.dispose(); host.dispose()
})

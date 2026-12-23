/** Conservative three-way merge. Conflicts retain all inputs for resolution.
 * The SDK must separately validate inputs and result, including references. */
export type Scene = { version: 1; objects: Array<{ id: string; [key: string]: unknown }> }
export type MergeResult = { ok: true; scene: Scene } | {
  ok: false; base: Scene; outside: Scene; mine: Scene; reason: string
}

export const same = (a: unknown, b: unknown): boolean => {
  if (a === b) return true
  // Scene geometry and appearance are represented by Runtime float32 values.
  if (typeof a === 'number' && typeof b === 'number' && Number.isFinite(a) && Number.isFinite(b))
    return Math.fround(a) === Math.fround(b)
  if (Array.isArray(a) && Array.isArray(b)) return a.length === b.length && a.every((v, i) => same(v, b[i]))
  if (!a || !b || typeof a !== 'object' || typeof b !== 'object' || Array.isArray(a) || Array.isArray(b)) return false
  const ak = Object.keys(a).sort(), bk = Object.keys(b).sort()
  return same(ak, bk) && ak.every(k => same((a as Record<string, unknown>)[k], (b as Record<string, unknown>)[k]))
}

export function mergeScenes(base: Scene, outside: Scene, mine: Scene): MergeResult {
  const conflict = (reason: string): MergeResult => ({ ok: false, base, outside, mine, reason })
  if ([base, outside, mine].some(s => !s || s.version !== 1 || !Array.isArray(s.objects) ||
    Object.keys(s).sort().join(',') !== 'objects,version' ||
    s.objects.some(o => !o || typeof o !== 'object' || typeof o.id !== 'string') ||
    new Set(s.objects.map(o => o.id)).size !== s.objects.length)) return conflict('invalid scene')
  if (same(base, mine)) return { ok: true, scene: outside }
  if (same(base, outside) || same(outside, mine)) return { ok: true, scene: mine }
  const ids = (s: Scene) => s.objects.map(o => o.id)
  if (!same(ids(base), ids(outside)) || !same(ids(base), ids(mine))) return conflict('concurrent structural change')
  const objects = base.objects.map((b, i) => {
    const o = outside.objects[i], m = mine.objects[i]
    if (same(b, m)) return o
    if (same(b, o) || same(o, m)) return m
    return null
  })
  if (objects.some(o => o === null)) return conflict('concurrent object change')
  return { ok: true, scene: { version: 1, objects: objects as Scene['objects'] } }
}

export type DocumentValue = { kind: 'scene'; scene: Scene; held?: boolean } | { kind: 'invalid'; raw: string; error: string } |
  { kind: 'conflict'; base: DocumentValue; outside: DocumentValue; mine: DocumentValue }

export function decode(text: string): DocumentValue {
  try {
    const value = JSON.parse(text)
    if (!value || value.version !== 1 || !Array.isArray(value.objects)) throw new Error('Expected Scene JSON v1')
    return { kind: 'scene', scene: value }
  } catch (error) { return { kind: 'invalid', raw: text, error: String(error) } }
}

export function encode(value: DocumentValue) {
  if (value.kind !== 'scene') throw new Error('Resolve the invalid document or conflict before saving')
  return { kind: 'text' as const, text: JSON.stringify(value.scene, null, 2) + (value.held ? '\n \n' : '\n') }
}

// Never serialize an unvalidated merge. The editor stages and validates it in
// an isolated Runtime before explicitly handing a scene back to the session.
export function mergeDocument(base: DocumentValue, outside: DocumentValue, mine: DocumentValue): DocumentValue {
  return { kind: 'conflict', base, outside, mine }
}

export function openSession() {
  if (!orca.document) throw new Error('This editor requires an Orca document')
  return orca.document.session<DocumentValue>({
    decode: content => content.kind === 'text' ? decode(content.text) : { kind: 'invalid', raw: '', error: 'Expected text' },
    encode,
    merge: mergeDocument,
  })
}

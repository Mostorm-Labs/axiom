import { createRuntime } from './sdk/axiom.mjs'
import { openSession, mergeScenes, same, type Scene, type DocumentValue } from './sync'

type Runtime = Awaited<ReturnType<typeof createRuntime>>
type Board = { runtime: Runtime; element: HTMLDivElement; enabled: boolean; scene: Scene }
const css = document.createElement('style')
css.textContent = `*{box-sizing:border-box}body{margin:0;font:13px system-ui;background:var(--orca-background,#202124);color:var(--orca-foreground,#eee)}
header{display:flex;gap:6px;align-items:center;padding:8px;flex-wrap:wrap}button{padding:5px 10px}#status{padding:0 10px 7px;white-space:pre-wrap}#view{position:relative;width:100%;height:calc(100vh - 95px);min-height:250px;background:white;overflow:hidden}
.board{position:absolute;inset:0;width:100%;height:100%}#veil{position:absolute;inset:0;display:none;background:transparent;z-index:10}#conflict{display:none;padding:10px;background:#783b15;color:white}textarea{width:100%;height:120px;font:12px monospace}`
document.head.append(css)
document.body.innerHTML = `<header><button id="select">Select</button><button id="text">Text</button><button id="undo">Undo</button><button id="redo">Redo</button><button id="fit">Fit</button></header><div id="status">Opening document…</div><div id="conflict"></div><div id="view"><div id="veil"></div></div>`
const view = document.querySelector<HTMLDivElement>('#view')!
const veil = document.querySelector<HTMLDivElement>('#veil')!
const status = document.querySelector<HTMLDivElement>('#status')!
const conflictView = document.querySelector<HTMLDivElement>('#conflict')!
let board: Board | undefined
let doc: Awaited<ReturnType<typeof openSession>>
let pending = false, blocked = false, exportBlocked = false, heldForText = false, busy = 0, serial = 0
let lastScene: Scene | undefined
let work: Promise<unknown> = Promise.resolve()
const say = (message: string) => { status.textContent = message }
const cover = () => { veil.style.display = busy || blocked || doc?.readOnly ? 'block' : 'none' }
const fail = (error: unknown) => {
  blocked = true; cover()
  say(`Cannot safely update this scene: ${String(error)}. The current canvas and host document have been kept; ${exportBlocked ? 'Undo the unsupported edit or copy the draft.' : 'copy the draft before resolving in Source.'}`)
  conflictView.style.display = 'block'
  const message = document.createElement('p'); message.textContent = 'Last representable local draft:'
  const draft = document.createElement('textarea'); draft.readOnly = true; draft.value = lastScene ? JSON.stringify(lastScene, null, 2) : ''
  conflictView.replaceChildren(message, draft)
}
function queue<T>(fn: () => Promise<T>): Promise<T> {
  busy++; cover()
  const result = work.then(fn)
  work = result.catch(() => {})
  void result.finally(() => { busy--; cover() }).catch(() => {})
  return result
}
const randomId = () => Array.from(crypto.getRandomValues(new Uint8Array(16)), x => x.toString(16).padStart(2, '0')).join('')

async function stage(scene: Scene): Promise<Board> {
  const element = document.createElement('div')
  element.className = 'board'; element.style.visibility = 'hidden'
  view.insertBefore(element, veil)
  const next = { element, enabled: false } as Board
  try {
    next.runtime = await createRuntime({ mount: element, documentId: randomId(), permission: 'localSingleUser',
      onOperation: () => {
        if (!next.enabled || next !== board) return
        pending = true
        // Text input can emit many commits. Keep typing responsive and retain a
        // dirty host marker; export after text focus leaves or before save.
        try { if (next.runtime.text.read().phase !== 0) return } catch { /* export will surface failures */ }
        void queue(async () => { await snapshot() }).catch(fail)
      },
      onError: error => { if (next.enabled) fail(error) },
    })
    const imported = await next.runtime.importSceneJson(scene, { basis: await next.runtime.readSceneBasis() })
    if (imported.status !== 'applied') throw new Error(`Import failed at ${imported.failed.index}: ${imported.failed.code} (${imported.failed.outcome})`)
    next.scene = (await next.runtime.exportSceneJson()).scene as Scene
    await next.runtime.selectTool('select')
    if (next.scene.objects.length) await next.runtime.fitContent()
    return next
  } catch (error) {
    if (next.runtime) await next.runtime.close().catch(() => {})
    element.remove()
    throw error
  }
}
async function replaceScene(scene: Scene) {
  const next = await stage(scene)
  const old = board
  if (old) old.enabled = false
  board = next; next.element.style.visibility = 'visible'; next.enabled = true
  lastScene = next.scene; pending = false; heldForText = false
  if (old) { old.element.remove(); await old.runtime.close().catch(() => {}) }
}
async function snapshot() {
  if (!board || !pending) return
  let exported: Scene
  try {
    exported = (await board.runtime.exportSceneJson()).scene as Scene
    // #194 export and import have different bounds. Validate the entire result
    // in an independent Runtime before allowing it to replace the host buffer.
    const checked = await stage(exported)
    try { await checked.runtime.close() } finally { checked.element.remove() }
  } catch (error) {
    exportBlocked = true
    // Mark the host buffer dirty without serializing the unsupported canvas.
    // editor.flush rejects until the user undoes it or resolves the conflict.
    if (lastScene && !doc.readOnly) doc.change({ kind: 'scene', scene: lastScene, held: true })
    throw error
  }
  pending = false
  if (exportBlocked || heldForText || !same(exported, lastScene)) {
    lastScene = exported
    doc.change({ kind: 'scene', scene: exported })
    heldForText = false
    say('Edited locally. Save with Cmd/Ctrl+S.')
  }
}
function presentConflict(value: DocumentValue, reason: string) {
  blocked = true; exportBlocked = false; cover(); conflictView.style.display = 'block'
  conflictView.replaceChildren()
  const heading = document.createElement('p')
  heading.textContent = `Document conflict or invalid data: ${reason}. No automatic overwrite was made. Copy the local draft below before resolving in Source.`
  const text = document.createElement('textarea')
  text.readOnly = true
  const draft = lastScene ?? (value.kind === 'conflict' && value.mine.kind === 'scene' ? value.mine.scene : undefined)
  text.value = draft ? JSON.stringify(draft, null, 2) : value.kind === 'invalid' ? value.raw : ''
  conflictView.append(heading, text)
  say('Saving is blocked until the conflict is resolved in Source or the file is reopened.')
}
async function applyReplacement(value: DocumentValue, ticket: number) {
  const before = lastScene
  if (board && await board.runtime.text.finish()) pending = true
  if (pending) await snapshot()
  // Orca can deliver a new version whose bytes differ but whose scene is the
  // same (for example, JSON reformatting). Reimporting that scene would reset
  // selection, view and undo even though there is no semantic replacement.
  // Conflicts still take the merge/validation/writeback path below.
  if (value.kind === 'scene' && board && lastScene && same(value.scene, lastScene)) return
  let scene: Scene | undefined
  if (value.kind === 'scene') {
    // An operation may have committed just before the outside update arrived.
    if (before && lastScene && !same(before, lastScene)) {
      const merged = mergeScenes(before, value.scene, lastScene)
      if (!merged.ok) return presentConflict({ kind: 'conflict', base: { kind: 'scene', scene: before }, outside: value, mine: { kind: 'scene', scene: lastScene } }, merged.reason)
      scene = merged.scene
    } else scene = value.scene
  } else if (value.kind === 'conflict' && value.base.kind === 'scene' && value.outside.kind === 'scene' && value.mine.kind === 'scene') {
    const merged = mergeScenes(value.base.scene, value.outside.scene, lastScene ?? value.mine.scene)
    if (!merged.ok) return presentConflict(value, merged.reason)
    scene = merged.scene
  } else return presentConflict(value, value.kind === 'invalid' ? value.error : 'Both sides require manual resolution')
  const next = await stage(scene)
  if (ticket !== serial || blocked) { await next.runtime.close().catch(() => {}); next.element.remove(); return }
  const old = board; if (old) old.enabled = false
  board = next; next.element.style.visibility = 'visible'; next.enabled = true
  lastScene = next.scene; pending = false; heldForText = false; blocked = false; exportBlocked = false; conflictView.style.display = 'none'; cover()
  if (old) { old.element.remove(); await old.runtime.close().catch(() => {}) }
  // A merge is sent only after the SDK accepted and re-exported the entire scene.
  if (value.kind === 'conflict' || (value.kind === 'scene' && !same(scene, value.scene))) doc.change({ kind: 'scene', scene: next.scene })
  say(doc.readOnly ? 'Read-only document.' : 'Scene ready. Select objects to move them; double-click text to edit.')
}

// This listener also commits an active text session before Orca saves the buffer.
orca.on('editor.flush', () => queue(async () => {
  if (blocked) throw new Error('Scene has an unresolved conflict or unsupported content')
  if (board) { if (await board.runtime.text.finish() || heldForText) pending = true; await snapshot() }
  await doc.flush()
}))
doc = await openSession()
doc.onReplace(value => {
  const ticket = ++serial
  if (blocked) { presentConflict(value, 'The local canvas has an unresolved error'); return }
  void queue(() => applyReplacement(value, ticket)).catch(fail)
})
orca.document!.onDidChange(next => { cover(); if (next.readOnly) say('Read-only document.') })
for (const [id, command] of Object.entries({
  select: (r: Runtime) => r.selectTool('select'), text: (r: Runtime) => r.selectTool('text'),
  undo: (r: Runtime) => r.undo(), redo: (r: Runtime) => r.redo(), fit: (r: Runtime) => r.fitContent(),
})) document.getElementById(id)!.addEventListener('click', () => {
  if (!board || doc.readOnly || busy || (blocked && !(exportBlocked && id === 'undo'))) return
  void queue(async () => {
    if (id === 'fit' && !lastScene?.objects.length) return
    if (id === 'undo' && !exportBlocked) {
      if (heldForText) { await board!.runtime.text.finish(); pending = true; await snapshot() }
      // The additive import itself is in Runtime history; never undo below the
      // scene that was opened or last replaced from the host.
      if (same(lastScene, board!.scene)) { say('Nothing to undo in this editor session.'); return }
    }
    await command(board!.runtime)
    if (blocked && exportBlocked && id === 'undo') {
      pending = true; await snapshot(); blocked = false; exportBlocked = false; conflictView.style.display = 'none'; cover()
    }
  }).catch(fail)
})
document.addEventListener('keydown', event => {
  const allowedShortcut = (event.metaKey || event.ctrlKey) && ['s', 'c'].includes(event.key.toLowerCase())
  if ((busy || blocked || doc?.readOnly) && !allowedShortcut) { event.preventDefault(); event.stopImmediatePropagation() }
}, true)
for (const name of ['beforeinput', 'paste', 'drop']) document.addEventListener(name, event => {
  if (busy || blocked || doc?.readOnly) { event.preventDefault(); event.stopImmediatePropagation() }
  else if (name === 'beforeinput' && board && lastScene && !heldForText) {
    // Orca must know there is a draft even before the text session commits.
    heldForText = true
    doc.change({ kind: 'scene', scene: lastScene, held: true })
  }
}, true)
document.addEventListener('focusout', event => {
  if (event.target instanceof HTMLElement && event.target.id.endsWith('-ime') && pending && !blocked)
    void queue(async () => { await snapshot() }).catch(fail)
}, true)
document.addEventListener('keydown', event => {
  if (!(event.metaKey || event.ctrlKey) || event.key.toLowerCase() !== 'z') return
  event.preventDefault(); document.getElementById(event.shiftKey ? 'redo' : 'undo')!.click()
})
if (doc.value.kind === 'scene') {
  try { await queue(() => replaceScene((doc.value as Extract<DocumentValue, {kind:'scene'}>).scene)); say(doc.readOnly ? 'Read-only document.' : 'Scene ready. Select objects to move them; double-click text to edit.') }
  catch (error) { fail(error) }
} else presentConflict(doc.value, doc.value.kind === 'invalid' ? doc.value.error : 'Conflict')

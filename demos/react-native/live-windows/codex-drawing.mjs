import {createMountedLocalLive} from './mounted-local.mjs';

const mountKeys = ['runtimeEpoch', 'viewId', 'viewEpoch', 'attachmentEpoch'];
export const promptLimit = 1000;

function sameMount(first, second) {
  return second?.surface?.available === true && first.documentId === second.documentId &&
    mountKeys.every(key => typeof first.target?.[key] === 'string' && first.target[key] === second.target?.[key]);
}

function instructions(text, {camera, surface}) {
  const {x, y, scale} = camera;
  const view = [(-x) / scale, (-y) / scale, (surface.width - x) / scale, (surface.height - y) / scale];
  return `Draw the request directly on the single authorized Axiom Live canvas. Use only the axiom_live MCP tools.
Call live_targets, live_select, then live_read. Make several meaningful visual batches with live_patch or live_patch_atomic.
Read again for the complete fresh basis before each write. Keep existing work unless the request asks to edit it.
Inspect receipts. If a commit is unknown, stop and report it without replaying. Read the canvas again after the last write to verify the drawing.
The visible bounds [left, top, right, bottom] in document units are ${JSON.stringify(view.map(Math.round))}.
Use editable Scene JSON v1 objects. Each entry in the changes array is a JSON string encoding one ScenePatch object.
For a shape addition encode {action:"add",after:{id,kind:"shape",shape,transform,width,height,style}} as JSON with quoted keys.
IDs are unique nonzero 32-digit lowercase hex strings. Shape is rectangle, ellipse, triangle, diamond or parallelogram.
Use translation [1,0,0,1,x,y]. Style has fill and stroke RGBA arrays (0–1), fillEnabled, strokeEnabled, positive strokeWidth and opacity (0–1).
For freeform details live_patch also supports editable roundStroke additions: {id,kind:"roundStroke",transform,brush,seed,knots}.
Brush fields are size, color (RGBA), opacity, roundMode:1 and pressureSource:1. Seed is a decimal uint64 string. Knots are [x,y,effectivePressureUint16].

Drawing request:
${text}`;
}

function errorStatus(error) {
  const message = typeof error === 'string' ? error : error?.message;
  if (message === 'CODEX_NOT_FOUND' || message === 'CODEX_SIGN_IN_REQUIRED') return 'codex';
  if (message === 'CODEX_LIVE_UNAVAILABLE') return 'unavailable';
  if (message === 'CODEX_BUSY') return 'busy';
  return 'failed';
}

export function createCodexDrawing({controller, native, isCurrent, onState, mountLive = createMountedLocalLive}) {
  let active;
  const finish = (turn, status) => {
    if (active !== turn) return;
    active = undefined;
    clearTimeout(turn.disconnect);
    turn.live?.revoke();
    if (turn.id) native.stopPrompt(turn.id);
    onState(status);
  };
  const cancel = () => { if (active) finish(active, 'stopped'); };

  const send = async value => {
    if (active || !value.trim() || value.length > promptLimit || !isCurrent()) return;
    const turn = {commits: false, uncertain: false, disconnected: false};
    active = turn;
    onState('starting');
    const current = () => active === turn && isCurrent();
    const allowed = () => current() && !turn.disconnected;
    const guard = () => { if (!allowed()) throw new Error('LIVE_BOARD_UNAVAILABLE'); };
    try {
      const mount = await controller.readState();
      if (!sameMount(mount, mount)) throw new Error('LIVE_BOARD_UNAVAILABLE');
      guard();
      const id = await native.newId();
      guard();
      turn.id = id;
      const port = await native.startPrompt(id, instructions(value, mount));
      guard();
      const readState = async () => {
        guard();
        const state = await controller.readState();
        guard();
        if (!sameMount(mount, state)) throw new Error('LIVE_BOARD_UNAVAILABLE');
        return state;
      };
      const scoped = Object.create(controller);
      Object.defineProperty(scoped, 'readState', {value: readState});
      for (const method of ['applyScenePatch', 'applyScenePatchAtomic']) {
        if (typeof controller[method] !== 'function') continue;
        Object.defineProperty(scoped, method, {value: async (...args) => {
          guard();
          const receipt = await controller[method](...args);
          if (active === turn) {
            turn.commits ||= receipt.results.some(item => item.status === 'applied');
            turn.uncertain ||= receipt.failed?.outcome === 'unknown';
            turn.partial = receipt.status === 'failed';
          }
          return receipt;
        }});
      }
      turn.live = mountLive({port, controller: scoped, isCurrent: allowed, native: {
        newId: () => native.newId(),
        readLocalCredential: () => native.readPromptCredential(id),
        openLocal: token => native.openPrompt(token, id),
        receive: token => native.receive(token),
        send: (token, frame) => native.send(token, frame),
        close: token => native.close(token),
      }, onState: state => {
        if (!current()) return;
        if (state === 'connected') onState('drawing');
        if (state === 'disconnected') {
          turn.disconnected = true;
          // The MCP stream also closes as Codex exits normally. The Live grant
          // is already fenced; briefly allow the process exit to report itself.
          turn.disconnect = setTimeout(() => finish(turn, turn.commits || turn.uncertain ? 'partial' : 'failed'), 5000);
        }
      }});
      await turn.live.grant();
      const result = await native.waitPrompt(id);
      if (current()) {
        if (turn.uncertain || turn.partial || (turn.commits && result !== 'done')) finish(turn, 'partial');
        else if (result !== 'done') finish(turn, errorStatus(result));
        else finish(turn, turn.commits ? 'done' : 'noChanges');
      }
    } catch (error) {
      if (current()) finish(turn, turn.commits || turn.uncertain ? 'partial' : errorStatus(error));
    } finally {
      if (active === turn) finish(turn, 'stopped');
    }
  };

  return Object.freeze({send, cancel});
}

import {randomUUID} from 'node:crypto';
import {setTimeout as sleep} from 'node:timers/promises';
import {isDeepStrictEqual} from 'node:util';
import {shapeLanding} from './draw-landing.mjs';

export const maxSlowShapes = 512;
// The P0 Agent admits 120 requests in ten seconds. Allow headroom for the
// initial/final reads and other Live calls in addition to two RPCs per shape.
export const minSlowDelay = 200;
export const maxSlowDelay = 1000;

const shapeKinds = new Set(['rectangle', 'ellipse', 'triangle', 'diamond', 'parallelogram']);
const translation = [1, 0, 0, 1];
const hasKeys = (value, keys) => value && typeof value === 'object' && !Array.isArray(value) &&
  Object.keys(value).length === keys.length && keys.every(key => Object.hasOwn(value, key));
const between = (n, min, max) => typeof n === 'number' && Number.isFinite(n) && n >= min && n <= max;
const channels = value => Array.isArray(value) && value.length === 4 && value.every(n => between(n, 0, 1));
const failure = code => new Error(code);
const errors = new Set([
  'LIVE_DRAW_CANCELLED', 'LIVE_DRAW_CONFLICT', 'LIVE_DRAW_INVALID_READ', 'LIVE_LIMIT_EXCEEDED',
  'LIVE_BUSY_NOT_DISPATCHED', 'LIVE_BASIS_MISMATCH_NOT_DISPATCHED', 'LIVE_READ_REQUIRED_NOT_DISPATCHED',
  'LIVE_TARGET_UNAVAILABLE', 'LIVE_CAPABILITY_UNSUPPORTED', 'LIVE_ACCESS_DENIED', 'LIVE_AGENT_ERROR',
  'LIVE_TIMEOUT', 'LIVE_WRITE_OUTCOME_UNKNOWN',
]);

export function validSlowDelay(delayMs) {
  return Number.isInteger(delayMs) && between(delayMs, minSlowDelay, maxSlowDelay);
}

// Preflight the complete Demo input before any commit. The native Controller
// still validates and applies each edit on the mounted board.
function decodeNewShapes(values) {
  if (!Array.isArray(values) || !values.length || values.length > maxSlowShapes) throw failure('LIVE_ARGUMENTS_INVALID');
  const ids = new Set();
  try {
    return values.map(value => {
      if (typeof value !== 'string' || value.length > 2048) throw failure('LIVE_ARGUMENTS_INVALID');
      const patch = JSON.parse(value);
      if (!hasKeys(patch, ['action', 'after']) || patch.action !== 'add') throw failure('LIVE_ARGUMENTS_INVALID');
      const shape = patch.after;
      if (!hasKeys(shape, ['id', 'kind', 'shape', 'width', 'height', 'transform', 'style']) || shape.kind !== 'shape' ||
          typeof shape.id !== 'string' || !/^(?!0{32}$)[0-9a-f]{32}$/.test(shape.id) || ids.has(shape.id) || !shapeKinds.has(shape.shape) ||
          !between(shape.width, Number.MIN_VALUE, 1e7) || !between(shape.height, Number.MIN_VALUE, 1e7) ||
          !Array.isArray(shape.transform) || shape.transform.length !== 6 ||
          !translation.every((n, i) => n === shape.transform[i]) ||
          !shape.transform.slice(4).every(n => between(n, -1e7, 1e7))) throw failure('LIVE_ARGUMENTS_INVALID');
      const style = shape.style;
      if (!hasKeys(style, ['fill', 'stroke', 'fillEnabled', 'strokeEnabled', 'strokeWidth', 'opacity']) ||
          !channels(style.fill) || !channels(style.stroke) || typeof style.fillEnabled !== 'boolean' ||
          typeof style.strokeEnabled !== 'boolean' || typeof style.strokeWidth !== 'number' ||
          !Number.isFinite(Math.fround(style.strokeWidth)) || Math.fround(style.strokeWidth) <= 0 ||
          !between(style.opacity, Number.MIN_VALUE, 1) ||
          !(style.fillEnabled && style.fill[3] > 0 || style.strokeEnabled && style.stroke[3] > 0))
        throw failure('LIVE_ARGUMENTS_INVALID');
      ids.add(shape.id);
      return patch;
    });
  } catch { throw failure('LIVE_ARGUMENTS_INVALID'); }
}

function receiptBasis(reply, basis, id) {
  if (reply?.status === 'noChange') throw failure('LIVE_DRAW_CONFLICT');
  if (reply?.status !== 'applied' || !reply.commit || !Array.isArray(reply.results) || reply.results.length !== 1 ||
      reply.results[0]?.id !== id || reply.results[0]?.status !== 'applied' || typeof reply.generation !== 'string' ||
      reply.generation === basis.generation || !isDeepStrictEqual(reply.basis, {...basis, generation: reply.generation})) {
    throw failure('LIVE_WRITE_OUTCOME_UNKNOWN');
  }
  return reply.basis;
}

export function createSlowDraw(rpc, report = () => {}) {
  const active = new Map();
  let last;
  // The single presentation file is independent of the document. On Windows
  // an open reader can transiently prevent an atomic replacement, especially
  // for the terminal event, which no subsequent sample would repair.
  let revision = 0;
  let pending;
  const present = (progress, basis, target) => {
    const current = ++revision;
    clearTimeout(pending);
    const delays = [16, 48, 120, 250, 500, 1000];
    const attempt = index => {
      if (current !== revision) return;
      try { report(progress, basis, target); }
      catch (error) {
        if (index >= delays.length || !['EACCES','EBUSY','EPERM'].includes(error?.code)) return;
        // Retry only publication. Never issue or replay an SDK operation.
        pending = setTimeout(() => attempt(index + 1), delays[index]);
        pending.unref();
      }
    };
    attempt(0);
  };

  const run = async ({target, basis, changes, delayMs}, requestSignal) => {
    target = rpc.select(target);
    if (!validSlowDelay(delayMs)) throw failure('LIVE_ARGUMENTS_INVALID');
    if (active.has(target.connectionId)) throw failure('LIVE_DRAW_ALREADY_RUNNING');
    const patches = decodeNewShapes(changes);
    const cancel = new AbortController();
    const signal = requestSignal ? AbortSignal.any([requestSignal, cancel.signal]) : cancel.signal;
    const total = patches.length;
    const drawId = randomUUID();
    const running = {target, cancel};
    active.set(target.connectionId, running);
    let applied = 0;
    let lastCommitted;
    let expected = basis;
    const publish = (phase, next = null, reason = null) => {
      running.progress = {drawId, phase, total, applied, delayMs, next, lastCommitted: lastCommitted ?? null, reason};
      present(running.progress, expected, target);
    };
    const read = async () => {
      signal.throwIfAborted();
      const current = await rpc.call(target, 'scene.read');
      signal.throwIfAborted();
      if (!current?.basis || current.generation !== current.basis.generation || !Array.isArray(current.scene?.objects))
        throw failure('LIVE_DRAW_INVALID_READ');
      if (!isDeepStrictEqual(current.basis, expected)) throw failure('LIVE_DRAW_CONFLICT');
      return current;
    };
    publish('checking');
    try {
      const initial = await read();
      const existingIds = new Set(initial.scene.objects.map(shape => shape.id));
      if (initial.scene.objects.length + total > 4096) throw failure('LIVE_LIMIT_EXCEEDED');
      if (patches.some(patch => existingIds.has(patch.after.id))) throw failure('LIVE_DRAW_CONFLICT');

      for (const patch of patches) {
        signal.throwIfAborted();
        const point = {index: applied + 1, at: shapeLanding(patch.after)};
        publish('moving', point);
        await sleep(delayMs, undefined, {signal});
        const current = await read();
        signal.throwIfAborted();
        const reply = await rpc.call(target, 'scene.patchAtomic', {basis: current.basis, changes: [patch]});
        expected = receiptBasis(reply, current.basis, patch.after.id);
        ++applied;
        lastCommitted = {...point, generation: expected.generation, atMs: Date.now()};
        publish('committed');
      }

      const final = await read();
      if (final.scene.objects.length !== initial.scene.objects.length + total ||
          !patches.every((patch, index) => final.scene.objects[initial.scene.objects.length + index]?.id === patch.after.id))
        throw failure('LIVE_DRAW_CONFLICT');
      publish('complete');
      return {status: 'applied', applied, total, basis: final.basis, generation: final.generation};
    } catch (error) {
      // Preserve unknown writes even if the client also cancelled. Never retry.
      const reason = error?.message === 'LIVE_WRITE_OUTCOME_UNKNOWN' ? error.message :
        signal.aborted ? 'LIVE_DRAW_CANCELLED' : errors.has(error?.message) ? error.message : 'LIVE_DRAW_FAILED';
      publish('stopped', null, reason);
      return {status: 'stopped', applied, total, reason, lastConfirmedGeneration: lastCommitted?.generation ?? null};
    } finally {
      active.delete(target.connectionId);
      last = {target, progress: running.progress};
    }
  };

  return {
    run,
    cancel(target) {
      const running = active.get(rpc.select(target).connectionId);
      running?.cancel.abort();
      return {cancelled: Boolean(running)};
    },
    progress(target) {
      const current = rpc.select(target);
      return active.get(current.connectionId)?.progress ??
        (last?.target.connectionId === current.connectionId ? last.progress : null);
    },
  };
}

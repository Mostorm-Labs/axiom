import assert from 'node:assert/strict';
import test from 'node:test';
import {performance} from 'node:perf_hooks';
import {setTimeout as sleep} from 'node:timers/promises';
import {committedLandings,shapeLanding} from '../draw-landing.mjs';
import {createSlowDraw} from '../slow-draw.mjs';

const target = {sessionId: 'session', canvasId: 'board', connectionId: 'mount'};
const style = {fill: [0, 0, 0, 1], stroke: [1, 1, 1, 1], fillEnabled: true, strokeEnabled: false, strokeWidth: 1, opacity: 1};
const newShape = number => ({id: String(number).padStart(32, '0'), kind: 'shape', shape: 'ellipse',
  width: 20, height: 40, transform: [1, 0, 0, 1, 30, 50], style});
const patch = n => JSON.stringify({action: 'add', after: newShape(n)});

test('the prompt cursor follows confirmed edits, skipping failed and duplicate IDs', () => {
  const changes = [patch(1),patch(2),patch(3)].map(value => JSON.parse(value));
  changes.push({action:'add',after:{id:'stroke',kind:'roundStroke',knots:[[1,3,40000]],transform:[1,0,0,1,25,45]}});
  assert.deepEqual(committedLandings(changes,{results:[{id:newShape(1).id,status:'alreadyApplied'},
    {id:newShape(2).id,status:'applied'},{id:'stroke',status:'applied'}]}), [{x:40,y:70},{x:26,y:48}]);
});

function mounted({afterWrite, beforeRead, progress} = {}) {
  let generation = 0;
  const board = [];
  const writes = [];
  const basis = () => ({owner: 'controller', documentId: 'doc', generation: String(generation),
    target: {runtimeEpoch: '2', viewId: '3', viewEpoch: '4', attachmentEpoch: '5'}});
  const host = {current: target, writes, board, basis, change: () => { ++generation; }};
  const rpc = {
    select(wanted) {
      if (wanted.connectionId !== host.current?.connectionId) throw new Error('LIVE_TARGET_UNAVAILABLE');
      return {...host.current};
    },
    async call(wanted, method, args) {
      this.select(wanted);
      if (method === 'scene.read') {
        await beforeRead?.(host);
        return {basis: basis(), generation: String(generation), scene: {version: 1, objects: structuredClone(board)}};
      }
      assert.equal(method, 'scene.patchAtomic');
      assert.deepEqual(args.basis, basis());
      assert.equal(args.changes.length, 1);
      const shape = args.changes[0].after;
      board.push(shape);
      const writeAt = performance.now();
      writes.push({id: shape.id, writeAt});
      ++generation;
      const receipt = {basis: basis(), status: 'applied', generation: String(generation),
        commit: {operationId: shape.id, runtimeEpoch: '2', ordinal: String(generation)}, results: [{id: shape.id, status: 'applied'}]};
      await afterWrite?.(host);
      return receipt;
    },
  };
  const draw = createSlowDraw(rpc, progress);
  const run = (args = {}, signal) => draw.run({target, changes: [patch(3), patch(1), patch(2)], delayMs: 200,
    basis: basis(), ...args}, signal);
  return {host, draw, run};
}

test('slow drawing presents one ordered edit per step and confirms the final scene', async () => {
  const {host, run, draw} = mounted();
  const drawing = run();
  await sleep(0);
  const moving = draw.progress(target);
  assert.equal(moving.phase, 'moving');
  assert.deepEqual(moving.next, {index: 1, at: {x: 40, y: 70}});
  assert.equal(moving.lastCommitted, null);
  const result = await drawing;
  assert.equal(result.status, 'applied');
  assert.equal(result.applied, 3);
  assert.deepEqual(result.basis, host.basis());
  assert.deepEqual(host.board.map(shape => shape.id), [3, 1, 2].map(n => newShape(n).id));
  assert.ok(host.writes.slice(1).every((write, i) => write.writeAt - host.writes[i].writeAt >= 190));
  assert.equal(draw.progress(target).lastCommitted.generation, '3');
  assert.equal(draw.progress(target).phase, 'complete');
});

test('presentation sees the authorized mount and can fail without changing commits', async () => {
  const observed = [];
  const {run, draw} = mounted({progress: (value, basis, connection) => {
    observed.push({value, basis, connection});
    if (value.phase === 'moving') throw new Error('overlay unavailable');
  }});
  assert.equal((await run({changes:[patch(1)]})).applied, 1);
  assert.deepEqual(observed.map(({value}) => value.phase), ['checking','moving','committed','complete']);
  assert.deepEqual(observed[1].value.next.at, {x:40,y:70});
  assert.deepEqual(observed[2].connection, target);
  assert.equal(observed[2].basis.target.attachmentEpoch, '5');
  assert.deepEqual(observed.at(-1).value, draw.progress(target));
});

test('every change is preflighted, including late malformed shapes and repeated IDs', async () => {
  const {host, run} = mounted();
  const badStyle = {action: 'add', after: {...newShape(2), style: {...style, fill: {r: 0, g: 0, b: 0, a: 1}}}};
  const invisible = {action: 'add', after: {...newShape(2), style: {...style, opacity: 0}}};
  await assert.rejects(run({changes: [patch(1), JSON.stringify(badStyle)]}), /LIVE_ARGUMENTS_INVALID/);
  await assert.rejects(run({changes: [patch(1), JSON.stringify(invisible)]}), /LIVE_ARGUMENTS_INVALID/);
  await assert.rejects(run({changes: [patch(1), patch(1)]}), /LIVE_ARGUMENTS_INVALID/);
  assert.equal(host.writes.length, 0);
  host.board.push(newShape(2));
  assert.equal((await run({changes: [patch(1), patch(2)]})).reason, 'LIVE_DRAW_CONFLICT');
  assert.equal(host.writes.length, 0);
});

test('stale starting basis and external generation changes stop before the next write', async () => {
  const {host, run, draw} = mounted({afterWrite: current => current.change()});
  const stale = host.basis();
  host.change();
  assert.equal((await run({basis: stale})).reason, 'LIVE_DRAW_CONFLICT');
  const result = await run();
  assert.equal(result.reason, 'LIVE_DRAW_CONFLICT');
  assert.equal(result.applied, 1);
  assert.equal(host.writes.length, 1);
  assert.equal(draw.progress(target).next, null);
});

test('board switch, revoke or disconnect fence the remaining adds on the pinned connection', async () => {
  for (const replacement of [{...target, connectionId: 'new'}, null]) {
    const {host, run, draw} = mounted({afterWrite: current => { current.current = replacement; }});
    const result = await run();
    assert.equal(result.reason, 'LIVE_TARGET_UNAVAILABLE');
    assert.equal(result.applied, 1);
    assert.equal(host.writes.length, 1);
    assert.throws(() => draw.progress(target), /LIVE_TARGET_UNAVAILABLE/);
  }
});

test('request abort and explicit cancel stop before dispatch and preserve known earlier edits', async () => {
  const controller = new AbortController();
  const {host, run, draw} = mounted({afterWrite: () => controller.abort()});
  const cancelled = await run({}, controller.signal);
  assert.equal(cancelled.reason, 'LIVE_DRAW_CANCELLED');
  assert.equal(cancelled.applied, 1);
  const drawing = run({changes: [patch(1), patch(2)]});
  await assert.rejects(run(), /LIVE_DRAW_ALREADY_RUNNING/);
  assert.deepEqual(draw.cancel(target), {cancelled: true});
  assert.equal((await drawing).reason, 'LIVE_DRAW_CANCELLED');
  assert.equal(host.writes.length, 1);
});

test('an unknown write is never replayed or reported as a confirmed click', async () => {
  const abort = new AbortController();
  const {host, run, draw} = mounted({afterWrite: () => {
    abort.abort();
    throw new Error('LIVE_WRITE_OUTCOME_UNKNOWN');
  }});
  const result = await run({}, abort.signal);
  assert.equal(result.reason, 'LIVE_WRITE_OUTCOME_UNKNOWN');
  assert.equal(result.applied, 0);
  assert.equal(draw.progress(target).lastCommitted, null);
  assert.equal(host.writes.length, 1);
});

test('the indicator anchor uses the complete document transform', () => {
  assert.deepEqual(shapeLanding({...newShape(1), transform: [0, 2, -2, 0, 10, 100]}), {x: -30, y: 120});
});

for (const [outcome,code] of [['complete','EPERM'], ['cancelled','EBUSY'], ['unknown','EACCES']]) {
  test('a transient progress-file lock retries only the terminal notice on ' + outcome, async () => {
    let attempts = 0;
    const reported = [];
    const {host, run, draw} = mounted({
      progress: event => {
        if (['complete','stopped'].includes(event.phase) && ++attempts === 1) {
          throw Object.assign(new Error('sharing violation'), {code});
        }
        reported.push(event);
      },
      afterWrite: () => {
        if (outcome === 'unknown') throw new Error('LIVE_WRITE_OUTCOME_UNKNOWN');
      },
    });
    const pending = run({changes:[patch(1)]});
    if (outcome === 'cancelled') draw.cancel(target);
    const result = await pending;
    await sleep(80);
    assert.equal(result.status, outcome === 'complete' ? 'applied' : 'stopped');
    assert.equal(attempts, 2);
    assert.equal(host.writes.length, outcome === 'cancelled' ? 0 : 1);
    assert.equal(reported.at(-1).phase, outcome === 'complete' ? 'complete' : 'stopped');
    assert.equal(reported.at(-1).reason, result.reason ?? null);
    assert.equal(reported.at(-1).applied, outcome === 'complete' ? 1 : 0);
  });
}

test('a delayed terminal publication cannot overwrite a newer drawing', async () => {
  let failedId;
  const samples = [];
  const {host, run} = mounted({progress: event => {
    if (!failedId && event.phase === 'complete') {
      failedId = event.drawId;
      throw Object.assign(new Error('sharing violation'), {code:'EBUSY'});
    }
    samples.push(event);
  }});
  await run({changes:[patch(1)]});
  const boundary = samples.length;
  await run({changes:[patch(2)]});
  assert.ok(failedId);
  assert.ok(samples.slice(boundary).every(sample => sample.drawId !== failedId));
  assert.equal(samples.at(-1).phase, 'complete');
  assert.equal(host.writes.length, 2);
});

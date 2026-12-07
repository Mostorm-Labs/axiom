import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {fields} from './cpu_v2_wire.mjs';

const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
const values = (bytes, number) => fields(bytes).filter(field => field.number === number).map(field => field.value);
const one = (bytes, number) => {
  const items = values(bytes, number);
  assert.equal(items.length, 1, `expected a single protobuf field ${number}`);
  return items[0];
};
const id = record => Buffer.from(one(one(record, 1), 1)).toString('hex');
const records = snapshot => new Map(values(snapshot, 3).map(object => [id(object), object]));

function operationItems(packet, kind) {
  const payload = fields(one(packet, 5));
  assert.equal(payload.length, 1);
  assert.equal(payload[0].number, kind, 'unexpected canonical operation kind');
  const items = values(payload[0].value, 1);
  const byObject = new Map(items.map(item => [id(item), values(item, 2)]));
  assert.equal(byObject.size, items.length, 'duplicate operation target');
  return byObject;
}

// Compare geometry in canonical wire order. Fresh mask and operation IDs are
// allocated on every replay, so compare these only within an individual run.
export function inspectEraseCommit(before, after, undone, operation, inverse) {
  assert(before.equals(undone), 'undo did not restore the complete snapshot');
  const original = records(before);
  const edited = records(after);
  assert.deepEqual([...edited.keys()].sort(), [...original.keys()].sort(), 'object set changed');
  const changed = [...original.keys()].filter(key => !original.get(key).equals(edited.get(key))).sort();
  const additions = operationItems(operation, 12);
  const removals = operationItems(inverse, 13);
  assert(changed.length > 0, 'erase expected to change at least one object');
  assert.deepEqual(changed, [...additions.keys()].sort(), 'targets differ from changed objects');
  assert.deepEqual(changed, [...removals.keys()].sort(), 'undo target mismatch');
  const targets = changed.map(objectId => {
    const appended = additions.get(objectId);
    const ids = appended.map(id);
    assert.equal(new Set(ids).size, ids.length, 'duplicate new mask ID');
    const removed = removals.get(objectId).map(mask => Buffer.from(one(mask, 1)).toString('hex'));
    assert.deepEqual(removed.sort(), [...ids].sort(), 'undo removed a different mask');
    const oldFields = fields(original.get(objectId));
    const newFields = fields(edited.get(objectId));
    const isNewMask = field => field.number === 8 && ids.includes(id(field.value));
    assert.deepEqual(newFields.filter(field => !isNewMask(field)), oldFields, 'previous object data changed');
    assert.deepEqual(newFields.filter(isNewMask).map(field => field.value), appended,
      'snapshot masks differ from committed operation');
    return {objectId, masks: appended.map(mask => {
      const geometry = one(mask, 2);
      const sweptCircle = one(geometry, 1);
      return {segments: values(sweptCircle, 1).length, geometrySha256: sha256(geometry)};
    })};
  });
  return {snapshotSha256: sha256(before), objects: original.size, targets, undoRestoredSnapshot: true};
}

export function validateCandidateAudit(actual, reference) {
  assert.equal(actual.snapshotSha256, reference.snapshotSha256, 'different initial board');
  assert.deepEqual(actual.input, reference.input, 'different input facts');
  assert.deepEqual(actual.targets, reference.targets, 'different targets or ordered geometry');
  assert(actual.undoRestoredSnapshot);
  assert(actual.pthreadExactCandidates > 0, 'pthread did not complete a candidate decision');
  assert.equal(actual.pthreadExactHits, actual.targets.length, 'thread hit count differs from committed targets');
}

export function observeEraseImport(source) {
  const needle = 'await createRuntime({...options,';
  assert(source.includes(needle), 'missing diagnostic import path');
  return source.replace(needle, needle + `onOperation(bytes) {
    (globalThis.matrixEraseOperations ??= []).push({at: performance.timeOrigin + performance.now(), bytes});
    options.onOperation?.(bytes);
  },`);
}

export function observeEraseInput(source) {
  const input = "call('pointer',fact);";
  const pump = 'const pumpPending=()=>{';
  assert(source.includes(input) && source.includes(pump), 'missing SDK observation hooks');
  return source.replace(input, `if (globalThis.matrixEraseInput && !globalThis.matrixEraseUp) {
    globalThis.matrixEraseInput.push([fact.phase, fact.x, fact.y]);
    if (fact.phase === 2) globalThis.matrixEraseUp = performance.timeOrigin + performance.now();
  }
  ` + input).replace(pump, `globalThis.matrixEraseFacts = () => call('cpuPending', {action: 'facts'});\n` + pump);
}

async function snapshot(frame) {
  const data = await frame.evaluate(async () => {
    const {generation} = matrixRuntime.readState();
    // Match the external consumer's capture metadata across all three captures.
    const result = await matrixRuntime.captureSnapshot({
      generation, documentRevision: '1', recoveryFrontier: [8,1,16,1,24,1],
    });
    return result.bytes.toBase64();
  });
  return Buffer.from(data, 'base64');
}

export async function beginEraseAudit(frame) {
  await frame.evaluate(() => {
    globalThis.matrixEraseInput = [];
    globalThis.matrixEraseUp = null;
    globalThis.matrixEraseOperations = [];
  });
  return snapshot(frame);
}

export async function finishEraseAudit(frame, before) {
  await frame.waitForFunction(() => matrixEraseOperations.length && !matrixRuntime.readState().pending.intents.length,
    undefined, {timeout: 180000, polling: 30});
  const after = await snapshot(frame);
  const observed = await frame.evaluate(() => {
    const facts = matrixEraseFacts();
    return {input: matrixEraseInput, up: matrixEraseUp, receipt: matrixEraseOperations[0].at,
      pthreadExactCandidates: Number(facts.pthreadExactCandidates || 0), pthreadExactHits: Number(facts.pthreadExactHits || 0)};
  });
  await frame.evaluate(() => matrixRuntime.undo());
  await frame.waitForFunction(() => matrixEraseOperations.length === 2);
  const undone = await snapshot(frame);
  const packets = await frame.evaluate(() => matrixEraseOperations.map(event => event.bytes.toBase64()));
  assert.equal(packets.length, 2);
  assert(observed.up && observed.receipt >= observed.up, 'missing erase pointer up or operation receipt');
  return {...inspectEraseCommit(before, after, undone, ...packets.map(base64 => Buffer.from(base64, 'base64'))),
    input: {count: observed.input.length, sha256: sha256(JSON.stringify(observed.input))},
    releaseToCommitMs: observed.receipt - observed.up,
    pthreadExactCandidates: observed.pthreadExactCandidates, pthreadExactHits: observed.pthreadExactHits};
}

// Prospective real-consumer suite. A platform adapter must implement the
// test-only interface in README.md before these tests can be registered.
// This module does not provide an adapter or claim an SDK pass.
import assert from 'node:assert/strict';

const idPattern = /^[0-9a-f]{32}$/;

function validId(id) {
  assert.match(id, idPattern);
  assert.notEqual(id, '0'.repeat(32));
}

async function fixture(open) {
  const d = await open();
  try {
    const f = await d.createFixture();
    for (const id of [f.source, f.a1, f.a2]) validId(id);
    assert.equal(new Set([f.source, f.a1, f.a2]).size, 3);
    assert.notDeepEqual(f.i1, f.i2);
    return { d, f };
  } catch (e) {
    await d.close();
    throw e;
  }
}

async function values(d, target, p, q, overridden) {
  assert.deepEqual(await d.readFields(target), { p, q, pOverridden: overridden });
}

// `test` is node:test's test function. `open` must create an isolated real
// Runtime and return a driver; every named test fails if its driver fails.
export function registerComponentAcceptance(test, open) {
  test('component references, updates and explicit override presence', async () => {
    const { d, f } = await fixture(open);
    try {
      assert.equal(await d.sourceOf(f.i1, f.a1), f.source);
      assert.equal(await d.sourceOf(f.i2, f.a2), f.source);
      await values(d, f.a1, 10, 20, false);
      await values(d, f.a2, 10, 20, false);
      await d.setSource({ p: 11, q: 21 });
      await values(d, f.a1, 11, 21, false);
      await values(d, f.a2, 11, 21, false);
      await d.setOverride(f.a1, 'p', 11); // equal values still record intent
      await d.setSource({ p: 12, q: 22 });
      await values(d, f.a1, 11, 22, true);
      await values(d, f.a2, 12, 22, false);
      await d.clearOverride(f.a1, 'p');
      await values(d, f.a1, 12, 22, false);
      await d.setSource({ p: 13 });
      await values(d, f.a1, 13, 22, false);
      assert.equal(await d.sourceOf(f.i1, f.a1), f.source);
      assert.equal(await d.sourceOf(f.i2, f.a2), f.source);
    } finally { await d.close(); }
  });

  test('component detach and history preserve independent state', async () => {
    const { d, f } = await fixture(open);
    try {
      await d.setOverride(f.a1, 'p', 30);
      let detached = await d.detach(f.i1, f.a1);
      await values(d, detached, 30, 20, false);
      await d.undo();
      assert.equal(await d.sourceOf(f.i1, f.a1), f.source);
      await values(d, f.a1, 30, 20, true);
      await d.redo();
      detached = await d.detachedChild(f.i1, f.a1);
      await d.setSource({ p: 12, q: 22 });
      await values(d, detached, 30, 20, false);
      await values(d, f.a2, 12, 22, false);
      await d.undo();
      await values(d, detached, 30, 20, false);
      await values(d, f.a2, 10, 20, false);
      await d.redo();
      await values(d, detached, 30, 20, false);
      await values(d, f.a2, 12, 22, false);
    } finally { await d.close(); }
  });

  test('component mapping and equal override survive checkpoint reopen', async () => {
    const { d, f } = await fixture(open);
    try {
      await d.setOverride(f.a1, 'p', 10);
      await d.reopen();
      assert.equal(await d.sourceOf(f.i1, f.a1), f.source);
      assert.equal(await d.sourceOf(f.i2, f.a2), f.source);
      await values(d, f.a1, 10, 20, true);
      await d.setSource({ p: 11, q: 21 });
      await values(d, f.a1, 10, 21, true);
      await values(d, f.a2, 11, 21, false);
    } finally { await d.close(); }
  });
}

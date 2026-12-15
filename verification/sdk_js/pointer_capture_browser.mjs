import assert from 'node:assert/strict';
import {setTimeout as delay} from 'node:timers/promises';

export async function verifyPointerCapture(send) {
  const evaluate = async expression => {
    const response = await send('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
    if (response.exceptionDetails) throw Error(response.exceptionDetails.exception?.description ?? response.exceptionDetails.text);
    return response.result.value;
  };
  const read = () => evaluate('window.pointerCapture?.read()');
  // Sample the drawing area inside the canvas's browser focus outline.
  const screenshot = async () => (await send('Page.captureScreenshot', {format: 'png',
    clip: {x: 8, y: 8, width: 442, height: 312, scale: 1}})).data;
  async function until(check, label) {
    const deadline = Date.now() + 10_000;
    do {
      const value = await check();
      if (value) return value;
      await delay(20);
    } while (Date.now() < deadline);
    throw Error(`${label}: ${JSON.stringify(await read())}`);
  }
  const mouse = (type, {x, y}) => send('Input.dispatchMouseEvent', {
    type, x, y, button: 'left', buttons: type === 'mouseReleased' ? 0 : 1, clickCount: 1,
  });
  const touch = (type, point) => send('Input.dispatchTouchEvent', {
    type, touchPoints: point ? [{...point, id: 0}] : [],
  });
  const sameDocument = (before, after) => {
    assert.equal(after.state.objects, before.state.objects);
    assert.equal(after.state.generation, before.state.generation);
    assert.equal(after.operations, before.operations);
  };
  const assertRelease = (observation, target) => {
    const {events} = observation;
    const down = events.find(event => event.type === 'pointerdown');
    const loss = events.findIndex(event => event.type === 'lostpointercapture');
    const up = events.findIndex(event => event.type === 'pointerup');
    assert.ok(loss >= 0 && up > loss, JSON.stringify(events));
    assert.equal(down.target, 'canvas');
    assert.equal(events[loss].target, 'canvas');
    assert.equal(events[up].target, target);
    assert.equal(events[up].buttons, 0);
    assert.equal(events[loss].pointer, down.pointer);
    assert.equal(events[up].pointer, down.pointer);
    assert.ok(down.trusted && events[loss].trusted && events[up].trusted);
    assert.ok(!events.some(event => event.type === 'pointercancel'));
  };

  await until(async () => (await read())?.frames > 0, 'pointer capture SDK consumer did not present');
  const scenarios = {};
  for (const {tool, start, end, releaseTarget} of [
    {tool: 'ink', start: {x: 72, y: 70}, end: {x: 285, y: 70}, releaseTarget: 'overlay'},
    {tool: 'marquee', start: {x: 38, y: 32}, end: {x: 495, y: 135}, releaseTarget: 'outside'},
  ]) {
    if (tool === 'marquee') await evaluate('pointerCapture.select()');
    const before = await read(), idle = await screenshot();
    assert.equal(before.state.selected.length, 0);
    assert.equal(before.state.selectionMode, 0);

    async function startDrag(input) {
      await evaluate('pointerCapture.clearEvents()');
      const move = {x: (start.x + end.x) / 2, y: end.y};
      if (input === 'touch') {
        await touch('touchStart', start);
        await touch('touchMove', move);
        await touch('touchMove', end);
      } else {
        await mouse('mousePressed', start);
        await mouse('mouseMoved', move);
        await mouse('mouseMoved', end);
      }
      await until(async () => (await screenshot()) !== idle, `${tool} drag never painted a preview`);
      const during = await read();
      assert.equal(during.state.activeContacts, 1);
      assert.equal(during.state.selectionRevision, before.state.selectionRevision);
      sameDocument(before, during);
    }

    async function assertRollback(label) {
      const after = await until(async () => {
        const latest = await read();
        if (latest.state.activeContacts === 0 && !latest.previewVisible && (await screenshot()) === idle) return latest;
      }, `${tool} ${label} left a contact or preview`);
      sameDocument(before, after);
      assert.equal(after.state.selectionRevision, before.state.selectionRevision);
      assert.deepEqual(after.state.selected, before.state.selected);
      return after;
    }

    await startDrag('touch');
    await touch('touchCancel');
    const cancelled = await assertRollback('pointercancel');
    assert.ok(cancelled.events.some(event => event.type === 'pointercancel' && event.trusted), JSON.stringify(cancelled.events));

    await startDrag('mouse');
    await evaluate('pointerCapture.release()');
    await mouse('mouseMoved', {...end, x: end.x + 2});
    const orphan = await assertRollback('orphaned capture loss');
    assert.ok(orphan.events.some(event => event.type === 'lostpointercapture' && event.trusted));
    assert.ok(!orphan.events.some(event => event.type === 'pointerup' || event.type === 'pointercancel'));
    await mouse('mouseReleased', {...end, x: end.x + 2});
    const late = await assertRollback('late release');
    assertRelease(late, releaseTarget);

    await startDrag('mouse');
    await evaluate('pointerCapture.release({transfer: true})');
    await mouse('mouseReleased', end);
    const transferred = await assertRollback('capture transfer');
    assertRelease(transferred, 'overlay');
    assert.ok(transferred.events.some(event => event.type === 'gotpointercapture' && event.target === 'overlay' && event.trusted));

    await startDrag('mouse');
    await evaluate('pointerCapture.release()');
    // Releasing capture is processed on the next real input event, just before
    // Chrome hit-tests Up. Leave the DOM capture methods and event routing intact.
    await mouse('mouseReleased', end);
    assertRelease(await read(), releaseTarget);
    const committed = await until(async () => {
      const latest = await read();
      if (latest.state.activeContacts || latest.previewVisible) return;
      if (tool === 'ink' && latest.state.objects > before.state.objects &&
          latest.state.lastCommit.presentedGeneration === latest.state.generation) return latest;
      if (tool === 'marquee' && latest.state.selected.length) return latest;
    }, `${tool} did not commit after capture loss`);
    if (tool === 'ink') {
      assert.equal(committed.state.objects, before.state.objects + 1);
      assert.equal(committed.operations, before.operations + 1);
      assert.equal(BigInt(committed.state.lastCommit.ordinal), BigInt(before.state.lastCommit.ordinal) + 1n);
      assert.notEqual(await screenshot(), idle, 'the committed stroke is visible');
    } else {
      sameDocument(before, committed);
      assert.equal(committed.state.selected.length, 1);
      assert.equal(BigInt(committed.state.selectionRevision), BigInt(before.state.selectionRevision) + 1n);
    }
    scenarios[tool] = {cancelled: cancelled.events, orphaned: late.events, transferred: transferred.events, committed: committed.events};
  }
  assert.deepEqual((await read()).errors, []);
  await evaluate('pointerCapture.close()');
  const buildInfo = await evaluate('pointerCapture.buildInfo');
  return {status: 'PASS', results: Object.keys(scenarios), scenarios, buildInfo};
}

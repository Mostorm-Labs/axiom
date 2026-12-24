import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createCodexDrawing} from '../codex-drawing.mjs';

const defer = () => {
  let resolve, reject;
  const promise = new Promise((pass, fail) => { resolve = pass; reject = fail; });
  return {promise, resolve, reject};
};

function fixture(drawingInsets) {
  const port = defer(), result = defer(), started = defer(), granted = defer();
  const starts = [], stops = [], states = [];
  let revoked = 0, boardCurrent = true;
  let snapshot = {documentId:'board-a', target:{runtimeEpoch:'1', viewId:'2', viewEpoch:'3', attachmentEpoch:'4'},
    surface:{available:true, width:800, height:600}, camera:{x:10, y:20, scale:1}};
  const controller = {
    readState: async () => snapshot,
    exportSceneJson: async () => ({scene:{objects:[]}}),
    applyScenePatch: async () => ({status:'applied', results:[{status:'applied'}]}),
  };
  const native = {
    newId: async () => 'run-a',
    startPrompt: (id, text) => { starts.push({id,text}); started.resolve(); return port.promise; },
    stopPrompt: id => stops.push(id),
    waitPrompt: () => result.promise,
  };
  const drawing = createCodexDrawing({controller, native, isCurrent: () => boardCurrent, drawingInsets,
    onState: status => states.push(status), mountLive: options => ({
      grant: async () => { await options.controller.readState(); options.onState('connected'); granted.resolve(options); },
      revoke: () => { revoked++; },
    })});
  return {drawing, port, result, started, granted, starts, stops, states,
    disableBoard: () => { boardCurrent = false; },
    reattach: () => { snapshot = {...snapshot, target:{...snapshot.target, attachmentEpoch:'5'}}; },
    get revoked() { return revoked; },
  };
}

test('asks Codex to keep new content inside the visible chrome without editing the camera', async () => {
  const f = fixture(() => ({left:120, top:70, right:35, bottom:125}));
  const sending = f.drawing.send('在空白处画一份礼物');
  await f.started.promise;
  assert.match(f.starts[0].text, /\[110,50,755,455\]/);
  assert.ok(f.starts[0].text.endsWith('在空白处画一份礼物'));
  f.drawing.cancel();
  f.port.resolve(49201);
  await sending;
});

test('sends Chinese and punctuation once, waits for a Live commit, then revokes the grant', async () => {
  const f = fixture();
  const request = '画一棵带金色星星的圣诞树，写上 "你好" 和 `$()`';
  const sending = f.drawing.send(request);
  await f.drawing.send(request);
  await f.started.promise;
  assert.equal(f.starts.length, 1);
  assert.ok(f.starts[0].text.endsWith(request));
  f.port.resolve(49201);
  const live = await f.granted.promise;
  assert.equal(live.port, 49201);
  assert.equal(live.isCurrent(), true);
  assert.deepEqual(f.states,['starting','connecting','waiting']);
  await live.controller.exportSceneJson();
  assert.equal(f.states.at(-1),'planning');
  await live.controller.applyScenePatch([]);
  live.onState('disconnected');
  assert.equal(live.isCurrent(), false);
  await assert.rejects(live.controller.applyScenePatch([]), /LIVE_BOARD_UNAVAILABLE/);
  f.result.resolve('done');
  await sending;
  assert.deepEqual(f.states, ['starting', 'connecting', 'waiting', 'planning', 'drawing', 'done']);
  assert.deepEqual(f.stops, ['run-a']);
  assert.equal(f.revoked, 1);
  assert.equal(live.isCurrent(), false);
});

test('a text-only Codex exit cannot show drawing completion', async () => {
  const f = fixture();
  const sending = f.drawing.send('画三角形');
  f.port.resolve(49201);
  await f.granted.promise;
  f.result.resolve('done');
  await sending;
  assert.equal(f.states.at(-1), 'noChanges');
});

test('preserves long Chinese input and its surrounding whitespace in the child prompt', async () => {
  const f = fixture();
  const request = `\n  ${'添加可编辑的图形，并保留画板上的留白。'.repeat(20)}  \n`;
  const sending = f.drawing.send(request);
  await f.started.promise;
  assert.ok(f.starts[0].text.endsWith(request));
  f.port.resolve(49201);
  await f.granted.promise;
  f.result.resolve('done');
  await sending;
});

test('a board switch during startup prevents registering the old board', async () => {
  const f = fixture();
  const sending = f.drawing.send('画三角形');
  await f.started.promise;
  f.disableBoard();
  f.port.resolve(49201);
  await sending;
  assert.deepEqual(f.states, ['starting', 'connecting', 'stopped']);
  assert.deepEqual(f.stops, ['run-a']);
  assert.equal(f.revoked, 0);
});

test('a new attachment of the same document cannot inherit the grant', async () => {
  const f = fixture();
  const sending = f.drawing.send('画三角形');
  await f.started.promise;
  f.reattach();
  f.port.resolve(49201);
  await sending;
  assert.deepEqual(f.states, ['starting', 'connecting', 'unmounted']);
  assert.deepEqual(f.stops, ['run-a']);
  assert.equal(f.revoked, 1);
});

test('cancel invalidates the live lease before stopping its process', async () => {
  const f = fixture();
  const sending = f.drawing.send('画三角形');
  f.port.resolve(49201);
  const live = await f.granted.promise;
  f.drawing.cancel();
  assert.equal(live.isCurrent(), false);
  await assert.rejects(live.controller.readState(), /LIVE_BOARD_UNAVAILABLE/);
  f.result.resolve('CODEX_STOPPED');
  await sending;
  assert.deepEqual(f.states, ['starting', 'connecting', 'waiting', 'stopped']);
  assert.equal(f.revoked, 1);
  assert.deepEqual(f.stops, ['run-a']);
});

test('missing or expired Codex login produces the same short local hint', async () => {
  for (const code of ['CODEX_NOT_FOUND', 'CODEX_SIGN_IN_REQUIRED']) {
    const f = fixture();
    const sending = f.drawing.send('画三角形');
    await f.started.promise;
    f.port.reject(new Error(code));
    await sending;
    assert.deepEqual(f.states, ['starting', 'connecting', 'codex']);
  }
});

test('a connection or model error before any edit never reports drawing or replays the prompt', async () => {
  for (const [code, expected] of [['CODEX_TIMEOUT','timeout'],['CODEX_NETWORK','network'],['CODEX_LIMIT','limit'],
    ['CODEX_MISSING_RUNTIME','missing'],['CODEX_CONTEXT','context'],['CODEX_REQUEST_FAILED','request']]) {
    const f = fixture();
    const sending=f.drawing.send('分层画一棵松树');
    f.port.resolve(49201);
    await f.granted.promise;
    f.result.resolve(code);
    await sending;
    assert.deepEqual(f.states,['starting','connecting','waiting',expected]);
    assert.equal(f.starts.length,1);
    assert.equal(f.revoked,1);
  }
});

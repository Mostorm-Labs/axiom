import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createCodexDrawing} from '../codex-drawing.mjs';

const defer = () => {
  let resolve, reject;
  const promise = new Promise((pass, fail) => { resolve = pass; reject = fail; });
  return {promise, resolve, reject};
};

function fixture(drawingInsets, presentation = {}) {
  const port = defer(), result = defer(), started = defer(), granted = defer();
  const second = {result:defer(), granted:defer()};
  const starts = [], stops = [], states = [];
  let revoked = 0, boardCurrent = true, generation = 0;
  let snapshot = {documentId:'board-a', target:{runtimeEpoch:'1', viewId:'2', viewEpoch:'3', attachmentEpoch:'4'},
    surface:{available:true, width:800, height:600}, camera:{x:10, y:20, scale:1}};
  const controller = {
    readState: async () => snapshot,
    exportSceneJson: async () => ({generation:String(generation), scene:{objects:[]},
      basis:{documentId:snapshot.documentId, target:snapshot.target, generation:String(generation)}}),
    applyScenePatch: async () => ({status:'applied', generation:String(++generation), results:[{status:'applied'}]}),
    applyScenePatchAtomic: async () => controller.applyScenePatch(),
  };
  const native = {
    newId: async () => starts.length ? 'run-b' : 'run-a',
    startPrompt: (id, text) => { starts.push({id,text}); started.resolve(); return port.promise; },
    stopPrompt: id => stops.push(id),
    waitPrompt: id => id === 'run-a' ? result.promise : second.result.promise,
  };
  const drawing = createCodexDrawing({controller, native, isCurrent: () => boardCurrent, drawingInsets, ...presentation,
    onState: status => states.push(status), mountLive: options => ({
      grant: async () => {
        await options.controller.readState();
        options.onState('connected');
        (starts.length > 1 ? second.granted : granted).resolve(options);
      },
      revoke: () => { revoked++; },
    })});
  return {drawing, controller, port, result, started, granted, starts, stops, states, second,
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

test('a verified drawing survives delayed CLI shutdown and late disconnect callbacks', async t => {
  t.mock.timers.enable({apis:['setTimeout']});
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
  await live.controller.exportSceneJson();
  live.onState('disconnected');
  live.onState('connected');
  t.mock.timers.tick(10000);
  assert.equal(f.states.at(-1), 'finishing');
  assert.deepEqual(f.stops, []);
  assert.equal(live.isCurrent(), false);
  await assert.rejects(live.controller.applyScenePatch([]), /LIVE_BOARD_UNAVAILABLE/);
  f.result.resolve('done');
  await sending;
  live.onState('disconnected');
  t.mock.timers.tick(10000);
  assert.deepEqual(f.states, ['starting', 'connecting', 'waiting', 'planning', 'drawing', 'finishing', 'done']);
  assert.deepEqual(f.stops, []);
  assert.equal(f.revoked, 1);
  assert.equal(live.isCurrent(), false);
});

test('old channel and wait callbacks cannot stop or complete a subsequent turn', async t => {
  t.mock.timers.enable({apis:['setTimeout']});
  const f = fixture();
  const first = f.drawing.send('画一个红圆');
  f.port.resolve(49201);
  const old = await f.granted.promise;
  old.onState('disconnected');
  f.drawing.cancel();
  const next = f.drawing.send('在右边加一个蓝色方块');
  const live = await f.second.granted.promise;
  f.result.resolve('CODEX_STOPPED');
  await first;
  old.onState('connected');
  old.onState('disconnected');
  await assert.rejects(old.controller.exportSceneJson(), /LIVE_BOARD_UNAVAILABLE/);
  t.mock.timers.tick(10000);
  assert.equal(live.isCurrent(), true);
  assert.equal(f.states.at(-1), 'waiting');
  await live.controller.exportSceneJson();
  await live.controller.applyScenePatchAtomic([]);
  await live.controller.exportSceneJson();
  f.second.result.resolve('done');
  await next;
  assert.deepEqual(f.stops, ['run-a']);
  assert.equal(f.states.at(-1), 'done');
  assert.equal(f.revoked, 2);
});

test('an exit cannot confirm an interrupted, unknown, incomplete or stale edit', async () => {
  for (const scenario of ['exit','interrupted','in-flight','unknown','partial','old-read','reattached','stale']) {
    const f = fixture();
    const sending = f.drawing.send('画一棵树');
    f.port.resolve(49201);
    const live = await f.granted.promise;
    const pending = defer();
    const before = await live.controller.exportSceneJson();
    if (scenario === 'unknown' || scenario === 'partial') {
      f.controller.applyScenePatch = async () => ({status:'failed', generation:'0',
        failed:{outcome:scenario === 'unknown' ? 'unknown' : 'rejected'},
        results:scenario === 'partial' ? [{status:'applied'}] : []});
    }
    if (scenario === 'in-flight') f.controller.applyScenePatch = () => pending.promise;
    const writing = live.controller.applyScenePatch([]);
    if (scenario !== 'in-flight') await writing;
    if (scenario === 'reattached') f.reattach();
    if (scenario === 'stale') f.controller.exportSceneJson = async () => before;
    if (scenario !== 'exit') await live.controller.exportSceneJson();
    if (scenario === 'old-read') await live.controller.applyScenePatchAtomic([]);
    live.onState('disconnected');
    f.result.resolve(scenario === 'interrupted' ? 'CODEX_NETWORK' : 'done');
    await sending;
    pending.resolve({status:'applied',generation:'1',results:[{status:'applied'}]});
    await writing;
    assert.equal(f.states.at(-1), 'partial', scenario);
    assert.equal(f.revoked, 1);
    assert.equal(f.starts.length, 1);
  }
});

test('a proposed cursor move precedes one atomic dispatch, with no click on cancellation', async () => {
  for (const cancel of [true,false]) {
    const ready = defer(), moving = defer();
    const path = [];
    const f = fixture(undefined, {
      onPreparing: async () => { path.push('move'); moving.resolve(); await ready.promise; },
      onCommitted: () => path.push('click'),
    });
    const send = f.drawing.send('画一个绿色圆');
    f.port.resolve(49201);
    const live = await f.granted.promise;
    const apply = f.controller.applyScenePatchAtomic;
    f.controller.applyScenePatchAtomic = async (...args) => { path.push('apply'); return apply(...args); };
    const write = live.controller.applyScenePatchAtomic([{action:'add'},{action:'add'}]);
    await moving.promise;
    assert.deepEqual(path,['move']);
    if (cancel) f.drawing.cancel();
    ready.resolve();
    if (cancel) {
      await assert.rejects(write,/LIVE_BOARD_UNAVAILABLE/);
      assert.deepEqual(path,['move']);
    } else {
      await write;
      await live.controller.exportSceneJson();
      assert.deepEqual(path,['move','apply','click']);
    }
    f.result.resolve(cancel?'CODEX_STOPPED':'done');
    await send;
    assert.equal(f.states.at(-1),cancel?'stopped':'done');
  }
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

test('only an accepted prompt edit enters input-only mode once, and its own disconnect restores it', async () => {
  const events = [];
  const f = fixture(undefined, {onDisplay:(id, active) => events.push([id,active])});
  const sending = f.drawing.send('画两个圆');
  f.port.resolve(49201);
  const live = await f.granted.promise;
  await live.controller.exportSceneJson();
  assert.deepEqual(events, []);
  await live.controller.applyScenePatch([]);
  await live.controller.exportSceneJson();
  await live.controller.applyScenePatchAtomic([]);
  await live.controller.exportSceneJson();
  assert.deepEqual(events,[['run-a',true]]);
  live.onState('disconnected');
  assert.deepEqual(events,[['run-a',true],['run-a',false]]);
  f.result.resolve('done');
  await sending;
  const second = f.drawing.send('再加一个圆');
  const newer = await f.second.granted.promise;
  await newer.controller.applyScenePatch([]);
  live.onState('disconnected');
  assert.deepEqual(events.at(-1), ['run-b',true]);
  f.drawing.cancel();
  assert.deepEqual(events.at(-1), ['run-b',false]);
  f.second.result.resolve('CODEX_STOPPED');
  await second;
  assert.equal(events.length,4);
});

test('a failed request without an accepted edit never changes presentation', async () => {
  const events = [];
  const f = fixture(undefined, {onDisplay:(...event) => events.push(event)});
  const sending = f.drawing.send('画一个圆');
  f.port.resolve(49201);
  const live = await f.granted.promise;
  f.controller.applyScenePatch = async () => ({status:'failed',generation:'0',results:[],failed:{outcome:'rejected'}});
  await live.controller.applyScenePatch([]);
  f.result.resolve('CODEX_REQUEST_FAILED');
  await sending;
  assert.deepEqual(events, []);
  assert.equal(f.states.at(-1),'rejected');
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

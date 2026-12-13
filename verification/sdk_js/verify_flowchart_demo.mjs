import {chromium} from '../node_modules/playwright/index.mjs';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';

const [origin, directory] = process.argv.slice(2);
const out = path.resolve(directory);
await fs.mkdir(out, {recursive: true});
const browser = await chromium.launch({channel: 'chrome', args: ['--no-proxy-server', '--enable-unsafe-swiftshader']});
const page = await browser.newPage({ignoreHTTPSErrors: true, viewport: {width: 1360, height: 930}});
const errors = [];
page.on('pageerror', error => errors.push(String(error)));
const evidence = {};
const draw = async ([x1, y1], [x2, y2], release = true) => {
  await page.mouse.move(x1, y1);
  await page.mouse.down();
  await page.mouse.move(x2, y2, {steps: 6});
  if (release) await page.mouse.up();
};

try {
  await page.goto(new URL('/example.html', origin).href);
  const boardFrames = page.locator('iframe.axiom-demo-board-frame');
  let frame = page;
  await frame.locator('#tools[aria-busy="false"]').waitFor({timeout: 30000});
  await frame.locator('#board-name').click();
  await frame.locator('#board-title-input').fill('旧画板');
  await frame.getByRole('button', {name: '保存名称', exact: true}).click();
  await frame.locator('#shape-tool').click();
  await frame.locator('[data-tool="shape:8"]').click();
  await draw([280, 330], [450, 470]);
  const objects = count => frame.locator(`#status[data-objects="${count}"]`);
  await objects(1).waitFor();
  await frame.locator('#board-toggle').click();
  await frame.locator('#drawing-defaults').click();
  await frame.locator('#debug-drawing-style').selectOption('sketch');
  await frame.locator('#debug-drawing-apply').click();
  await frame.locator('#debug-drawing-apply:disabled').waitFor();
  await frame.locator('#properties-close').click();
  assert.equal(await objects(1).count(),1);
  assert.equal(await frame.locator('#undo').isEnabled(), true);
  await frame.locator('#anchor-zoom-in').click();
  await frame.locator('#zoom-level').filter({hasNotText: /^100%$/}).waitFor();
  const oldZoom = await frame.locator('#zoom-level').innerText();
  const createBoard = async (palette, color) => {
    if (await frame.locator('#properties').isVisible()) await frame.locator('#properties-close').click();
    await frame.locator('#board-toggle').click();
    await frame.locator('#new-board').click();
    assert.equal(await frame.locator('#drawing-mode').inputValue(), 'standard');
    await frame.locator('#drawing-mode').selectOption('sketch');
    assert.equal(await frame.locator('#sketch-palette').inputValue(), 'warm');
    await frame.locator('#sketch-palette').selectOption(palette);
    const nextBoard = boardFrames.nth(await boardFrames.count());
    await frame.locator('#drawing-preset-confirm').click();
    await nextBoard.and(page.locator('[aria-hidden="false"]:not([data-loading])')).waitFor({timeout: 65000});
    frame = nextBoard.contentFrame();
    await objects(0).waitFor();
    assert.equal(await frame.locator('#undo').isEnabled(), false);
    await frame.locator('#shape-tool').click();
    await frame.locator('[data-tool="shape:9"]').click();
    await frame.locator('#parameters-toggle').click();
    assert.equal(await frame.locator('#sketch-fill-color').inputValue(), color);
    await frame.locator('#shape-tool').click();
    await frame.locator('[data-tool="shape:4"]').click();
    await frame.locator('#connector-end-marker option[value="3"]:checked').waitFor({state: 'attached'});
    assert.equal(await frame.locator('#connector-start-marker').inputValue(), '1');
  };
  await createBoard('warm', '#fff1d6');
  await createBoard('blackWhite', '#ffffff');
  await frame.locator('#properties-close').click();
  await frame.locator('#board-toggle').click();
  await frame.locator('#switch-board').click();
  await frame.getByRole('button', {name: '旧画板', exact: true}).click();
  frame = page;
  await frame.locator('#demo-board-root[aria-hidden="false"]').waitFor({state:'attached'});
  await frame.locator('#tools').waitFor();
  assert.equal(await objects(1).count(), 1);
  assert.equal(await frame.locator('#zoom-level').innerText(), oldZoom);
  await frame.locator('#undo').click();
  await objects(0).waitFor();
  await frame.locator('#redo').click();
  await objects(1).waitFor();
  evidence.boards = 'warm and monochrome use independent empty sessions with open arrow defaults; old board retains title and History';

  const consumer = new URL('/flowchart-consumer.html', origin).href;
  await page.route(consumer, route => route.fulfill({contentType: 'text/html',
    body: '<!doctype html><style>body{margin:0}#board{width:100vw;height:100vh}</style><div id="board"></div>'}));
  await page.goto(consumer);
  await page.evaluate(async () => {
    const {createRuntime} = await import('./axiom.mjs');
    window.packets = [];
    window.sdk = await createRuntime({mount: document.querySelector('#board'), permission: 'localSingleUser',
      onOperation: bytes => packets.push(new Uint8Array(bytes))});
    // This independent consumer has an empty font catalog until the host loads its assets.
    const {loadDemoFonts} = await import('./demo-diagnostics.mjs');
    await loadDemoFonts(sdk);
  });
  const sdkEval = (fn, args) => page.evaluate(fn, args);
  const state = () => sdkEval(() => sdk.readState());
  const read = objectId => sdkEval(id => sdk.readConnector(id), objectId);
  const shape = async (name, from, to) => {
    const expected = (await state()).objects + 1;
    await sdkEval(name => sdk.selectShape(name), name);
    await draw(from, to);
    await page.waitForFunction(count => sdk.readState().objects === count, expected);
    await sdkEval(() => sdk.selectTool('select'));
    await page.mouse.click((from[0] + to[0]) / 2, (from[1] + to[1]) / 2);
    await page.waitForFunction(() => sdk.readSelection().kind === 1);
    const result = await sdkEval(() => sdk.readSelection());
    assert.equal(result.kind, 1);
    return result.primary;
  };
  const decision = await shape('diamond', [180, 220], [360, 360]);
  const io = await shape('parallelogram', [730, 220], [930, 360]);
  const fonts = await sdkEval(async () => {
    const {resolveDemoDrawingPreset} = await import('./api/demo-controls.mjs');
    const catalog = sdk.text.fonts().entries;
    const preset = resolveDemoDrawingPreset('warm', catalog);
    const entry = catalog.find(entry => entry.id === preset.text.font);
    const fallback = catalog.find(font => font.id === entry.fallback);
    const before = sdk.readState();
    await sdk.text.setCreationDefaults(preset.text);
    const after = sdk.readState();
    return {entry, fallback, before, after};
  });
  assert.equal(fonts.entry.family, 'Excalifont');
  assert.match(fonts.fallback.family, /Xiaolai/i);
  assert.equal(fonts.before.generation, fonts.after.generation);
  assert.deepEqual(fonts.before.selected, fonts.after.selected);
  await sdkEval(async id => {
    await sdk.text.edit(id);
    await sdk.text.replace('输入 / Input');
    await sdk.text.finish();
  }, io);
  assert.equal((await sdkEval(() => sdk.text.read())).format.font, fonts.entry.id);
  await sdkEval(() => sdk.undo());
  assert.equal((await state()).objects, 2);
  await sdkEval(() => sdk.redo());

  const attached = await sdkEval(async ({start, end}) => (await sdk.createConnector({
    start: {objectId: start, port: 2}, end: {objectId: end, port: 4},
    routing: 2, startMarker: 3, endMarker: 5,
  })).objectId, {start: decision, end: io});
  const wire = await read(attached);
  assert.deepEqual(wire.route[0], [360, 290]);
  assert.deepEqual(wire.route.at(-1), [755, 290]);
  assert.equal(wire.startMarker, 3);
  assert.equal(wire.endMarker, 5);
  await sdkEval(({objectId, generation}) => sdk.setConnectorDecoration({objectId, generation, endMarker: 4}), wire);
  assert.equal((await read(attached)).startMarker, 3);
  assert.equal((await read(attached)).endMarker, 4);
  await assert.rejects(sdkEval(({objectId, generation}) => sdk.setConnectorDecoration({objectId, generation, endMarker: 1}), wire), /STALE/);
  assert.equal((await state()).primary, io);
  await sdkEval(() => sdk.resizeSelection(190, 150));
  await sdkEval(() => sdk.transformSelection([0.98, 0.20, -0.20, 0.98, 725, 230]));
  const relocated = await read(attached);
  assert.equal(relocated.start.objectId, decision);
  assert.equal(relocated.end.objectId, io);
  assert.deepEqual(relocated.route[0], wire.route[0]);
  assert.notDeepEqual(relocated.route.at(-1), wire.route.at(-1));

  const free = await sdkEval(async () => (await sdk.createConnector({
    start: {point: [440, 550]}, end: {point: [920, 550]}, routing: 1, startArrow: false, endArrow: true,
  })).objectId);
  await page.mouse.click(680, 550);
  await page.waitForFunction(id => sdk.readState().primary === id, free);
  const beforeDrag = await state();
  await draw([680, 550], [680, 430], false);
  await page.waitForFunction(id => sdk.readConnector(id).endpointEdit?.state === 'editing', free);
  assert.equal((await state()).generation, beforeDrag.generation);
  assert.equal((await read(free)).routing, 1);
  await sdkEval(() => sdk.canvas.dispatchEvent(new PointerEvent('pointercancel', {
    pointerId: 1, pointerType: 'mouse', isPrimary: true, bubbles: true,
  })));
  await page.mouse.up();
  await page.waitForFunction(id => sdk.readConnector(id).endpointEdit?.state === 'cancelled', free);
  assert.equal((await state()).generation, beforeDrag.generation);
  await draw([680, 550], [680, 425]);
  await page.waitForFunction(id => sdk.readConnector(id).routing === 3, free);
  const curve = await read(free);
  assert.equal(BigInt((await state()).generation), BigInt(beforeDrag.generation) + 1n);
  assert.deepEqual(curve.displayRoute[32], [680, 425]);
  await sdkEval(() => sdk.undo());
  assert.equal((await read(free)).routing, 1);
  await sdkEval(() => sdk.redo());
  assert.equal((await read(free)).bend, curve.bend);
  await sdkEval(({objectId, generation}) => sdk.setConnectorEndpoint({
    objectId, generation, side: 'end', endpoint: {point: [950, 580]},
  }), await read(free));
  assert.equal((await read(free)).bend, curve.bend);
  await sdkEval(() => sdk.lockSelection(true));
  await assert.rejects(sdkEval(objectId => sdk.setConnectorRouting({objectId, routing: 1}), free), /LOCKED/);
  await sdkEval(() => sdk.unlockSelection());
  for (const style of ['solid', 'dash', 'dot']) {
    await sdkEval(async style => {
      const {demoLineStylePatch} = await import('./api/demo-controls.mjs');
      await sdk.appearance.patch({...demoLineStylePatch(style, 5), strokeWidth: 5});
    }, style);
  }
  assert.equal(await sdkEval(async () => {
    await sdk.text.create(170, 700);
    await sdk.text.replace('流程图 / Flowchart');
    const font = sdk.text.read().format.font;
    await sdk.text.finish();
    return font;
  }), fonts.entry.id);

  const saved = await sdkEval(async free => {
    const {createRuntime} = await import('./axiom.mjs');
    const metadata = {generation: sdk.readState().generation, documentRevision: '1', recoveryFrontier: [8,1,16,1,24,1]};
    const checkpoint = await sdk.captureSnapshot(metadata);
    const mount = () => {
      const element = document.createElement('div');
      element.style.cssText = 'position:absolute;left:-2000px;width:900px;height:700px';
      document.body.append(element);
      return element;
    };
    const documentId = sdk.readState().documentId;
    const restored = await createRuntime({mount: mount(), documentId, permission: 'localSingleUser',
      restore: {bytes: checkpoint.bytes, metadata: {...metadata, checkpointDigest: checkpoint.checkpointDigest, resourceBinding: '1'}}});
    const synced = await createRuntime({mount: mount(), documentId, permission: 'localSingleUser'});
    try {
      for (const packet of packets) await synced.applyRemoteOperation(packet);
      // Both transports carry resource references. Supply the bytes to each receiver.
      for (const receiver of [restored, synced]) {
        for (const {resourceId} of receiver.resources.list().entries) {
          const bytes = sdk.resources.readBytes(sdk.resources.token(resourceId));
          await receiver.resources.publish(receiver.resources.token(resourceId), bytes);
        }
      }
      const image = runtime => runtime.exportImage({format: 'png', bounds: [130,180,980,610], padding: 0});
      const checks = await Promise.all([sdk, restored, synced].map(async (runtime, index) => {
        const result = await image(runtime).catch(error => {
          throw new Error(`${['original', 'restored', 'synced'][index]} export failed: ${error.message}`);
        });
        const hash = [...new Uint8Array(await crypto.subtle.digest('SHA-256', result.bytes))];
        const wire = runtime.readConnector(free);
        return {hash, count: runtime.readState().objects, route: wire.routing, bend: wire.bend, marker: wire.endMarker};
      }));
      return {checks, png: [...(await image(sdk)).bytes], packets: packets.length};
    } finally {
      await restored.close();
      await synced.close();
    }
  }, free);
  assert.deepEqual(saved.checks[1], saved.checks[0]);
  assert.deepEqual(saved.checks[2], saved.checks[0]);
  await fs.writeFile(path.join(out, 'flowchart.png'), Buffer.from(saved.png));
  evidence.flowchart = {components: saved.checks[0].count, appliedPackets: saved.packets, bend: curve.bend,
    verified: 'drag preview, cancel, single commit, undo, redo, lock, independent markers, identical snapshot and remote PNG'};
  assert.deepEqual(errors, []);
  console.log(JSON.stringify(evidence, null, 2));
  await fs.writeFile(path.join(out, 'web-verification.json'), JSON.stringify(evidence, null, 2));
} finally {
  await browser.close();
}

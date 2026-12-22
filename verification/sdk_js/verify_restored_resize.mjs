import { chromium } from 'playwright';
import assert from 'node:assert/strict';
import path from 'node:path';

const [, , sdk, backend, prefix] = process.argv;
assert.ok(
  sdk && backend && prefix,
  'Usage: node verify_restored_resize.mjs <installed-js> <metal|swiftshader> <screenshot-prefix>',
);
const browser = await chromium.launch({
  channel: 'chrome',
  args: ['--use-angle=' + backend, '--enable-unsafe-swiftshader'],
});
try {
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const errors = [];
  page.on('pageerror', (error) => errors.push(error.message));
  await page.route('https://sdk.test/**', (route) => {
    const file = new URL(route.request().url()).pathname.slice(1);
    return file
      ? route.fulfill({ path: path.join(sdk, file) })
      : route.fulfill({
          contentType: 'text/html',
          body: '<!doctype html><body style="margin:0"><div style="height:100vh"></div>',
        });
  });
  await page.goto('https://sdk.test/');
  const renderer = await page.evaluate(async () => {
    const { createRuntime } = await import('/axiom.mjs');
    window.framesSeen = 0;
    window.sdkErrors = [];
    window.runtime = await createRuntime({
      mount: document.querySelector('div'),
      permission: 'localSingleUser',
      onFrame: () => framesSeen++,
      onError: (e) => sdkErrors.push(e.message),
    });
    await runtime.setBackground({ ...runtime.readBackground(), mode: 'grid' });
    const gl = document.querySelector('canvas').getContext('webgl2');
    return [
      runtime.readBuildInfo().sdkVersion,
      runtime.readBuildInfo().sourceRevision,
      gl.getParameter(gl.getExtension('WEBGL_debug_renderer_info').UNMASKED_RENDERER_WEBGL),
      runtime.readBackground(),
    ];
  });
  console.log(browser.version(), renderer);
  assert.match(renderer[2], new RegExp(backend, 'i'));
  async function draw(y, checkPreview = false) {
    await page.mouse.move(80, y);
    await page.mouse.down();
    await page.mouse.move(260, y + 90, { steps: 12 });
    if (checkPreview) {
      await page.waitForFunction(
        () => getComputedStyle(document.querySelectorAll('canvas')[1]).visibility === 'visible',
        null,
        { timeout: 3000 },
      );
      await page.screenshot({ path: prefix + 'preview.png' });
    }
    await page.mouse.up();
    await page.waitForTimeout(350);
  }
  await page.evaluate(() => runtime.selectShape('rectangle'));
  await draw(100);
  await page.evaluate(async () => {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 100;
    const c = canvas.getContext('2d');
    c.fillStyle = 'red';
    c.fillRect(0, 0, 100, 100);
    await runtime.importImage(
      new Uint8Array(await (await new Promise((resolve) => canvas.toBlob(resolve))).arrayBuffer()),
      'image/png',
    );
  });
  await page.evaluate(() => runtime.selectTool('ink'));
  await draw(230);
  await page.evaluate(async () => {
    const { documentId, generation } = runtime.readState();
    const metadata = { documentRevision: '1', recoveryFrontier: [8, 1, 16, 1, 24, 1] };
    const { bytes, checkpointDigest } = await runtime.captureSnapshot({ ...metadata, generation });
    const catalog = runtime.resources.list();
    const data = catalog.entries.map((e) => runtime.resources.readBytes(e.token));
    await runtime.close();
    const { createRuntime } = await import('/axiom.mjs');
    window.runtime = await createRuntime({
      mount: document.querySelector('div'),
      permission: 'localSingleUser',
      documentId,
      restore: { bytes, metadata: { ...metadata, checkpointDigest, resourceBinding: '1' } },
      onFrame: () => framesSeen++,
      onError: (e) => sdkErrors.push(e.message),
    });
    for (const [i, e] of catalog.entries.entries())
      await runtime.resources.publish(runtime.resources.token(e.resourceId), data[i]);
  });
  // Restore leaves a tile framebuffer bound on the canonical context.
  // Check composited pixels: successful frames and exports alone missed #190.
  const cycle = [
    [767, 1024],
    [768, 1024],
    [769, 1024],
    [390, 844],
    [1280, 800],
  ];
  let reference,
    previous = 0;
  for (const [i, [width, height]] of [[1280, 800], ...cycle, ...cycle].entries()) {
    await page.setViewportSize({ width, height });
    await page.waitForTimeout(550);
    const state = await page.evaluate(() => {
      const { camera, surface, objects } = runtime.readState();
      return {
        camera,
        surface,
        objects,
        framesSeen,
        dpr: devicePixelRatio,
        sizes: Array.from(document.querySelectorAll('canvas'), (c) => [c.width, c.height]),
      };
    });
    assert.deepEqual(state.camera, { scale: 1, x: 0, y: 0 });
    assert.deepEqual(state.surface, { available: true, width, height });
    assert.equal(state.objects, 3);
    assert.equal(state.dpr, 1);
    assert.deepEqual(state.sizes, [
      [width, height],
      [width, height],
    ]);
    assert.ok(state.framesSeen > previous);
    previous = state.framesSeen;
    const png = await page.screenshot({ path: prefix + i + '.png' });
    const pixels = await page.evaluate(async (encoded) => {
      const bitmap = await createImageBitmap(await (await fetch('data:image/png;base64,' + encoded)).blob());
      const ctx = new OffscreenCanvas(380, 400).getContext('2d');
      ctx.drawImage(bitmap, 0, 0);
      const data = ctx.getImageData(0, 0, 380, 400).data;
      let grid = 0,
        content = 0;
      for (let j = 0; j < data.length; j += 4) {
        if (data[j] < 180) content++;
        else if (data[j] < 250) grid++;
      }
      return { grid, content };
    }, png.toString('base64'));
    console.log(i, state.surface, state.framesSeen, pixels);
    assert.ok(pixels.grid > 5000 && pixels.content > 5000);
    const crop = await page.screenshot({ clip: { x: 0, y: 0, width: 380, height: 400 } });
    reference ??= crop;
    assert.ok(crop.equals(reference), 'Object and grid pixels moved after resize');
    if (i % 5 === 1 || (i % 5 === 0 && i)) {
      await page.waitForTimeout(1600);
      assert.ok(png.equals(await page.screenshot()));
    }
  }
  const exportPng = () =>
    page.evaluate(async () =>
      Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', (await runtime.exportImage()).bytes))),
    );
  const before = await exportPng();
  await page.evaluate(() => runtime.selectTool('ink'));
  await draw(380, true);
  const edited = await exportPng();
  assert.notDeepEqual(edited, before);
  await page.evaluate(() => runtime.undo());
  await page.waitForTimeout(350);
  assert.deepEqual(await exportPng(), before);
  assert.deepEqual(errors, []);
  assert.deepEqual(await page.evaluate(() => sdkErrors), []);
  console.log('Edit, export and undo passed');
} finally {
  await browser.close();
}

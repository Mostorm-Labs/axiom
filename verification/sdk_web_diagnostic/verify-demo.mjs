// Exercise the actual diagnostic controls and the matched Web/WASM engine.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';
import {readBoardFile} from './board-file.mjs';
import {verifyWebResourcePolicy} from './web-resource-policy.mjs';

const [url, output, mode] = process.argv.slice(2);
const diagnosticsOnly = mode === '--diagnostics-only';
const launch = () => chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true,
  args: ['--no-proxy-server'],
});
let browser = await launch();
const hash = bytes => createHash('sha256').update(bytes).digest('hex');

try {
  const page = await browser.newPage({viewport: {width: 1240, height: 900}, acceptDownloads: true,
    ignoreHTTPSErrors: true, deviceScaleFactor: 1});
  const errors = [];
  const failedRequests = [];
  function observe(container) {
    container.on('pageerror', error => errors.push(error.stack ?? error.message));
    container.on('requestfailed', request => failedRequests.push(
      `${new URL(request.url()).pathname} ${request.failure()?.errorText}`));
  }
  observe(page);
  const activeFrame = 'iframe.axiom-demo-board-frame[aria-hidden="false"]:not([data-loading])';
  let board = page;
  async function waitForObjects(count, container = board) {
    const status = container.locator('#status');
    try {
      await container.locator(`#status[data-objects="${count}"]`).waitFor({timeout: 45000});
    } catch (cause) {
      const summary = await status.textContent({timeout: 1000}).catch(() => '(missing status)');
      throw new Error(`Expected ${count} objects. Demo status: ${summary}. Page errors: ${errors.join('\n')}. Failed requests: ${failedRequests.join(', ')}`, {cause});
    }
  }

  async function changeProfile(value, expected) {
    await showDiagnostics();
    await board.locator('#cache-profile').selectOption(value);
    await board.locator('#apply-cache').click();
    const next = page.frameLocator(activeFrame);
    await next.locator('#diagnostic-status').filter({hasText: '已应用缓存档位'}).waitFor({timeout: 45000});
    board = next;
    assert.equal(await board.locator('#cache-profile').inputValue(), value);
    assert.equal(await board.locator('#limits').textContent(), expected);
    await waitForObjects(4);
  }

  async function download(button, container = board) {
    const downloaded = page.waitForEvent('download', {timeout: 30000});
    await container.locator(button).click();
    return fs.readFile(await (await downloaded).path());
  }

  async function exportPicture() {
    await closeDiagnostics();
    await showBoardMenu();
    await board.locator('#export-open').click();
    return download('#export-image', board);
  }
  async function showBoardMenu(container = board) {
    if (!await container.locator('#board-tools').isVisible()) await container.locator('#board-toggle').click();
  }
  async function showDiagnostics(container = board) {
    if (await container.locator('#diagnostic-content').isVisible()) return;
    if (!await container.locator('#properties').isVisible()) await container.locator('#parameters-toggle').click();
    await container.locator('#debug-tab-diagnostics').click({timeout:5000});
    await container.locator('#diagnostic-content').waitFor();
  }
  async function closeDiagnostics(container = board) {
    if (await container.locator('#diagnostic-tools').isVisible()) await container.locator('#diagnostic-close').click();
    else if (await container.locator('#diagnostic-page').isVisible()) await container.locator('#properties-close').click();
  }
  async function downloadBoard() {
    await showDiagnostics();
    return download('#debug-export');
  }
  async function showParameters() {
    if (!await board.locator('#properties').isVisible()) await board.locator('#parameters-toggle').click();
  }

  async function contents(bytes) {
    const boardFile = await readBoardFile(new Blob([bytes]));
    const {documentId, camera} = boardFile.header;
    const resources = [];
    for (const [id, payload] of boardFile.resources)
      resources.push([id, payload.builtinSha256?.slice('sha256:'.length) ?? hash(Buffer.from(await payload.arrayBuffer()))]);
    return {
      documentId, camera, resources,
      canonical: hash(Buffer.from(await boardFile.snapshot.arrayBuffer())),
    };
  }

  async function hasLaserAt(x, y) {
    const clip = {x: Math.round(x) - 2, y: Math.round(y) - 2, width: 5, height: 5};
    const png = await page.screenshot({clip});
    return page.evaluate(async bytes => {
      const image = await createImageBitmap(new Blob([new Uint8Array(bytes)], {type: 'image/png'}));
      const ctx = new OffscreenCanvas(image.width, image.height).getContext('2d');
      ctx.drawImage(image, 0, 0);
      image.close();
      const {data} = ctx.getImageData(0, 0, ctx.canvas.width, ctx.canvas.height);
      for (let i = 0; i < data.length; i += 4) {
        if (data[i] - data[i + 1] > 40 && data[i] - data[i + 2] > 40) return true;
      }
      return false;
    }, Array.from(png));
  }

  // A pointer release can precede presentation. Only positive samples wait for
  // a frame, leaving the fade deadline and all absence checks unchanged.
  async function laserAppearsAt(x, y) {
    const deadline = Date.now() + 500;
    do {
      if (await hasLaserAt(x, y)) return true;
      await page.waitForTimeout(16);
    } while (Date.now() < deadline);
    return false;
  }

  await page.goto(url);
  await waitForObjects(0);
  // Keep the synthetic platform hints in a separate document, away from the Demo.
  const policyPage = await browser.newPage({ignoreHTTPSErrors: true});
  try {
    const sandbox = new URL('./policy-check.html', page.url()).href;
    await policyPage.route(sandbox, route => route.fulfill({contentType: 'text/html', body: '<!doctype html><body>'}));
    await policyPage.goto(sandbox);
    await policyPage.evaluate(verifyWebResourcePolicy, new URL('./axiom.mjs', page.url()).href);
  } finally {
    await policyPage.close();
  }
  const profiles = await page.evaluate(async () => {
    const {createRuntime, createController} = await import('./axiom.mjs');
    const mount = document.createElement('div');
    Object.assign(mount.style, {position: 'fixed', width: '64px', height: '64px', visibility: 'hidden'});
    document.body.append(mount);
    try {
      const facts = {};
      for (const profile of ['default', 'low', 'medium', 'high', 'higher', 'extreme', 'maximum', 'ultra', 'unlimited']) {
        const options = {mount, builtinFonts: false,
          diagnostics: profile === 'default' ? undefined : {cacheProfile: profile}};
        const runtime = await createRuntime(options);
        facts[profile] = runtime.diagnostics.readCacheProfile();
        if (runtime.readBuildInfo().features.diagnosticCacheProfiles !== 1) throw new Error('Missing build capability');
        if (runtime.readBuildInfo().features.diagnosticCacheUsage !== 1) throw new Error('Missing cache usage capability');
        facts.usage = runtime.diagnostics.readCacheUsage();
        await runtime.close();
        try { runtime.diagnostics.readCacheProfile(); throw new Error('Accepted closed Runtime'); }
        catch (error) { if (error.code !== 'CLOSED') throw error; }
      }
      for (const diagnostics of [null, {cacheProfile: 2}, {cacheProfile: 'default'}, {limit: 0}]) {
        try { await createRuntime({mount, diagnostics}); throw new Error('Accepted invalid cache configuration'); }
        catch (error) { if (error.code !== 'INVALID_ARGUMENT') throw error; }
        if (mount.childNodes.length) throw new Error('Invalid configuration modified the mount');
      }
      const controller = await createController({mount, builtinFonts: false, diagnostics: {cacheProfile: 'unlimited'}});
      facts.controller = await controller.diagnostics.readCacheProfile();
      facts.controllerUsage = await controller.diagnostics.readCacheUsage();
      await controller.close();
      try { await controller.diagnostics.readCacheUsage(); throw new Error('Accepted closed Controller'); }
      catch (error) { if (error.code !== 'CLOSED') throw error; }
      return facts;
    } finally {
      mount.remove();
    }
  });
  assert(profiles.default.limits.sharedBytes > 0);
  const mib = 1024 * 1024;
  const supportedProfiles = ['low', 'medium', 'high', 'higher', 'extreme', 'maximum', 'ultra', 'unlimited'];
  for (const [profile, optional, shared, entry] of [
    ['low', 32, 96, 8], ['medium', 128, 256, 32], ['high', 256, 512, 64],
    ['higher', 384, 768, 96], ['extreme', 512, 1024, 128], ['maximum', 768, 1536, 192],
    ['ultra', 1024, 2048, 256],
  ]) assert.deepEqual(profiles[profile], {profile, supportedProfiles,
    limits: {optionalBytes: optional * mib, sharedBytes: shared * mib, entryBytes: entry * mib}});
  assert.deepEqual(profiles.unlimited, {profile: 'unlimited', supportedProfiles,
    limits: {optionalBytes: null, sharedBytes: null, entryBytes: null}});
  assert.deepEqual(profiles.controller, profiles.unlimited);
  for (const usage of [profiles.usage, profiles.controllerUsage]) {
    assert.match(usage.canonicalBytes, /^\d+$/);
    assert.match(usage.previewBytes, /^\d+$/);
  }
  const canvas = board.locator('#canvas');
  const geometry = await canvas.boundingBox();
  const {x, y} = geometry;
  assert.equal(await page.locator('#cache-profile').isVisible(),false);
  await showDiagnostics();
  assert(await page.locator('#cache-profile').isVisible());
  await board.locator('#cache-usage').scrollIntoViewIfNeeded();
  await board.locator('#cache-usage').filter({hasText: /SDK 渲染占用 · 画板 [\d.]+ MiB · 预览 [\d.]+ MiB/}).waitFor();
  for (const [value, label] of [['higher', '更高'], ['extreme', '极高'], ['maximum', '最高'],
    ['ultra', '超高'], ['unlimited', '不设上限']]) {
    assert.equal(await board.locator(`#cache-profile option[value="${value}"]`).textContent(), label);
  }
  assert.equal(await page.locator('#cache-profile').inputValue(), 'default');
  assert.deepEqual(await canvas.boundingBox(),geometry);
  await closeDiagnostics();

  if (!diagnosticsOnly) {
    const tailLength = board.locator('#ink-laserTailLength');
    const lifetime = board.locator('#ink-laserFadeMs');
    assert(!await tailLength.isVisible() && !await lifetime.isVisible(), 'laser controls only belong to the laser brush');
    await board.locator('[data-tool="tool:0"]').click();
    await board.locator('[data-brush="laser-transient"]').click();
    await showParameters();
    await tailLength.waitFor({timeout: 3000});
    await lifetime.waitFor({timeout: 3000});
    // The Demo starts from the catalog's laser preset, as checked by the native Session.
    assert.equal(await tailLength.inputValue(), '1500');
    assert.equal(await lifetime.inputValue(), '1500');
    const drawLaser = async row => {
      await page.mouse.move(x + 320, y + row);
      await page.mouse.down();
      await page.mouse.move(x + 640, y + row, {steps: 16});
      await page.mouse.up();
    };
    await lifetime.fill('3000');
    await tailLength.fill('80');
    await drawLaser(320);
    assert(await laserAppearsAt(x + 632, y + 320), 'short tail must still draw near its tip');
    assert(!await hasLaserAt(x + 440, y + 320), 'short tail must drop the older part of the stroke');
    await showParameters();
    await tailLength.fill('600');
    await drawLaser(385);
    assert(await laserAppearsAt(x + 440, y + 385), 'long tail must keep more of the stroke visible');

    await showParameters();
    await lifetime.fill('100');
    await drawLaser(450);
    await page.waitForTimeout(250);
    assert(!await hasLaserAt(x + 632, y + 450), 'short lifetime must fade the trail');
    await showParameters();
    await lifetime.fill('1200');
    await drawLaser(515);
    await page.waitForTimeout(250);
    assert(await hasLaserAt(x + 632, y + 515), 'long lifetime must retain the trail for the same pause');

    // Send three sparse confirmed observations, leaving the turn to the renderer.
    await showParameters();
    await board.locator('#ink-size').fill('9');
    await lifetime.fill('3000');
    // The sampled corner at x=1030 is under the right-hand inspector.
    await board.locator('#parameters-toggle').click();
    await board.locator('#properties').waitFor({state: 'hidden'});
    await page.mouse.move(x + 840, y + 330);
    await page.mouse.down();
    await page.mouse.move(x + 1030, y + 330);
    await page.mouse.move(x + 1030, y + 520);
    await page.mouse.up();
    assert(await laserAppearsAt(x + 1016, y + 344), 'sparse turn should draw through the rounded bend');
    assert(!await hasLaserAt(x + 1030, y + 330), 'the sharp corner of the sampled polyline should be rounded away');
    assert(await hasLaserAt(x + 1030, y + 520), 'the laser tip must reach the last pointer sample');

    await waitForObjects(0);
    await showBoardMenu();
    assert(await board.locator('#undo').isDisabled(), 'laser tuning and drawing must not create undo entries');
    await board.locator('[data-tool="tool:0"]').click();
    await board.locator('[data-brush="round-handdrawn"]').click();
    await tailLength.waitFor({state: 'hidden'});
    await lifetime.waitFor({state: 'hidden'});
    assert.equal(await board.locator('#status').getAttribute('data-error'), 'false');
  }

  const selectRectangle = async () => {
    await board.locator('#shape-tool').click();
    await board.locator('#shape-options [data-tool="shape:0"]').click();
  };
  await selectRectangle();
  await page.mouse.move(x + 200, y + 250);
  await page.mouse.down();
  await page.mouse.move(x + 260, y + 302, {steps: 10});
  await page.mouse.up();
  await waitForObjects(1);

  await selectRectangle();
  await board.locator('#shape-tool[aria-pressed="true"]').waitFor();
  await page.mouse.move(x + 280, y + 254);
  const clip = {x: Math.round(x + 266), y: Math.round(y + 247), width: 8, height: 6};
  let guideVisible = false;
  for (let attempt = 0; attempt < 8 && !guideVisible; ++attempt) {
    const png = await page.screenshot({clip});
    guideVisible = await page.evaluate(async bytes => {
      const image = await createImageBitmap(new Blob([new Uint8Array(bytes)], {type: 'image/png'}));
      const ctx = new OffscreenCanvas(image.width, image.height).getContext('2d');
      ctx.drawImage(image, 0, 0);
      const {data} = ctx.getImageData(0, 0, image.width, image.height);
      for (let i = 0; i < data.length; i += 4) {
        if (data[i + 2] - data[i] > 40 && data[i + 2] - data[i + 1] > 40) return true;
      }
      return false;
    }, Array.from(png));
  }
  assert(guideVisible, 'creation preview must draw the alignment guide in the gap');
  await page.mouse.click(x + 280, y + 254);
  await waitForObjects(2);
  assert.equal(await board.locator('#status').getAttribute('data-error'), 'false');

  await board.locator('[data-tool="tool:4"]').click();
  await page.mouse.click(x + 380, y + 415);
  await board.locator('textarea:focus').waitFor({state: 'attached', timeout: 10000});
  await page.keyboard.insertText('复现画板 Debug 101');
  await page.keyboard.press('Control+Enter');
  await waitForObjects(3);

  const png = Buffer.from(await page.evaluate(async () => {
    const canvas = new OffscreenCanvas(48, 32);
    const ctx = canvas.getContext('2d');
    ctx.fillStyle = '#08756c';
    ctx.fillRect(0, 0, 48, 32);
    ctx.fillStyle = '#fb8634';
    ctx.fillRect(10, 4, 28, 24);
    return Array.from(new Uint8Array(await (await canvas.convertToBlob()).arrayBuffer()));
  }));
  await board.locator('#file').setInputFiles({name: 'fixture.png', mimeType: 'image/png', buffer: png});
  await waitForObjects(4);

  await showBoardMenu();
  await board.locator('#background-open').click();
  await board.locator('#background-mode').selectOption('notebook');
  assert.equal(await board.locator('#background-color').inputValue(), '#fffefd');
  await board.locator('#background-cancel').click();
  await board.locator('#background-open').click();
  assert.equal(await board.locator('#background-mode').inputValue(), 'plain');
  await board.locator('#background-mode').selectOption('parchment');
  assert.equal(await board.locator('#background-color').inputValue(), '#f3dfb5');
  await board.locator('#background-apply').click();
  await board.locator('#background-panel[open]').waitFor({state: 'hidden'});
  await page.mouse.move(x + 736, y + 605);
  await page.mouse.wheel(65, -35);

  const picture = hash(await exportPicture());
  const boardBytes = await downloadBoard();
  await fs.mkdir(output, {recursive: true});
  await fs.writeFile(path.join(output, 'shared.axiom-debug'), boardBytes);
  const original = await contents(boardBytes);
  const compact = await readBoardFile(new Blob([boardBytes]));
  assert(original.resources.some(([, digest]) => digest === hash(png)), 'embedded source image');
  assert(original.resources.length > 1, 'snapshot should include installed font resource IDs');
  assert([...compact.resources.values()].some(resource => resource.builtinSha256), 'built-in fonts are SHA-256 references');
  assert.deepEqual(original.camera, {scale: 1, x: -65, y: 35});

  await changeProfile('low', '缓存 32 MiB · 共享上限 96 MiB · 单项 8 MiB');
  await page.evaluate(() => document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Tab'})));
  assert.deepEqual(await contents(await downloadBoard()), original);
  assert.equal(hash(await exportPicture()), picture);
  await changeProfile('medium', '缓存 128 MiB · 共享上限 256 MiB · 单项 32 MiB');
  assert.deepEqual(await contents(await downloadBoard()), original);
  assert.equal(hash(await exportPicture()), picture);
  await changeProfile('ultra', '缓存 1024 MiB · 共享上限 2048 MiB · 单项 256 MiB');
  assert.equal((await readBoardFile(new Blob([await downloadBoard()]))).header.cacheProfile, 'ultra');
  await changeProfile('unlimited', '缓存 不限 · 共享上限 不限 · 单项 不限');
  const unlimitedBytes = await downloadBoard();
  assert.equal((await readBoardFile(new Blob([unlimitedBytes]))).header.cacheProfile, 'unlimited');
  assert.deepEqual(await contents(unlimitedBytes), original);

  const corrupt = Buffer.from(boardBytes);
  corrupt[corrupt.length - 1] ^= 0xff;
  await showDiagnostics();
  await board.locator('#debug-file').setInputFiles({
    name: 'damaged.axiom-debug', mimeType: 'application/octet-stream', buffer: corrupt,
  });
  await board.locator('#diagnostic-status[data-error="true"]').waitFor({timeout: 45000});
  await waitForObjects(4);
  assert.deepEqual(await contents(await downloadBoard()), original);

  // Start the receiving device with its own browser process and device scale.
  await browser.close();
  browser = await launch();
  const fresh = await browser.newPage({viewport: {width: 1150, height: 790}, acceptDownloads: true,
    ignoreHTTPSErrors: true, deviceScaleFactor: 2});
  observe(fresh);
  await fresh.goto(url);
  const newBoard = fresh.frameLocator(activeFrame);
  await waitForObjects(0, fresh);
  await showDiagnostics(fresh);
  await fresh.locator('#cache-profile').selectOption('low');
  await fresh.locator('#debug-file').setInputFiles({
    name: 'shared.axiom-debug', mimeType: 'application/octet-stream', buffer: unlimitedBytes,
  });
  await newBoard.locator('#diagnostic-status').filter({hasText: '画板已从诊断文件恢复'}).waitFor({timeout: 45000});
  assert.equal(await newBoard.locator('#cache-profile').inputValue(), 'low');
  await waitForObjects(4,newBoard);
  await closeDiagnostics(newBoard);
  await showBoardMenu(newBoard);
  await newBoard.locator('#background-open').click();
  assert.equal(await newBoard.locator('#background-mode').inputValue(), 'parchment');
  assert.equal(await newBoard.locator('#background-color').inputValue(), '#f3dfb5');
  await newBoard.locator('#background-cancel').click();
  await showDiagnostics(newBoard);
  const freshExport = fresh.waitForEvent('download');
  await newBoard.locator('#debug-export').click();
  assert.deepEqual(await contents(await fs.readFile(await (await freshExport).path())), original);

  assert.deepEqual(errors, []);

  const observation = {url, chrome: browser.version(), fileBytes: boardBytes.byteLength,
    resourceCount: original.resources.length, canonicalSha256: original.canonical,
    imageExportSha256: picture, sameSnapshotAndResourcesAcrossPresets: true,
    imageExportMatchesAfterRestore: true, secondBrowserContextAtDifferentDpr: true,
    corruptResourcePreservedOpenBoard: true, creationAlignmentGuideVisible: true,
    ...(diagnosticsOnly ? {} : {laserTrailLengthAndLifetimeTuned: true, sparseLaserTurnRounded: true}),
    diagnosticPanelKeepsCanvasSize: true, profiles, importedUnlimitedFileWithLowProfile: true,
    paperBackgroundRestored: true};
  await fs.writeFile(path.join(output, 'browser.json'), JSON.stringify(observation, null, 2) + '\n');
  console.log(JSON.stringify(observation, null, 2));
} finally {
  await browser.close();
}

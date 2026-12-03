// Exercise the actual diagnostic controls and the matched Web/WASM engine.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';
import {readBoardFile} from './board-file.mjs';

const [url, output] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true,
  args: ['--no-proxy-server'],
});
const hash = bytes => createHash('sha256').update(bytes).digest('hex');

try {
  const page = await browser.newPage({viewport: {width: 1240, height: 900}, acceptDownloads: true,
    ignoreHTTPSErrors: true, deviceScaleFactor: 1});
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  const board = page.frameLocator('#debug-board iframe:not([data-loading])');
  const waitForObjects = count => board.locator('#status').filter({
    hasText: new RegExp('^' + count + ' objects'),
  }).waitFor({timeout: 15000});

  async function awaitLimits(expected) {
    await page.waitForFunction(value => {
      const status = document.getElementById('diagnostic-status');
      if (status.dataset.error === 'true') throw new Error(status.textContent);
      return document.getElementById('limits').textContent === value;
    }, expected, {timeout: 45000});
  }

  async function changeProfile(value, expected) {
    await showDiagnostics();
    await page.locator('#cache-profile').selectOption(value);
    await page.locator('#apply-cache').click();
    await awaitLimits(expected);
    await waitForObjects(4);
  }

  async function download(button, container = page) {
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
  async function showDiagnostics(host = page, container = board) {
    if (await host.locator('#diagnostic-tools').isVisible()) return;
    await showBoardMenu(container);
    await container.locator('#diagnostic-open').click({timeout:5000});
    await host.locator('#diagnostic-tools[open]').waitFor();
  }
  async function closeDiagnostics(host = page) {
    if (await host.locator('#diagnostic-tools').isVisible()) await host.locator('#diagnostic-close').click();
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

  await page.goto(url);
  await awaitLimits('缓存 256 MiB · 共享上限 512 MiB · 单项 64 MiB');
  await waitForObjects(0);
  const canvas = board.locator('#canvas');
  const geometry = await canvas.boundingBox();
  const {x, y} = geometry;
  assert.equal(await page.locator('#cache-profile').isVisible(),false);
  await showDiagnostics();
  assert(await page.locator('#cache-profile').isVisible());
  assert.deepEqual(await canvas.boundingBox(),geometry);
  await closeDiagnostics();

  const tailLength = board.locator('#ink-laserTailLength');
  const lifetime = board.locator('#ink-laserFadeMs');
  assert(!await tailLength.isVisible() && !await lifetime.isVisible(), 'laser controls only belong to the laser brush');
  await board.locator('[data-tool="tool:0"]').click();
  await board.locator('[data-brush="laser-transient"]').click();
  await showParameters();
  await tailLength.waitFor({timeout: 3000});
  await lifetime.waitFor({timeout: 3000});
  assert.equal(await tailLength.inputValue(), '300');
  assert.equal(await lifetime.inputValue(), '1000');
  const drawLaser = async row => {
    await page.mouse.move(x + 320, y + row);
    await page.mouse.down();
    await page.mouse.move(x + 640, y + row, {steps: 16});
    await page.mouse.up();
  };
  await lifetime.fill('3000');
  await tailLength.fill('80');
  await drawLaser(320);
  assert(await hasLaserAt(x + 632, y + 320), 'short tail must still draw near its tip');
  assert(!await hasLaserAt(x + 440, y + 320), 'short tail must drop the older part of the stroke');
  await showParameters();
  await tailLength.fill('600');
  await drawLaser(385);
  assert(await hasLaserAt(x + 440, y + 385), 'long tail must keep more of the stroke visible');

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
  await page.mouse.move(x + 840, y + 330);
  await page.mouse.down();
  await page.mouse.move(x + 1030, y + 330);
  await page.mouse.move(x + 1030, y + 520);
  await page.mouse.up();
  assert(await hasLaserAt(x + 1016, y + 344), 'sparse turn should draw through the rounded bend');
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

  await board.locator('#shape-tool').click();
  await page.mouse.move(x + 200, y + 250);
  await page.mouse.down();
  await page.mouse.move(x + 260, y + 302, {steps: 10});
  await page.mouse.up();
  await waitForObjects(1);

  await board.locator('#shape-tool').click();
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
  assert.deepEqual(await contents(await downloadBoard()), original);
  assert.equal(hash(await exportPicture()), picture);
  await changeProfile('medium', '缓存 128 MiB · 共享上限 256 MiB · 单项 32 MiB');
  assert.deepEqual(await contents(await downloadBoard()), original);
  assert.equal(hash(await exportPicture()), picture);

  const fresh = await browser.newPage({viewport: {width: 1150, height: 790}, acceptDownloads: true,
    ignoreHTTPSErrors: true, deviceScaleFactor: 2});
  fresh.on('pageerror', error => errors.push(error.message));
  await fresh.goto(url);
  const newBoard = fresh.frameLocator('#debug-board iframe:not([data-loading])');
  await newBoard.locator('#status').filter({hasText: /^0 objects/}).waitFor();
  await showDiagnostics(fresh,newBoard);
  await fresh.locator('#debug-file').setInputFiles({
    name: 'shared.axiom-debug', mimeType: 'application/octet-stream', buffer: boardBytes,
  });
  await fresh.locator('#diagnostic-status').filter({hasText: '画板已从诊断文件恢复'}).waitFor({timeout: 45000});
  await newBoard.locator('#status').filter({hasText: /^4 objects/}).waitFor();
  await closeDiagnostics(fresh);
  await showBoardMenu(newBoard);
  await newBoard.locator('#background-open').click();
  assert.equal(await newBoard.locator('#background-mode').inputValue(), 'parchment');
  assert.equal(await newBoard.locator('#background-color').inputValue(), '#f3dfb5');
  await newBoard.locator('#background-cancel').click();
  await showDiagnostics(fresh,newBoard);
  const freshExport = fresh.waitForEvent('download');
  await fresh.locator('#debug-export').click();
  assert.deepEqual(await contents(await fs.readFile(await (await freshExport).path())), original);

  const corrupt = Buffer.from(boardBytes);
  corrupt[corrupt.length - 1] ^= 0xff;
  await showDiagnostics();
  await page.locator('#debug-file').setInputFiles({
    name: 'damaged.axiom-debug', mimeType: 'application/octet-stream', buffer: corrupt,
  });
  await page.locator('#diagnostic-status[data-error="true"]').waitFor({timeout: 45000});
  await waitForObjects(4);
  assert.deepEqual(await contents(await downloadBoard()), original);
  assert.deepEqual(errors, []);

  const observation = {url, chrome: browser.version(), fileBytes: boardBytes.byteLength,
    resourceCount: original.resources.length, canonicalSha256: original.canonical,
    imageExportSha256: picture, sameSnapshotAndResourcesAcrossPresets: true,
    imageExportMatchesAfterRestore: true, secondBrowserContextAtDifferentDpr: true,
    corruptResourcePreservedOpenBoard: true, creationAlignmentGuideVisible: true,
    laserTrailLengthAndLifetimeTuned: true, sparseLaserTurnRounded: true, diagnosticPanelKeepsCanvasSize: true,
    paperBackgroundRestored: true};
  await fs.writeFile(path.join(output, 'browser.json'), JSON.stringify(observation, null, 2) + '\n');
  console.log(JSON.stringify(observation, null, 2));
} finally {
  await browser.close();
}

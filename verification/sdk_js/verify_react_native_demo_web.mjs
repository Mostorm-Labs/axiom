import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url, output] = process.argv.slice(2);
const root = new URL('.', url);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args: ['--no-proxy-server', '--enable-unsafe-swiftshader'],
});
try {
  const page = await browser.newPage({viewport: {width: 1180, height: 820}, deviceScaleFactor: 2, ignoreHTTPSErrors: true});
  page.setDefaultTimeout(10000);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  const sdkURL = new URL('axiom.mjs', root).href;
  await page.route(sdkURL, route => route.fulfill({
    contentType: 'text/javascript',
    body: `
      import {createController as open} from './test-upstream.mjs';
      export * from './test-upstream.mjs';
      export async function createController(options) {
        const controller = await open(options);
        (window.testControllers ??= []).push(controller);
        return controller;
      }
    `,
  }));
  await page.route(new URL('test-upstream.mjs', root).href, async route => {
    await route.fulfill({response: await route.fetch({url: sdkURL})});
  });

  const response = await page.goto(url);
  assert(response.ok(), 'The standalone React Native Web Demo page should be served');
  assert.match(await page.title(), /React Native Web/);
  const original = await page.request.get(new URL('example.html', root).href);
  assert(original.ok(), 'The HTML Demo should still be served alongside it');
  assert.match(await original.text(), /<title>Axiom SDK Demo<\/title>/);
  const state = async () => page.evaluate(() => window.testControllers[0].readState());
  const ready = (expected = {}) => page.waitForFunction(async ({objects, selected, canUndo, canRedo, finished}) => {
    const state = await window.testControllers?.[0]?.readState();
    return state?.surface.available &&
      (objects === undefined || state.objects === objects) &&
      (selected === undefined || state.selected.length === selected) &&
      (canUndo === undefined || state.canUndo === canUndo) &&
      (canRedo === undefined || state.canRedo === canRedo) &&
      (!finished || !state.text.phase);
  }, expected, {timeout: 25000});
  await ready();
  const button = (scope, name) => scope.getByRole('button', {name, exact: true});
  const dock = page.getByTestId('demo-dock');
  const tray = page.getByTestId('demo-brush-tools');
  const navigation = page.getByTestId('demo-board-navigation');
  const selection = page.getByTestId('shape-toolbar');
  const pen = button(tray, 'Pen');
  await pen.waitFor();
  const box = await pen.boundingBox();
  assert(box.width >= 44 && box.height >= 44, 'The tablet brush targets are at least 44 × 44');
  const trayBox = await tray.boundingBox();
  assert(Math.abs(trayBox.x + trayBox.width / 2 - 590) < 2, 'The tray is centered before the canvas has any content');
  assert(Math.abs(trayBox.y + trayBox.height - 800) < 2, 'The tray sits 20 px above the view bottom');
  const toolShell = await page.getByTestId('demo-dock-shell').boundingBox();
  const navigationShell = await page.getByTestId('demo-board-navigation-shell').boundingBox();
  assert.equal(toolShell.height, 44, 'The shared main toolbar shell is 44 px tall at tablet size');
  assert.equal(navigationShell.height, 38, 'The shared navigation shell is 38 px tall at tablet size');

  const draw = async ([x1, y1], [x2, y2]) => {
    await page.mouse.move(x1, y1);
    await page.mouse.down();
    await page.mouse.move(x2, y2, {steps: 12});
    await page.mouse.up();
  };
  const initialObjects = (await state()).objects;
  await button(tray, '钢笔').click();
  await page.waitForFunction(async () => (await window.testControllers[0].readBrushConfig())?.size === 8);
  await draw([330, 390], [480, 450]);
  await ready({objects: initialObjects + 1, canUndo: true});
  await button(dock, '图形').click();
  await button(page.getByTestId('demo-dock-panel'), '矩形').click();
  await draw([570, 275], [760, 400]);
  await ready({objects: initialObjects + 2, selected: 1});
  await selection.waitFor();
  const before = await state();
  await button(selection, '填充').click();
  const menu = page.getByTestId('demo-selection-menu');
  await menu.waitFor();
  const opened = await state();
  assert.deepEqual([opened.generation, opened.camera, opened.selected], [before.generation, before.camera, before.selected]);
  const menuBox = await menu.boundingBox();
  const selectionBox = await selection.boundingBox();
  assert(menuBox.y < selectionBox.y, 'The menu opens above a toolbar placed above the object');
  if (output) {
    await fs.mkdir(output, {recursive: true});
    await page.screenshot({path: path.join(output, 'rn-web-ipad-size-fill.png'), scale: 'css'});
  }
  await page.keyboard.press('Escape');
  await menu.waitFor({state: 'hidden'});
  assert.equal(await page.evaluate(() => document.activeElement.getAttribute('aria-label')), '填充');
  if (output) await page.screenshot({path: path.join(output, 'rn-web-ipad-size.png'), scale: 'css'});

  const resize = async (width, height) => {
    await page.setViewportSize({width, height});
    await page.waitForFunction(async ({width, height}) => {
      const {surface} = await window.testControllers[0].readState();
      return surface.width === width && surface.height === height;
    }, {width, height});
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  };
  const pageRail = page.getByTestId('demo-page-navigation');
  for (const [width, height] of [[736, 924], [390, 844]]) {
    await resize(width, height);
    if (output) await page.screenshot({path: path.join(output, `rn-web-${width}-portrait.png`), scale: 'css'});
    assert.equal(await page.getByTestId('demo-dock-shell').count(), 1,
      `At ${width} pixels the toolbar still uses the shared rounded shell`);
    await button(tray, '画笔颜色').waitFor();
    const penButton = await button(tray, 'Pen').boundingBox();
    assert(penButton.width >= 44 && penButton.height >= 44, 'Reflow keeps the brush target at least 44 × 44');
    const [toolbarBox, brushBox, leftRail, rightRail] = await Promise.all(
      [dock, tray, navigation, pageRail].map(region => region.boundingBox()));
    for (const region of [toolbarBox, brushBox, leftRail, rightRail]) {
      assert(region.x >= 0 && region.x + region.width <= width, 'Each tool group fits the viewport');
    }
    assert(Math.abs(brushBox.x + brushBox.width / 2 - width / 2) < 2, 'The reflowed brush tray is centered');
    assert(leftRail.x + leftRail.width <= rightRail.x, 'The navigation and page controls do not overlap');
    if (width === 736) {
      assert(leftRail.x + leftRail.width <= brushBox.x && brushBox.x + brushBox.width <= rightRail.x,
        'The portrait tablet fits three separate groups along the bottom');
      assert.equal(brushBox.y + brushBox.height, leftRail.y + leftRail.height);
      const zoom = navigation.getByRole('button', {name: /^缩放比例/});
      await zoom.click();
      await button(page.getByTestId('demo-dock-panel'), '适配').waitFor();
      await zoom.click();
    }
    const scrollbars = await tray.evaluate(element => [...element.querySelectorAll('div')]
      .filter(child => child.scrollWidth > child.clientWidth + 1 && ['auto', 'scroll'].includes(getComputedStyle(child).overflowX))
      .map(child => getComputedStyle(child).scrollbarWidth));
    assert.deepEqual(scrollbars, ['none'], 'Brush choices can scroll with the scrollbar hidden');
    const laser = button(tray, '激光笔');
    await laser.scrollIntoViewIfNeeded();
    const [laserBox, eraserBox] = await Promise.all([laser.boundingBox(), button(tray, '切换橡皮擦').boundingBox()]);
    assert(laserBox.x + laserBox.width <= eraserBox.x, 'Scrolling reaches the last brush without displacing the eraser');
  }
  await resize(1180, 820);
  const resized = await state();
  assert.deepEqual([resized.documentId, resized.generation, resized.objects, resized.selected],
    [before.documentId, before.generation, before.objects, before.selected], 'Reflow preserves the document, history and selection');

  await button(navigation, '撤销').click();
  await ready({objects: initialObjects + 1, canRedo: true});
  await button(navigation, '重做').click();
  await ready({objects: initialObjects + 2});

  await button(dock, '文字').click();
  await page.mouse.click(540, 530);
  const editor = page.getByRole('textbox', {name: 'Canvas text input'});
  await page.waitForFunction(() => document.activeElement?.getAttribute('aria-label') === 'Canvas text input');
  await editor.press('A');
  await editor.press('Enter');
  await editor.press('B');
  await page.waitForFunction(async () => {
    const snapshot = await window.testControllers[0].text.read();
    return String.fromCharCode(...snapshot.projection) === 'A\nB';
  });
  await editor.press('Control+Enter');
  await ready({objects: initialObjects + 3, finished: true});

  await button(dock, '插入').click();
  const choosing = page.waitForEvent('filechooser');
  await button(page.getByTestId('demo-dock-panel'), '图片').click();
  const png = await page.evaluate(() => {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 16;
    const context = canvas.getContext('2d');
    context.fillStyle = '#5483ba';
    context.fillRect(0, 0, 16, 16);
    return canvas.toDataURL('image/png').split(',')[1];
  });
  await (await choosing).setFiles({name: 'square.png', mimeType: 'image/png', buffer: Buffer.from(png, 'base64')});
  await ready({objects: initialObjects + 4, selected: 1});
  const identity = page.getByTestId('demo-board-identity');
  await button(identity, '菜单').click();
  await button(page.getByTestId('demo-dock-panel'), '导出').click();
  const downloading = page.waitForEvent('download');
  await button(page, '导出图片').click();
  const download = await downloading;
  assert.equal(download.suggestedFilename(), 'axiom-board.png');
  const exported = await fs.readFile(await download.path());
  assert.equal(exported.subarray(1, 4).toString(), 'PNG');
  await button(page, '导出图片').waitFor({state: 'hidden'});

  await button(identity, '重命名画板（无名称）').click();
  await page.getByRole('textbox', {name: '画板名称'}).fill('第一张画板');
  await button(page, '保存名称').click();
  const previous = await state();
  await button(identity, '菜单').click();
  await button(page.getByTestId('demo-dock-panel'), '新建画板').click();
  await button(page, '创建').click();
  await page.waitForFunction(async () => {
    const different = await window.testControllers?.[1]?.readState();
    return different?.surface.available && different.objects === 0;
  });
  await button(identity, '重命名画板（无名称）').waitFor();
  await button(identity, '菜单').click();
  await button(page.getByTestId('demo-dock-panel'), '切换画板').click();
  await button(page, '第一张画板').click();
  await button(identity, '重命名画板（第一张画板）').waitFor();
  assert.equal((await state()).objects, previous.objects);
  await page.waitForFunction(() => document.querySelectorAll('[data-testid="canvas-workspace"] canvas').length === 2);
  await button(navigation, '撤销').click();
  await ready({objects: previous.objects - 1, canRedo: true});

  assert.deepEqual(errors, []);
  console.log('React Native Web and HTML pages, tablet controls, WASM ink, shape, selection menu, undo/redo, text, image import/export and retained boards verified.');
} finally {
  await browser.close();
}

import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url, output] = process.argv.slice(2);
if (!url) throw new Error('Usage: node verify_react_native_demo_web.mjs <RN Web URL> [screenshot directory]');
const root = new URL('.', url);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args: ['--no-proxy-server', '--enable-unsafe-swiftshader'],
});
const errors = [];
const button = (scope, name) => scope.getByRole('button', {name, exact: true});
const state = page => page.evaluate(() => window.testControllers[0].readState());
const ready = (page, expected = {}) => page.waitForFunction(async ({objects, selected, canUndo, canRedo, finished}) => {
  const state = await window.testControllers?.[0]?.readState();
  return state?.surface.available &&
    (objects === undefined || state.objects === objects) &&
    (selected === undefined || state.selected.length === selected) &&
    (canUndo === undefined || state.canUndo === canUndo) &&
    (canRedo === undefined || state.canRedo === canRedo) &&
    (!finished || !state.text.phase);
}, expected, {timeout: 25000});

async function openDemo({width, height, touch, mobile}) {
  const page = await browser.newPage({viewport: {width, height}, deviceScaleFactor: touch ? 2 : 1,
    hasTouch: touch, isMobile: mobile, ignoreHTTPSErrors: true});
  page.setDefaultTimeout(10000);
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
  assert(response?.ok(), 'The standalone React Native Web Demo page should be served');
  assert.match(await page.title(), /React Native Web/);
  await page.waitForFunction(() => window.testControllers?.length > 0);
  await button(page.getByTestId('demo-dock'), '图形').waitFor();
  await ready(page);
  assert.equal(await page.evaluate(() => matchMedia('(pointer: coarse)').matches), touch);
  return page;
}

async function capture(page, name) {
  if (output) await page.screenshot({path: path.join(output, `${name}.png`), scale: 'css'});
}

async function draw(page, [x1, y1], [x2, y2]) {
  await page.mouse.move(x1, y1);
  await page.mouse.down();
  await page.mouse.move(x2, y2, {steps: 12});
  await page.mouse.up();
}

async function verifyInkPreviewSettings(page, name) {
  const readPaintState = () => page.evaluate(async () => {
    const controller = window.testControllers[0];
    const {generation, canUndo, canRedo} = await controller.readState();
    return {generation, canUndo, canRedo, brush: await controller.readBrushConfig()};
  });
  const readPreview = () => page.evaluate(() => window.testControllers[0].diagnostics.readInkPreviewColor());
  const before = await readPaintState();
  for (const [action,expected] of [['切换为深色','dark'],['切换为浅色','light']]) {
    await button(page, action).click();
    await page.waitForFunction(async mode => await window.testControllers[0].readBoardColorMode() === mode, expected);
    assert.deepEqual(await readPaintState(), before);
    await capture(page, name + '-board-' + expected);
  }
  await button(page.getByTestId('demo-parameters-entry'), '参数').click();
  const panel = page.getByTestId('demo-parameters');
  const follow = button(panel, '跟随正式笔迹');
  const fixed = button(panel, '指定颜色');
  const sky = button(panel, '预览颜色 · 天空');
  await follow.waitFor();
  assert.equal(await sky.isVisible(), false);
  assert.equal(await readPreview(), null);
  await fixed.click();
  await sky.click();
  const opacity = panel.getByLabel('预览不透明度数值', {exact: true});
  await opacity.fill('25');
  await opacity.press('Tab');
  const paint = await page.evaluate(async () => {
    const deadline = performance.now() + 5000;
    do {
      const color = await window.testControllers[0].diagnostics.readInkPreviewColor();
      if (color?.[3] === .25) return color;
      await new Promise(requestAnimationFrame);
    } while (performance.now() < deadline);
    throw new Error('Preview opacity did not apply');
  });
  assert.deepEqual(paint.map(value => Math.round(value * 255)), [139, 188, 240, 64]);
  await capture(page, `${name}-ink-preview-settings`);
  await follow.click();
  await sky.waitFor({state: 'hidden'});
  assert.equal(await readPreview(), null);
  await fixed.click();
  await opacity.waitFor();
  assert.equal(await opacity.inputValue(), '25');
  assert.deepEqual(await readPreview(), paint);
  await follow.click();
  await button(panel, '关闭参数').click();
  assert.deepEqual(await readPaintState(), before);
}

async function verifyBrushPalette(page) {
  const tray = page.getByTestId('demo-brush-tools');
  const palette = page.getByTestId('demo-dock-panel');
  const trigger = button(tray,'画笔颜色');
  const before = await state(page);
  const choose = async (label, rgb) => {
    await trigger.click();
    await button(palette,'画笔颜色 · ' + label).click();
    await page.waitForFunction(async rgb => {
      const brush = await window.testControllers[0].readBrushConfig();
      return brush.color.slice(0,3).every((c,i) => Math.round(c*255) === rgb[i]);
    },rgb);
    await trigger.click();
    await palette.waitFor({state:'hidden'});
  };
  await choose('黑',[0,0,0]);
  await button(page,'切换为深色').click();
  await page.waitForFunction(async () => await window.testControllers[0].readBoardColorMode() === 'dark');
  await choose('天空',[15,64,116]); // displayed #8bbcf0
  await trigger.click();
  await button(palette,'自定义颜色').click();
  const custom = palette.getByRole('textbox',{name:'自定义颜色',exact:true});
  assert.equal(await custom.inputValue(),'#8bbcf0');
  await custom.fill('#474747');
  await custom.press('Tab');
  await page.waitForFunction(async () => (await window.testControllers[0].readBrushConfig())
    .color.slice(0,3).every(c => Math.round(c*255) === 184));
  assert.equal(await custom.inputValue(),'#474747');
  await trigger.click();
  await palette.waitFor({state:'hidden'});
  await choose('黑',[255,255,255]);
  await button(tray,'钢笔').click();
  await page.waitForFunction(async () => (await window.testControllers[0].readBrushConfig()).size === 8);
  await button(tray,'Pen').click();
  await page.waitForFunction(async () => (await window.testControllers[0].readBrushConfig()).color[0] === 1);
  await choose('白',[0,0,0]);
  await button(page,'切换为浅色').click();
  await page.waitForFunction(async () => await window.testControllers[0].readBoardColorMode() === 'light');
  const after = await state(page);
  assert.deepEqual([after.generation,after.canUndo,after.objects],[before.generation,before.canUndo,before.objects]);
}

async function verifyChrome(page, {name, width, height, target, pens}) {
  const dock = page.getByTestId('demo-dock');
  const tray = page.getByTestId('demo-brush-tools');
  const navigation = page.getByTestId('demo-board-navigation');
  const selection = page.getByTestId('shape-toolbar');
  const pen = button(tray, 'Pen');
  await pen.waitFor();
  for (const control of [button(dock, '图形'), pen, button(tray, '切换橡皮擦')]) {
    const {width, height} = await control.boundingBox();
    assert.deepEqual([width, height], [target, target], `${name} tool target size`);
  }
  const shapeIcon = button(dock, '图形').locator('img').first();
  await shapeIcon.evaluate(image => image.decode());
  const iconBox = await shapeIcon.boundingBox();
  assert.deepEqual([iconBox.width, iconBox.height], Array(2).fill(Math.round(20 * target / 44)),
    `${name} draws the shape icon at its own size inside the button`);
  const trayBox = await tray.boundingBox();
  assert.equal(trayBox.width, 2 * target + 19 + pens * target, `${name} tray fits whole pen buttons`);
  assert(Math.abs(trayBox.x + trayBox.width / 2 - width / 2) < 2, 'The tray is centered before the canvas has any content');
  const toolShell = await page.getByTestId('demo-dock-shell').boundingBox();
  const navigationShell = await page.getByTestId('demo-board-navigation-shell').boundingBox();
  assert.equal(toolShell.height, target);
  assert.equal(navigationShell.height, target - 6);
  const navigationBox = await navigation.boundingBox();
  const pageBox = await page.getByTestId('demo-page-navigation').boundingBox();
  assert.equal(navigationBox.y + navigationBox.height, pageBox.y + pageBox.height);
  if (name === 'phone') {
    assert(trayBox.y + trayBox.height < navigationBox.y, 'Phone puts the tray above the corner rails');
  } else {
    assert(navigationBox.x + navigationBox.width < trayBox.x && trayBox.x + trayBox.width < pageBox.x);
    assert.equal(trayBox.y + trayBox.height, height - 20);
  }

  const initialObjects = (await state(page)).objects;
  const panel = page.getByTestId('demo-dock-panel');
  await button(tray, '钢笔').click();
  await page.waitForFunction(async () => (await window.testControllers[0].readBrushConfig())?.size === 8);
  await draw(page, [width * .2, height * .55], [width * .44, height * .67]);
  await ready(page, {objects: initialObjects + 1, canUndo: true});
  await button(tray, '钢笔').click();
  await button(panel, '8').waitFor();
  await capture(page, `${name}-brush-width`);
  await button(tray, '钢笔').click();
  await panel.waitFor({state: 'hidden'});
  await button(dock, '图形').click();
  await button(panel, '矩形').waitFor();
  assert.equal((await state(page)).objects, initialObjects + 1, 'Opening the tool menu leaves the board unchanged');
  await capture(page, `${name}-shape-tools`);
  await button(panel, '矩形').click();
  await draw(page, [width * .42, height * .43], [width * .76, height * .59]);
  await ready(page, {objects: initialObjects + 2, selected: 1});
  await selection.waitFor();
  const before = await state(page);
  await capture(page, `${name}-selected`);
  await button(selection, '填充').click();
  const menu = page.getByTestId('demo-selection-menu');
  await menu.waitFor();
  const opened = await state(page);
  const boardState = ({generation, camera, selected, canUndo, canRedo}) => [generation, camera, selected, canUndo, canRedo];
  assert.deepEqual(boardState(opened), boardState(before), 'Opening a selection menu does not change the board');
  const menuBox = await menu.boundingBox();
  const selectionBox = await selection.boundingBox();
  assert(menuBox.y + menuBox.height <= selectionBox.y, 'The menu opens above a toolbar placed above the object');
  assert(menuBox.x >= 0 && menuBox.x + menuBox.width <= width && menuBox.y >= 0, 'The selection menu stays on screen');
  const fillBox = await button(selection, '填充').boundingBox();
  assert.deepEqual([fillBox.width, fillBox.height], [target, target]);
  await capture(page, `${name}-selection-fill`);
  await page.keyboard.press('Escape');
  await menu.waitFor({state: 'hidden'});
  assert.equal(await page.evaluate(() => document.activeElement.getAttribute('aria-label')), '填充');
  return {before, initialObjects};
}

try {
  if (output) await fs.mkdir(output, {recursive: true});
  for (const profile of [
    {name: 'desktop', width: 1440, height: 900, touch: false, target: 40, pens: 8},
    {name: 'phone', width: 390, height: 844, touch: true, mobile: true, target: 44, pens: 6},
  ]) {
    const preview = await openDemo(profile);
    if (profile.name === 'desktop') {
      await verifyInkPreviewSettings(preview, profile.name);
      await verifyBrushPalette(preview);
    }
    await verifyChrome(preview, profile);
    if (profile.name === 'desktop') {
      const toolbar = preview.getByTestId('shape-toolbar');
      const menu = preview.getByTestId('demo-selection-menu');
      const black = button(menu,'填充色 · 黑');
      const white = button(menu,'填充色 · 白');
      // The SDK commit can precede the React render that remounts the selection menu.
      const waitForBlackSelection = () => preview.waitForFunction(() => {
        const swatch = document.querySelector('[data-testid="demo-selection-menu"] [aria-label="填充色 · 黑"]');
        return swatch && getComputedStyle(swatch).borderColor !== 'rgba(0, 0, 0, 0)';
      });
      const fill = () => preview.evaluate(async () => (await window.testControllers[0].appearance.read()).values.fill);
      await button(toolbar,'填充').click();
      await black.click();
      await preview.waitForFunction(async () => (await window.testControllers[0].appearance.read()).values.fill[0] === 0);
      assert.deepEqual(await fill(),[0,0,0,1]);
      await waitForBlackSelection();
      await preview.keyboard.press('Escape');
      await menu.waitFor({state:'hidden'});
      const painted = await state(preview);
      await button(preview,'切换为深色').click();
      await preview.waitForFunction(async () => await window.testControllers[0].readBoardColorMode() === 'dark');
      assert.equal((await state(preview)).generation,painted.generation);
      await button(toolbar,'填充').click();
      await white.waitFor();
      const border = swatch => swatch.evaluate(node => getComputedStyle(node).borderColor);
      const active = await border(white);
      const inactive = await border(black);
      assert.notEqual(active,inactive);
      await black.click();
      await preview.waitForFunction(async () => (await window.testControllers[0].appearance.read()).values.fill[0] === 1);
      assert.deepEqual(await fill(),[1,1,1,1]);
      await waitForBlackSelection();
      await preview.mouse.move(82,685);
      assert.equal(await border(black),active);
      assert.equal(await border(white),inactive);
      await capture(preview,'desktop-rectangle-dark');
    }
    await preview.context().close();
  }
  const tablet = {name: 'ipad-landscape', width: 1180, height: 820, touch: true, target: 44, pens: 5};
  const page = await openDemo(tablet);
  await verifyInkPreviewSettings(page, tablet.name);
  const original = await page.request.get(new URL('example.html', root).href);
  assert(original.ok(), 'The HTML Demo should still be served alongside it');
  assert.match(await original.text(), /<title>Axiom SDK Demo<\/title>/);
  const {before, initialObjects} = await verifyChrome(page, tablet);
  const dock = page.getByTestId('demo-dock');
  const tray = page.getByTestId('demo-brush-tools');
  const navigation = page.getByTestId('demo-board-navigation');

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
    if (width === 736) await capture(page, 'tablet-portrait-reflow');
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
  const resized = await state(page);
  assert.deepEqual([resized.documentId, resized.generation, resized.objects, resized.selected],
    [before.documentId, before.generation, before.objects, before.selected], 'Reflow preserves the document, history and selection');

  await button(navigation, '撤销').click();
  await ready(page, {objects: initialObjects + 1, canRedo: true});
  await button(navigation, '重做').click();
  await ready(page, {objects: initialObjects + 2});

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
  await ready(page, {objects: initialObjects + 3, finished: true});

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
  await ready(page, {objects: initialObjects + 4, selected: 1});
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
  const previous = await state(page);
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
  assert.equal((await state(page)).objects, previous.objects);
  await page.waitForFunction(() => document.querySelectorAll('[data-testid="canvas-workspace"] canvas').length === 2);
  await button(navigation, '撤销').click();
  await ready(page, {objects: previous.objects - 1, canRedo: true});

  assert.deepEqual(errors, []);
  console.log('Desktop, landscape tablet and narrow phone toolbars verified in Chrome. Reflow, ink, undo/redo, text, image import/export and retained boards passed.');
} finally {
  await browser.close();
}

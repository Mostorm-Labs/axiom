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
async function showPens(page) {
  const tray = page.getByTestId('demo-brush-tools');
  if (!await tray.isVisible()) await button(page.getByTestId('demo-dock'),'画笔').click();
  await tray.waitFor();
}
const state = page => page.evaluate(() => window.testControllers[0].readState());
// The bundled Playwright accepts a Promise as truthy in waitForFunction.
// Poll completed SDK reads so admission is never mistaken for a presented frame.
async function waitForSdk(page, read, argument) {
  const deadline = performance.now() + 25000;
  while (performance.now() < deadline) {
    const result = await page.evaluate(read, argument);
    if (result) return result;
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => resolve())));
  }
  assert.fail('Timed out waiting for ' + read.toString().slice(0,190));
}

const ready = (page, expected = {}) => waitForSdk(page, async ({objects, selected, canUndo, canRedo, finished}) => {
  const state = await window.testControllers?.[0]?.readState();
  return state?.surface.available &&
    (objects === undefined || state.objects === objects) &&
    (selected === undefined || state.selected.length === selected) &&
    (canUndo === undefined || state.canUndo === canUndo) &&
    (canRedo === undefined || state.canRedo === canRedo) &&
    (!finished || !state.text.phase);
}, expected);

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
  await page.getByTestId('demo-dock').getByRole('button',{name:/^(评论|更多工具)$/}).waitFor();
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

async function openSettings(page,tab='偏好') {
  await button(page.getByTestId('demo-board-identity'),'菜单').click();
  await button(page.getByTestId('demo-dock-panel'),'设置').click();
  const settings=page.getByTestId('demo-settings');
  await button(settings,tab).click();
  return settings;
}
async function setOption(panel,name,enabled) {
  const toggle=panel.getByRole('switch',{name,exact:true});
  if (await toggle.getAttribute('aria-checked')!==String(enabled)) await toggle.click();
  assert.equal(await toggle.getAttribute('aria-checked'),String(enabled));
}
async function setTheme(page,label) {
  const settings = await openSettings(page,'外观');
  await setOption(settings,'深色模式',label==='暗色');
  await button(settings,'关闭设置').click();
}

async function verifyCommentAndVideo(page,compact) {
  const dock=page.getByTestId('demo-dock');
  const tools=compact ? page.getByTestId('demo-dock-panel') : dock;
  const before=await state(page);
  const comment=async()=>{
    if (compact) await button(dock,'更多工具').click();
    assert.equal(await button(tools,compact?'其他工具':'更多工具').count(),0);
    assert.equal(await button(tools,'视频').count(),0);
    await button(tools,'评论').click();
  };
  await comment();
  await page.getByTestId('comment-placement').waitFor();
  await page.mouse.click(234,316);
  const marker=page.getByTestId('comment-marker');
  await marker.waitFor();
  const pos=await marker.boundingBox();
  assert(Math.abs(pos.x+pos.width/2-234)<1 && Math.abs(pos.y+pos.height/2-316)<1);
  await comment();
  await marker.waitFor({state:'hidden'});
  await page.route('https://www.youtube.com/embed/**',route=>route.fulfill({
    contentType:'text/html',body:'<button>Play</button>',
  }));
  const video=page.locator('iframe[title="YouTube 视频"]');
  for(const label of ['插入视频','移除视频']){
    await button(page,'参数').first().click();
    const panel=page.getByTestId('demo-parameters');
    await button(panel,'诊断').click();
    await button(panel,label).click();
    await panel.waitFor({state:'hidden'});
    if(label==='插入视频'){
      await video.waitFor();
      const box=await video.boundingBox();
      assert(Math.abs(box.width/box.height-16/9)<.01);
    } else await video.waitFor({state:'hidden'});
  }
  assert.equal((await state(page)).generation,before.generation);
}

async function verifyInkPreviewSettings(page, name) {
  const readPaintState = () => page.evaluate(async () => {
    const controller = window.testControllers[0];
    const {generation, canUndo, canRedo} = await controller.readState();
    return {generation, canUndo, canRedo, brush: await controller.readBrushConfig()};
  });
  const readPreview = () => page.evaluate(() => window.testControllers[0].diagnostics.readInkPreviewColor());
  const before = await readPaintState();
  for (const [action,expected] of [['暗色','dark'],['亮色','light']]) {
    await setTheme(page,action);
    await waitForSdk(page, async mode => await window.testControllers[0].readBoardColorMode() === mode, expected);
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
  await button(panel, '预览颜色').click();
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

async function verifyEditorAppearance(page, touch) {
  const header = page.getByTestId('demo-parameters-entry');
  const shell = page.getByTestId('demo-dock-shell');
  const box = await header.boundingBox();
  assert.deepEqual([box.width,box.height],touch ? [96,44] : [80,42]);
  assert.deepEqual(await header.getByRole('button').evaluateAll(nodes=>nodes.map(n=>n.ariaLabel)),
    ['参数','分享']);
  assert(await button(header,'分享').isDisabled());
  const before = await state(page);
  const expectTheme = dark=>waitForSdk(page,async mode=>await window.testControllers[0].readBoardColorMode()===mode,dark?'dark':'light');
  await expectTheme(false);
  const panel = await openSettings(page,'外观');
  const prefs = page.getByTestId('demo-dock-panel');
  assert.equal((await panel.boundingBox()).width,344);
  assert.equal(await shell.evaluate(el=>getComputedStyle(el).borderRadius),'10px');
  await setOption(panel,'深色模式',true);
  await expectTheme(true);
  await capture(page,touch?'tablet-appearance-dark':'desktop-appearance-dark');
  await setOption(panel,'胶囊工具栏',true);
  assert.equal(await shell.evaluate(el=>getComputedStyle(el).borderRadius),'999px');
  await setOption(panel,'毛玻璃浮层',true);
  assert(await shell.evaluate(el=>[...el.children].some(n=>getComputedStyle(n).backdropFilter.includes('blur'))));
  await button(panel,'偏好').click();
  await button(panel,'雾调莫兰迪').click();
  await capture(page,touch?'tablet-frosted':'desktop-frosted');
  await page.keyboard.press('Escape');
  await panel.waitFor({state:'hidden'});
  await openSettings(page,'外观');
  await setOption(panel,'毛玻璃浮层',false);
  await setOption(panel,'深色模式',false);
  await button(panel,'关闭设置').click();
  await expectTheme(false);
  await showPens(page);
  const ink = button(page.getByTestId('demo-brush-tools'),'画笔颜色');
  await ink.click();
  await button(prefs,'画笔颜色 · 墨黑').waitFor();
  assert(await prefs.evaluate(el=>[...el.querySelectorAll('*')].some(n=>getComputedStyle(n).backgroundColor==='rgb(74, 73, 79)')));
  await ink.click();
  await openSettings(page);
  await button(panel,'清晰标记').click();
  const pen = await page.evaluate(()=>window.testControllers[0].readBrushConfig());
  await button(panel,'手绘草图').click();
  await button(panel,'黑白').click();
  assert.deepEqual(await page.evaluate(()=>window.testControllers[0].readBrushConfig()),pen);
  await button(panel,'标准绘图').click();
  await button(panel,'外观').click();
  await setOption(panel,'胶囊工具栏',false);
  await button(panel,'关闭设置').click();
  const stable = s => [s.generation,s.selected,s.camera,s.objects,s.canUndo,s.canRedo];
  assert.deepEqual(stable(await state(page)),stable(before));
}

async function verifyBrushPalette(page) {
  const tray = page.getByTestId('demo-brush-tools');
  const palette = page.getByTestId('demo-dock-panel');
  const trigger = button(tray,'画笔颜色');
  const before = await state(page);
  const choose = async (label, rgb) => {
    await showPens(page);
    await trigger.click();
    await button(palette,'画笔颜色 · ' + label).click();
    await waitForSdk(page, async rgb => {
      const brush = await window.testControllers[0].readBrushConfig();
      return brush.color.slice(0,3).every((c,i) => Math.round(c*255) === rgb[i]);
    },rgb);
    await trigger.click();
    await palette.waitFor({state:'hidden'});
  };
  await choose('墨黑',[32,43,57]);
  await setTheme(page,'暗色');
  await waitForSdk(page, async () => await window.testControllers[0].readBoardColorMode() === 'dark');
  await choose('蓝',[51,120,198]); // displayed #397ecc
  await trigger.click();
  await button(palette,'自定义颜色').click();
  const custom = palette.getByRole('textbox',{name:'自定义颜色',exact:true});
  assert.equal(await custom.inputValue(),'#397ecc');
  await custom.fill('#474747');
  await custom.press('Tab');
  await waitForSdk(page, async () => (await window.testControllers[0].readBrushConfig())
    .color.slice(0,3).every(c => Math.round(c*255) === 184));
  assert.equal(await custom.inputValue(),'#474747');
  await trigger.click();
  await palette.waitFor({state:'hidden'});
  await choose('墨黑',[198,209,223]);
  await button(tray,'钢笔').click();
  await waitForSdk(page, async () => (await window.testControllers[0].readBrushConfig()).thinning === .86);
  await button(tray,'Pen').click();
  await waitForSdk(page, async () => Math.round((await window.testControllers[0].readBrushConfig()).color[0]*255) === 198);
  await choose('白',[0,0,0]);
  await setTheme(page,'亮色');
  await waitForSdk(page, async () => await window.testControllers[0].readBoardColorMode() === 'light');
  const after = await state(page);
  assert.deepEqual([after.generation,after.canUndo,after.objects],[before.generation,before.canUndo,before.objects]);
}

async function verifyChrome(page, {name, width, height, target, pens}) {
  const dock = page.getByTestId('demo-dock');
  const tray = page.getByTestId('demo-brush-tools');
  const navigation = page.getByTestId('demo-board-navigation');
  const selection = page.getByTestId('shape-toolbar');
  await showPens(page);
  const pen = button(tray, 'Pen');
  await pen.waitFor();
  for (const [control,size] of [[button(dock, '图形'),target],[pen,44],[button(tray,'切换橡皮擦'),44]]) {
    const {width, height} = await control.boundingBox();
    assert.deepEqual([width, height], [size, size], `${name} tool target size`);
  }
  const shapeIcon = button(dock, '图形').locator('img').first();
  await shapeIcon.evaluate(image => image.decode());
  const iconBox = await shapeIcon.boundingBox();
  assert.deepEqual([iconBox.width, iconBox.height], [20,20],
    `${name} draws the shape icon at its own size inside the button`);
  const trayBox = await tray.boundingBox();
  assert.equal(trayBox.width, 107 + pens * 44, `${name} tray fits whole pen buttons`);
  const main = await dock.boundingBox();
  assert(Math.abs(trayBox.x + trayBox.width / 2 - main.x - main.width/2) < 2, 'The tray is centered over the tools');
  const toolShell = await page.getByTestId('demo-dock-shell').boundingBox();
  const navigationShell = await page.getByTestId('demo-board-navigation-shell').boundingBox();
  assert.equal(toolShell.height, target === 32 ? 40 : 44);
  assert.equal(navigationShell.height,44);
  assert.equal(trayBox.height,52);
  if (target===32) {
    assert.equal(toolShell.width,363);
    assert.equal(navigationShell.width,147);
  }
  const navigationBox = await navigation.boundingBox();
  const pageBox = await page.getByTestId('demo-page-navigation').boundingBox();
  if (target===32) assert.equal(pageBox.width,161);
  assert.equal(navigationBox.y + navigationBox.height, pageBox.y + pageBox.height);
  assert(navigationBox.x + navigationBox.width < toolShell.x && toolShell.x + toolShell.width < pageBox.x);
  assert(toolShell.y > height-70 && trayBox.y + trayBox.height < toolShell.y);

  const initialObjects = (await state(page)).objects;
  const panel = page.getByTestId('demo-dock-panel');
  await button(tray, '钢笔').click();
  await waitForSdk(page, async () => (await window.testControllers[0].readBrushConfig())?.thinning === .86);
  await draw(page, [width * .2, height * .55], [width * .44, height * .67]);
  await ready(page, {objects: initialObjects + 1, canUndo: true});
  assert.equal(await tray.isVisible(),false);
  await showPens(page);
  await button(tray, '钢笔').click();
  await button(panel, '4').waitFor();
  await capture(page, `${name}-brush-width`);
  await button(tray, '钢笔').click();
  await panel.waitFor({state: 'hidden'});
  await button(dock, '图形').click();
  await button(panel, '矩形').waitFor();
  assert.equal((await state(page)).objects, initialObjects + 1, 'Opening the tool menu leaves the board unchanged');
  await capture(page, `${name}-shape-tools`);
  await waitForSdk(page, async () => (await window.testControllers[0].readState()).creationMode);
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
  const opacity = await menu.getByText('透明度',{exact:true}).boundingBox();
  const percent = await menu.getByText('100%',{exact:true}).boundingBox();
  assert(Math.abs((opacity.y + opacity.height / 2) - (percent.y + percent.height / 2))<1,
    `Opacity label and value fit on one line: ${JSON.stringify({opacity,percent})}`);
  await capture(page, `${name}-selection-fill`);
  await page.keyboard.press('Escape');
  await menu.waitFor({state: 'hidden'});
  assert.equal(await page.evaluate(() => document.activeElement.getAttribute('aria-label')), '填充');
  return {before, initialObjects};
}

async function verifyCompactChrome(page, width, height) {
  const dock = page.getByTestId('demo-dock');
  const settings = button(page, '菜单');
  const sheet = page.getByTestId('demo-dock-panel');
  await settings.waitFor();
  assert.equal(await dock.getByRole('button').count(),2);
  for (const id of ['demo-page-navigation','demo-board-navigation','demo-brush-tools','shape-toolbar']) {
    assert.equal(await page.getByTestId(id).count(),0);
  }
  const bounds = async region => {
    const b = await region.boundingBox();
    assert(b.x >= 0 && b.y >= 0 && b.x+b.width <= width+.5 && b.y+b.height <= height+.5,
      'Group stays in the viewport: '+JSON.stringify(b));
    return b;
  };
  const targets = async region => {
    const small = await region.getByRole('button').evaluateAll(bs=>bs.filter(b=>{
      const {width,height} = b.getBoundingClientRect();
      return width<43.9 || height<43.9;
    }).map(b=>b.getAttribute('aria-label')));
    assert.deepEqual(small, [],'Every compact control has a 44 point target');
  };
  const title = await bounds(page.getByTestId('demo-board-identity'));
  const actions = await bounds(page.getByTestId('demo-parameters-entry'));
  assert(title.x+title.width < actions.x);
  const rail = await bounds(dock);
  const history=await bounds(page.getByTestId('demo-history'));
  assert(rail.x+rail.width<history.x && Math.abs(rail.x+history.x+history.width-width)<2);
  await targets(dock);
  await capture(page, 'compact-'+width);
  const preferences = await openSettings(page,'外观');
  await bounds(preferences);
  await setOption(preferences,'胶囊工具栏',false);
  await setOption(preferences,'胶囊工具栏',true);
  await capture(page,'compact-appearance-'+width);
  await button(preferences,'关闭设置').click();
  await button(page.getByTestId('demo-parameters-entry'),'参数').click();
  const consoleBox = await bounds(page.getByTestId('demo-parameters'));
  if (height < 360) {
    assert(consoleBox.height >= height - 20, 'Short windows leave enough room to scroll parameter fields');
    assert.equal(await dock.count(), 0);
  }
  await button(page,'关闭参数').click();
  await dock.waitFor();
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth),width);
  assert.deepEqual(await page.getByTestId('canvas-workspace').boundingBox(),{x:0,y:0,width,height});
}

async function verifyCompactEditing(page) {
  const sheet = page.getByTestId('demo-dock-panel');
  const pen = page.getByRole('button',{name:/^选择画笔/});
  const tray = page.getByTestId('demo-brush-tools');
  const more = button(page,'更多工具');
  const initial = await state(page);
  await pen.click();
  const color = button(tray,'选择共享墨色');
  const fixed = await color.boundingBox();
  await button(tray,'激光笔').scrollIntoViewIfNeeded();
  assert.deepEqual(await color.boundingBox(),fixed,'Horizontal swiping keeps the ink control pinned');
  await button(tray,'橡皮').click();
  await button(sheet,'整个对象').click();
  await waitForSdk(page, async () => (await window.testControllers[0].readState()).eraserMode === 1);
  await button(tray,'圆笔').click();
  await color.click();
  await button(sheet,'墨色 · 红').click();
  await button(tray,'钢笔').click();
  await button(sheet,'钢笔 · 适中').click();
  await waitForSdk(page, async () => {
    const cfg = await window.testControllers[0].readBrushConfig();
    return cfg.size===4 && Math.round(cfg.color[0]*255)===214;
  });
  await capture(page,'phone-pen-width');
  await button(sheet,'收起选笔，继续绘制').click();
  await sheet.waitFor({state:'hidden'});
  assert.equal((await state(page)).generation,initial.generation);
  await draw(page,[38,195],[144,239]);
  await ready(page,{objects:initial.objects+1,canUndo:true});
  await button(page.getByTestId('demo-history'),'撤销').click();
  await ready(page,{objects:initial.objects,canRedo:true});
  await button(page.getByTestId('demo-history'),'重做').click();
  await ready(page,{objects:initial.objects+1});
  await more.click();
  await button(sheet,'图形').click();
  await button(sheet,'矩形').click();
  await draw(page,[65,312],[275,462]);
  // Compare with the committed shape, after the pending create has been presented.
  const selected = await waitForSdk(page, async count => {
    const value = await window.testControllers[0].readState();
    return value.objects === count && value.selected.length === 1 && !value.pending.intents.length &&
      value.lastCommit.presentedGeneration === value.generation && value;
  }, initial.objects+2);
  await more.click();
  const edit = button(sheet,'编辑图形');
  await edit.waitFor();
  assert((await edit.boundingBox()).y < (await button(sheet,'平移').boundingBox()).y);
  await capture(page,'phone-selection');
  await edit.click();
  await button(sheet,'填充').click();
  assert.equal((await state(page)).generation,selected.generation);
  await button(sheet,'填充色 · 红').click();
  await waitForSdk(page, async () => {
    const style = await window.testControllers[0].appearance.read();
    return Math.round(style.values.fill[0]*255)===224;
  });
  await button(sheet,'详细参数').click();
  await page.getByTestId('demo-parameters').waitFor();
  await button(page,'关闭参数').click();
  await pen.click();
  await button(sheet,'结束绘制，返回浏览').click();
  await sheet.waitFor({state:'hidden'});
}

try {
  if (output) await fs.mkdir(output, {recursive: true});
  for (const profile of [
    {name: 'desktop', width: 1536, height: 960, touch: false, target: 32, pens: 8},
    {name: 'phone', width: 390, height: 844, touch: true, mobile: true},
  ]) {
    const preview = await openDemo(profile);
    await verifyCommentAndVideo(preview,profile.name === 'phone');
    if (profile.name === 'desktop') {
      await verifyEditorAppearance(preview,false);
      await verifyInkPreviewSettings(preview, profile.name);
      await verifyBrushPalette(preview);
    }
    if (profile.name === 'phone') {
      await verifyCompactChrome(preview,profile.width,profile.height);
      await verifyCompactEditing(preview);
    } else await verifyChrome(preview, profile);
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
      await waitForSdk(preview, async () => (await window.testControllers[0].appearance.read()).values.fill[0] === 0);
      assert.deepEqual(await fill(),[0,0,0,1]);
      await waitForBlackSelection();
      await preview.keyboard.press('Escape');
      await menu.waitFor({state:'hidden'});
      const painted = await state(preview);
      await setTheme(preview,'暗色');
      await waitForSdk(preview, async () => await window.testControllers[0].readBoardColorMode() === 'dark');
      assert.equal((await state(preview)).generation,painted.generation);
      await button(toolbar,'填充').click();
      await white.waitFor();
      const border = swatch => swatch.evaluate(node => getComputedStyle(node).borderColor);
      const active = await border(white);
      const inactive = await border(black);
      assert.notEqual(active,inactive);
      await black.click();
      await waitForSdk(preview, async () => (await window.testControllers[0].appearance.read()).values.fill[0] === 1);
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
  await verifyEditorAppearance(page,true);
  await verifyInkPreviewSettings(page, tablet.name);
  const original = await page.request.get(new URL('example.html', root).href);
  assert(original.ok(), 'The HTML Demo should still be served alongside it');
  assert.match(await original.text(), /<title>Axiom SDK Demo<\/title>/);
  const {before, initialObjects} = await verifyChrome(page, tablet);
  const dock = page.getByTestId('demo-dock');
  const navigation = page.getByTestId('demo-board-navigation');

  const resize = async (width, height) => {
    await page.setViewportSize({width, height});
    await waitForSdk(page, async ({width, height}) => {
      const {surface} = await window.testControllers[0].readState();
      return surface.width === width && surface.height === height;
    }, {width, height});
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
  };
  for (const [width, height] of [[820,1180],[736,924],[580,622],[390,844],[320,622],[700,290]]) {
    await resize(width,height);
    await verifyCompactChrome(page,width,height);
    await button(dock,'更多工具').click();
    await button(page.getByTestId('demo-dock-panel'),'编辑图形').waitFor();
    await page.keyboard.press('Escape');
    await page.getByTestId('demo-dock-panel').waitFor({state:'hidden'});
  }
  await resize(1180, 820);
  const resized = await state(page);
  assert.deepEqual([resized.documentId, resized.generation, resized.objects, resized.selected],
    [before.documentId, before.generation, before.objects, before.selected], 'Reflow preserves the document, history and selection');

  await button(page.getByTestId('demo-history'), '撤销').click();
  await ready(page, {objects: initialObjects + 1, canRedo: true});
  await button(page.getByTestId('demo-history'), '重做').click();
  await ready(page, {objects: initialObjects + 2});

  await button(dock, '文字').click();
  await page.mouse.click(540, 530);
  const editor = page.getByRole('textbox', {name: 'Canvas text input'});
  await page.waitForFunction(() => document.activeElement?.getAttribute('aria-label') === 'Canvas text input');
  await editor.press('A');
  await editor.press('Enter');
  await editor.press('B');
  await waitForSdk(page, async () => {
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
  await waitForSdk(page, async () => {
    const different = await window.testControllers?.[1]?.readState();
    return different?.surface.available && different.objects === 0;
  });
  await button(identity, '重命名画板（无名称）').waitFor();
  await button(identity, '返回画板列表').click();
  await button(page, '第一张画板').click();
  await button(identity, '重命名画板（第一张画板）').waitFor();
  assert.equal((await state(page)).objects, previous.objects);
  await page.waitForFunction(() => document.querySelectorAll('[data-testid="canvas-workspace"] canvas').length === 2);
  await button(page.getByTestId('demo-history'), '撤销').click();
  await ready(page, {objects: previous.objects - 1, canRedo: true});

  assert.deepEqual(errors, []);
  console.log('Desktop, landscape tablet and narrow phone toolbars verified in Chrome. Reflow, ink, undo/redo, text, image import/export and retained boards passed.');
} finally {
  await browser.close();
}

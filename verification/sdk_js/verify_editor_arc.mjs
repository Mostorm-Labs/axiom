import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url, output] = process.argv.slice(2);
const tlsKey = process.env.AXIOM_TEST_TLS_SPKI;
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args: ['--no-proxy-server', '--enable-unsafe-swiftshader',
    ...(tlsKey ? ['--ignore-certificate-errors-spki-list='+tlsKey] : [])],
});
const errors = [];
const screenshots = [];
const measures = {};
async function openAppearance(page) {
  await page.locator('#board-toggle').click();
  await page.locator('#settings-open').click();
  await page.locator('#settings-nav').getByRole('button',{name:'外观'}).click();
}
async function toggleTheme(page) {
  await openAppearance(page);
  await page.locator('#settings-theme').click();
  await page.locator('#settings-close').click();
}

async function open(viewport, theme, touch = false) {
  const page = await browser.newPage({viewport, hasTouch:touch, isMobile:touch, ignoreHTTPSErrors:true});
  page.setDefaultTimeout(5000);
  page.on('pageerror', error => errors.push(error.message));
  await page.addInitScript(theme => localStorage.setItem('axiom.demo.appearance',theme),theme);
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const entry = 'sdk = await openDemoRuntime(';
    assert(source.includes(entry));
    await route.fulfill({response,body:source.replace(entry,'sdk = window.sdk = await openDemoRuntime(')});
  });
  await page.goto(url);
  await page.locator('#tools[aria-busy="false"]').waitFor({timeout:30000});
  await page.waitForFunction(() => sdk.readState().surface.available && sdk.readState().camera.scale === 1);
  return page;
}
const control = (page,id) => page.locator('#'+id);
const selection = page => page.evaluate(() => {
  const {documentId, generation, selected, selectionRevision, camera, objects, canUndo, canRedo, lastCommit} = sdk.readState();
  return {documentId,generation,selected,selectionRevision,camera,objects,canUndo,canRedo,
    operation:lastCommit.operationId,page:document.getElementById('page-position').textContent};
});
const dimensions = locator => locator.evaluate(element => {
  const box = element.getBoundingClientRect(), styles = getComputedStyle(element);
  const inner = [...element.querySelectorAll('svg,.fill-chip')].find(node => node.getClientRects().length);
  const icon = inner?.getBoundingClientRect();
  return {x:box.x,y:box.y,width:box.width,height:box.height,radius:parseFloat(styles.borderRadius),
    color:styles.color,background:styles.backgroundColor,
    icon:icon ? [icon.width,icon.height] : null};
});
async function capture(page, name, regions) {
  if (!output) return;
  await page.screenshot({path:path.join(output,name+'.png')});
  screenshots.push(name);
  for (const [part,locator] of Object.entries(regions ?? {})) {
    await locator.screenshot({path:path.join(output,name+'-'+part+'.png')});
    measures[name+'-'+part] = await dimensions(locator);
  }
}
async function draw(page, start, end) {
  await page.mouse.move(...start);
  await page.mouse.down();
  await page.mouse.move(...end,{steps:8});
  await page.mouse.up();
}
async function openMenu(page, trigger, panel, theme, captureName) {
  const before = await selection(page);
  await control(page,trigger).click();
  const menu = control(page,panel);
  await menu.waitFor({state:'visible'});
  assert.deepEqual(await selection(page),before,trigger+' changes document or selection just by opening');
  if (captureName) await capture(page,theme+'-'+captureName,{menu});
  return menu;
}
async function escapeMenu(page, trigger, panel) {
  const before = await selection(page);
  await page.keyboard.press('Escape');
  await control(page,panel).waitFor({state:'hidden'});
  assert.equal(await page.evaluate(() => document.activeElement.id),trigger);
  assert.deepEqual(await selection(page),before,trigger+' changes document or selection on Escape');
}
async function checkBrushUnderline(button) {
  assert.equal(await button.getAttribute('aria-pressed'),'true');
  const appearance = await button.evaluate(el => {
    const background = getComputedStyle(el,'::before');
    const underline = getComputedStyle(el,'::after');
    const icon = el.querySelector('.nib-icon').getBoundingClientRect();
    return {
      background:background.backgroundColor, shadow:background.boxShadow, filter:background.backdropFilter,
      underline:underline.backgroundColor, outline:getComputedStyle(el).color,
      gap:el.getBoundingClientRect().bottom - parseFloat(underline.bottom) - parseFloat(underline.height) - icon.bottom,
    };
  });
  assert.equal(appearance.background,'rgba(0, 0, 0, 0)','selected brush has a transparent background');
  assert.equal(appearance.shadow,'none','selected brush has no ring');
  assert.equal(appearance.filter,'none','selected brush has no glass highlight');
  assert.equal(appearance.underline,appearance.outline,'the underline uses the neutral icon color');
  assert.equal(appearance.gap,1,'the underline sits below the nib');
}
const shapes = ['矩形','椭圆','三角形','菱形','平行四边形','直线','连线'];
const label = locator => locator.evaluateAll(elements => elements.map(el => el.getAttribute('aria-label') || el.textContent.trim()));
const toolbarControls = page => control(page,'shape-toolbar-buttons').locator('button:visible');
const focusId = page => page.evaluate(() => document.activeElement.id);
const headerBars = ['identity','share-tools'];
const footerBars = ['navigation-tools','drawing-tools','page-navigation'];
async function showPens(page) {
  const tray = control(page,'brush-tools');
  if (!await tray.isVisible()) await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await tray.waitFor();
}
async function checkLandscapeBars(page, touch) {
  const visibleBar = async id => {
    const shell = control(page,id+'-shell');
    return dimensions(await shell.count() ? shell : control(page,id));
  };
  const header = await Promise.all(headerBars.map(visibleBar));
  const footer = await Promise.all(footerBars.map(visibleBar));
  const {width,height} = page.viewportSize();
  assert.deepEqual(header.map(bar => bar.height),[38,38]);
  assert.equal(header[0].y,header[1].y);
  assert.equal(header[0].x,20);
  assert.equal(header[1].x + header[1].width,width - 20);
  assert.deepEqual(footer.map(bar => bar.height),[38,38,38]);
  assert(footer.every(bar => bar.y + bar.height === height - 20),'footer bars align at the bottom');
  const [left,center,right] = footer;
  assert.equal(left.x,20);
  assert.equal(right.x + right.width,width - 20);
  const history=await dimensions(control(page,'history-tools'));
  assert(center.x+center.width<history.x && history.x+history.width<right.x);
  assert(Math.abs(center.x+history.x+history.width-width)<2);
  assert(left.x + left.width < center.x && center.x + center.width < right.x,'the three bars fit on one row');
  const theme = await page.locator('html').getAttribute('data-appearance');
  measures[(touch ? 'touch-' : '') + theme + '-bar-shells'] = {header,footer};
  return {header,footer};
}
const toolbarClearOf = (page, panel) => page.waitForFunction(id =>
  document.getElementById('shape-toolbar').getBoundingClientRect().right <
  document.getElementById(id).getBoundingClientRect().left,panel);
async function desktop(theme) {
  const page = await open({width:1536,height:960},theme);
  await checkLandscapeBars(page,false);
  await capture(page,theme+'-six-bars',{header:control(page,'tools'),footer:control(page,'board-chrome')});
  const top = control(page,'drawing-tools');
  const first = top.locator('button:visible').first();
  const main = await dimensions(first);
  assert.deepEqual([main.width,main.height],[32,32],'desktop main-tool hit area');
  assert.deepEqual(await dimensions(top).then(({width,height}) => [width,height]),[363,38]);
  assert((await dimensions(top)).radius >= 20,'desktop main shell is a capsule');
  assert(main.radius >= 16 && main.icon[0] < 24,'primary control and its glyph have independent sizes');
  measures[theme+'-main-button'] = main;
  assert.equal(await top.locator('.chrome-chevron:visible').count(),0);
  assert.equal(await page.locator('#arcControls').count(),0);
  assert.equal(await control(page,'shape-toolbar').isVisible(),false);
  await page.evaluate(async theme => {
    const original = sdk.readBackground();
    await sdk.setBackground({...original,mode:'dots',color:[20/255,22/255,27/255,1],
      patternColor:[.36,.4,.52,.18]});
  });
  await capture(page,theme+'-empty',{top});

  const selector = top.locator('[data-tool="tool:1"]');
  await selector.hover();
  const feedbackColor = () => selector.evaluate(button => getComputedStyle(button,'::before').backgroundColor);
  const hovered = await feedbackColor();
  if (output) await selector.screenshot({path:path.join(output,theme+'-selector-hover.png')});
  await page.mouse.down();
  assert.notEqual(await feedbackColor(),hovered);
  if (output) await selector.screenshot({path:path.join(output,theme+'-selector-pressed.png')});
  await page.mouse.move(1150,150);
  await page.mouse.up();
  await selector.press('Enter');
  await page.waitForFunction(() => sdk.readState().selectionMode === 0 && sdk.readState().tool === 1);
  assert.equal(await selector.getAttribute('aria-label'),'点选');
  assert.equal(await selector.getAttribute('aria-expanded'),null);
  assert.equal(await control(page,'tool-options-row').isVisible(),false);
  assert.equal(await control(page,'selection-parameters').count(),0);

  const beforeShape = await selection(page);
  await control(page,'shape-tool').press('ArrowDown');
  const shapeMenu = control(page,'shape-options');
  await shapeMenu.waitFor();
  const shapeButtons = shapeMenu.locator('button[data-tool]:visible');
  assert.deepEqual(await label(shapeButtons),shapes);
  assert.deepEqual(await shapeButtons.evaluateAll(buttons=>buttons.map(button=>button.innerText.trim())),shapes.map(()=>''));
  assert.equal(await shapeButtons.first().evaluate(button=>button===document.activeElement),true);
  await page.keyboard.press('ArrowRight');
  assert.equal(await shapeButtons.nth(1).evaluate(button=>button===document.activeElement),true);
  assert.equal((await dimensions(shapeButtons.nth(1))).radius,6);
  assert.deepEqual(await selection(page),beforeShape);
  const box=await dimensions(control(page,'tool-options-row')), rail=await dimensions(top);
  assert(Math.abs(box.x+box.width/2-rail.x-rail.width/2)<1);
  await control(page,'shape-paint').waitFor();
  await capture(page,theme+'-shapes',{bar:top,menu:control(page,'tool-options-row')});
  await escapeMenu(page,'shape-tool','tool-options-row');

  const insert = await openMenu(page,'insert-toggle','insert-tools',theme,'insert');
  assert.deepEqual(await label(insert.locator('button:visible')),['图片','PDF']);
  assert.equal(await control(page,'image-import').isEnabled(),true);
  assert.equal(await control(page,'pdf-import').isDisabled(),true);
  await escapeMenu(page,'insert-toggle','insert-tools');
  await control(page,'anchor-comment').click();
  await control(page,'comment-placement').waitFor();
  await page.keyboard.press('Escape');
  await control(page,'comment-placement').waitFor({state:'hidden'});
  assert.equal(await focusId(page),'anchor-comment');

  await control(page,'shape-tool').click();
  await shapeMenu.getByRole('button',{name:'矩形',exact:true}).click();
  await draw(page,[440,382],[688,526]);
  await control(page,'shape-fill-toggle').waitFor();
  assert.equal(await control(page,'shape-text-toggle').isVisible(),false,'empty shape has no text format shortcut');
  await page.evaluate(async theme => {
    await sdk.text.edit(sdk.readSelection().primary);
    await sdk.text.replace('重建笔迹');
    await sdk.text.finish();
    const dark = theme === 'dark';
    await sdk.text.format({fontSize:23,bold:true,alignment:1,color:dark ? [236/255,240/255,248/255,1] : [37/255,56/255,76/255,1]});
    await sdk.appearance.patch({fillKind:'solid',fill:dark ? [38/255,57/255,76/255,1] : [228/255,239/255,250/255,1],
      stroke:[128/255,148/255,177/255,1],strokeWidth:2,cornerRadius:10});
  },theme);
  const bar = control(page,'shape-toolbar-buttons');
  await control(page,'shape-text-toggle').waitFor();
  assert.deepEqual(await bar.locator('button:visible').evaluateAll(v=>v.map(e=>e.id)),[
    'shape-changeShape-toggle','shape-fill-toggle','shape-stroke-toggle','shape-more-toggle',
    'shape-textColor-toggle','shape-text-toggle','shape-alignment-toggle','shape-actions-toggle',
  ]);
  assert((await dimensions(bar)).radius >= 20);
  assert.equal(await control(page,'shape-more-toggle').locator('svg:visible').count(),1,'one appearance glyph');
  assert.equal(await control(page,'shape-changeShape-toggle').isDisabled(),true);
  for (const button of await bar.locator('button:visible').all()) {
    const metrics = await dimensions(button);
    const {width,height,radius} = metrics;
    assert.deepEqual([width,height],[32,32]);
    assert(radius >= 16);
    measures[theme+'-'+await button.getAttribute('id')] = metrics;
  }
  await capture(page,theme+'-default',{bar});
  const fill = await openMenu(page,'shape-fill-toggle','shape-fill-panel',theme,'fill');
  const colors = fill.locator('[data-quick=color]:visible');
  assert.equal((await dimensions(colors)).width,164);
  assert.equal(await colors.locator('button:visible').count(),10);
  const swatch = colors.locator('.quick-color').first();
  const disc = await swatch.evaluate(el => {
    const {width,height,borderRadius} = getComputedStyle(el,'::before');
    return [width,height,borderRadius];
  });
  assert.deepEqual(disc,['20px','20px','50%']);
  const swatchMetrics = await dimensions(swatch);
  assert.deepEqual([swatchMetrics.width,swatchMetrics.height,swatchMetrics.radius],[32,32,6]);
  measures[theme+'-fill-swatch'] = {...swatchMetrics,disc};
  assert.deepEqual(await dimensions(fill).then(({width,height})=>[width,height]),[180,169]);
  assert.equal(await control(page,'quick-opacity').evaluate(input=>input.closest('.shape-panel').id),'shape-fill-panel');
  await escapeMenu(page,'shape-fill-toggle','shape-fill-panel');
  for (const [id,name] of [['stroke','stroke'],['more','appearance'],['text','type'],['alignment','align'],['actions','actions']]) {
    const panel = await openMenu(page,'shape-'+id+'-toggle','shape-'+id+'-panel',theme,name);
    if (id === 'text') assert.deepEqual(await dimensions(panel).then(({width,height})=>[width,height]),[180,136]);
    if (id === 'alignment') assert.equal(await panel.locator('[data-quick=verticalAlignment] button:disabled').count(),3);
    await escapeMenu(page,'shape-'+id+'-toggle','shape-'+id+'-panel');
  }
  const text = await openMenu(page,'shape-textColor-toggle','shape-textColor-panel',theme,'text-color');
  const originalPaint = await page.evaluate(()=>sdk.appearance.read().values.fill);
  const oldColor = await page.evaluate(()=>sdk.text.read().format.color);
  await text.getByRole('button',{name:'红',exact:true}).click();
  const newColor = await page.evaluate(()=>sdk.text.read().format.color);
  assert.notDeepEqual(newColor,oldColor);
  assert.deepEqual(await page.evaluate(()=>sdk.appearance.read().values.fill),originalPaint);
  await escapeMenu(page,'shape-textColor-toggle','shape-textColor-panel');
  await control(page,'undo').click();
  assert.deepEqual(await page.evaluate(()=>sdk.text.read().format.color),oldColor);
  await control(page,'redo').click();
  assert.deepEqual(await page.evaluate(()=>sdk.text.read().format.color),newColor);
  await control(page,'undo').click();

  await openMenu(page,'parameters-toggle','properties',theme,'parameters');
  await control(page,'map-toggle').click();
  await control(page,'map-preview').waitFor();
  const map = await dimensions(control(page,'map-panel'));
  assert.deepEqual([map.width,map.height],[236,120],'desktop map frame matches the B editor');
  assert.equal(map.y + map.height,(await dimensions(control(page,'navigation-tools'))).y - 8);
  await page.waitForFunction(() => document.getElementById('map-image').naturalWidth === 220 &&
    document.getElementById('map-image').naturalHeight === 104);
  await capture(page,theme+'-shell',{debug:control(page,'properties'),map:control(page,'map-panel'),
    identity:control(page,'identity'),right:control(page,'share-tools'),navigation:control(page,'navigation-tools'),
    pages:control(page,'page-navigation')});
  await control(page,'map-toggle').click();
  for (const name of ['diagnostics','drawing']) {
    await control(page,'debug-tab-'+name).click();
    await capture(page,theme+'-debug-'+name,{panel:control(page,'properties')});
  }
  await escapeMenu(page,'parameters-toggle','properties');
  await openMenu(page,'page-toggle','page-panel',theme,'sidebar');
  const currentPage = control(page,'page-list').locator('[aria-current="page"]');
  assert.match(await currentPage.innerText(),/第 1 页/);
  assert.equal((await dimensions(currentPage)).height,54);
  for (const name of ['comments','sections']) {
    const before = await selection(page);
    await control(page,'page-tab-'+name).click();
    assert.deepEqual(await selection(page),before);
    await capture(page,theme+'-'+name,{panel:control(page,'page-panel')});
  }
  await escapeMenu(page,'page-toggle','page-panel');
  const zoom = await openMenu(page,'zoom-level','zoom-preset-panel',theme,'zoom');
  const zoomBounds = await dimensions(zoom);
  assert.equal(zoomBounds.y + zoomBounds.height,(await dimensions(control(page,'navigation-tools'))).y - 14);
  assert.equal(await zoom.getByRole('button',{name:'100%'}).getAttribute('aria-pressed'),'true');
  await escapeMenu(page,'zoom-level','zoom-preset-panel');
  const pen = page.locator('#ink-options [data-brush="round-handdrawn"]');
  await showPens(page);
  await pen.click();
  const brush = control(page,'brush-settings-panel');
  await brush.waitFor();
  const widthSamples = brush.getByRole('group',{name:'笔宽',exact:true}).locator('button:visible svg');
  assert.deepEqual(await widthSamples.evaluateAll(icons=>icons.map(icon=>[
    icon.getBoundingClientRect().width,icon.getBoundingClientRect().height,
    icon.firstElementChild.getAttribute('d'),Number(icon.getAttribute('stroke-width')),
  ])),[1.35,2.2,3.2,4.6,6].map(weight=>[36,22,'M5 15C13 15 16 7 23 9S32 13 37 7',weight]));
  assert.deepEqual((await dimensions(top.locator('[data-tool="tool:0"]'))).icon,[19,19]);
  assert.deepEqual((await dimensions(pen)).icon,[24,24]);
  measures[theme+'-main-pen'] = await dimensions(top.locator('[data-tool="tool:0"]'));
  measures[theme+'-tray-pen'] = await dimensions(pen);
  await capture(page,theme+'-brush',{tray:control(page,'brush-tools'),options:brush});
  await page.keyboard.press('Escape');
  await openMenu(page,'brush-settings-toggle','brush-settings-panel',theme,'ink');
  const shared = control(page,'shared-custom-color'), before = await selection(page);
  const beforeBrush = await page.evaluate(() => sdk.readBrushConfig());
  await shared.click();
  await brush.getByRole('slider',{name:'饱和度与明度'}).press('End');
  await capture(page,theme+'-custom-ink',{panel:brush});
  await page.keyboard.press('Escape');
  assert.equal(await focusId(page),'shared-custom-color');
  assert.deepEqual(await page.evaluate(() => sdk.readBrushConfig()),beforeBrush);
  await shared.click();
  await brush.getByRole('slider',{name:'饱和度与明度'}).press('End');
  await brush.getByRole('slider',{name:'色相'}).fill('212');
  await brush.getByRole('button',{name:'采用自定义颜色'}).click();
  await page.waitForFunction(before => sdk.readBrushConfig().color.some((value,index) => value !== before[index]),beforeBrush.color);
  assert.deepEqual(await selection(page),before);
  await escapeMenu(page,'brush-settings-toggle','brush-settings-panel');
  const eraser = control(page,'brush-eraser');
  await eraser.press('ArrowDown');
  await capture(page,theme+'-eraser',{menu:control(page,'tool-options-row')});
  await escapeMenu(page,'brush-eraser','tool-options-row');
  await page.close();
}

async function narrowEditor() {
  const page = await open({width:390,height:622},'light',true);
  const view = id => control(page,id);
  const press = id => view(id).tap();
  const sheet = view('narrow-sheet');
  const brush = view('brush-settings-panel');
  const touchTargets = async areas => {
    for (const area of areas) {
      for (const control of await view(area).locator('button:visible').all()) {
        const {width,height} = await dimensions(control);
        assert(width >= 44 && height >= 44,`${(await label(control))[0]} has a ${width}×${height} touch target`);
      }
    }
  };
  const checkViewport = async (width,height) => {
    await page.setViewportSize({width,height});
    await page.waitForFunction(([width,height]) => {
      const {surface} = sdk.readState();
      return surface.available && surface.width === width && surface.height === height;
    },[width,height]);
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth),width);
    assert.equal(await view('drawing-tools').isVisible(),false);
    assert.equal(await view('navigation-tools').isVisible(),false);
    assert.deepEqual(await view('narrow-primary').locator('button:visible').evaluateAll(controls =>
      controls.map(control => control.id)),['narrow-pen','narrow-more']);
    await touchTargets(['identity','share-tools','narrow-primary']);
    assert.deepEqual(await dimensions(view('narrow-primary')).then(({width,height})=>[width,height]),[105,54]);
  };

  await checkViewport(390,622);
  await press('narrow-pen');
  const widthChoices = brush.getByRole('group',{name:'笔宽',exact:true});
  assert.equal(await widthChoices.getByRole('button').count(),5);
  await touchTargets(['brush-settings-panel']);
  const strip = view('ink-options');
  assert.equal(await strip.locator('button').count(),9);
  assert(await strip.evaluate(node=>node.scrollWidth > node.clientWidth));
  assert.equal(await strip.evaluate(node => getComputedStyle(node).scrollbarWidth),'none');
  const inkPosition = await dimensions(view('brush-settings-toggle'));
  await capture(page,'narrow-390-width',{picker:brush});
  await widthChoices.getByRole('button',{name:'12',exact:true}).tap();
  await page.waitForFunction(() => sdk.readBrushConfig().size === 12);
  const penColor = await page.evaluate(() => sdk.readBrushConfig().color);
  await strip.getByRole('button',{name:'Marker',exact:true}).tap();
  await widthChoices.getByRole('button',{name:'18',exact:true}).tap();
  await page.waitForFunction(() => sdk.readBrushConfig().size === 18);
  await press('brush-settings-toggle');
  const palette = view('shared-colors');
  assert.equal(await palette.getByRole('button').count(),11);
  await capture(page,'narrow-390-ink',{picker:brush});
  await palette.getByRole('button',{name:'绿',exact:true}).tap();
  await page.waitForFunction(() => Math.round(sdk.readBrushConfig().color[1]*255) === 132);
  await press('shared-custom-color');
  await view('brush-settings-panel').getByRole('button',{name:'取消自定义颜色',exact:true}).waitFor();
  await page.keyboard.press('Escape');
  assert.equal(await focusId(page),'shared-custom-color');
  await strip.getByRole('button',{name:'Pen',exact:true}).tap();
  await page.waitForFunction(() => sdk.readBrushConfig().size === 12);
  assert.deepEqual(await page.evaluate(() => sdk.readBrushConfig().color),penColor,'choosing green for Marker keeps the original Pen color');
  await strip.getByRole('button',{name:'Marker',exact:true}).tap();
  await page.waitForFunction(() => sdk.readBrushConfig().size === 18);
  assert.deepEqual(await page.evaluate(() => sdk.readBrushConfig().color.slice(0,3).map(value=>Math.round(value*255))),[64,132,85]);
  assert.equal((await dimensions(view('brush-settings-toggle'))).x,inkPosition.x);

  await press('narrow-brush-collapse');
  assert.equal(await focusId(page),'narrow-pen');
  assert.equal(await page.evaluate(() => sdk.readState().tool),0);
  await draw(page,[70,220],[210,265]);
  await page.waitForFunction(() => sdk.readState().objects === 1 && !sdk.readState().pending?.intents.length);
  await press('narrow-pen');
  await view('brush-eraser').tap();
  const local = view('eraser-parameters').getByRole('button',{name:'局部擦除',exact:true});
  const whole = view('eraser-parameters').getByRole('button',{name:'整个对象',exact:true});
  await local.tap();
  await page.waitForFunction(() => sdk.readState().eraserMode === 2 && sdk.readState().tool === 2);
  assert.equal(await local.getAttribute('aria-pressed'),'true');
  await whole.tap();
  await page.waitForFunction(() => sdk.readState().eraserMode === 1 && sdk.readState().tool === 2);
  assert.equal(await whole.getAttribute('aria-pressed'),'true');
  assert.equal(await view('brush-settings-toggle').isDisabled(),true);
  assert.equal((await dimensions(view('brush-settings-toggle'))).x,inkPosition.x);
  await capture(page,'narrow-390-eraser',{picker:brush});
  await press('narrow-brush-collapse');
  await draw(page,[110,170],[160,295]);
  await page.waitForFunction(() => sdk.readState().objects === 0 && !sdk.readState().pending?.intents.length);
  await press('narrow-pen');
  await press('narrow-brush-done');
  await page.waitForFunction(() => sdk.readState().tool === 1);
  assert.equal(await view('narrow-pen').getAttribute('aria-pressed'),'false');

  await checkViewport(580,622);
  await openMenu(page,'board-toggle','narrow-sheet','light','narrow-580-settings');
  await view('settings-open').waitFor();
  assert.deepEqual(await dimensions(sheet).then(({x,y,width})=>[x,y,width]),[9,63,300]);
  await view('narrow-settings').getByRole('button',{name:'视图与历史',exact:true}).tap();
  await press('undo');
  await page.waitForFunction(() => sdk.readState().objects === 1);
  await press('redo');
  await page.waitForFunction(() => sdk.readState().objects === 0);
  await press('anchor-zoom-out');
  const zoomed = await selection(page);
  assert(zoomed.camera.scale < 1);
  await capture(page,'narrow-580-view',{panel:sheet});
  await page.keyboard.press('Escape');
  assert.equal(await page.evaluate(() => document.activeElement.textContent),'视图与历史');
  await press('settings-open');
  const appearance = view('editor-settings');
  await appearance.getByRole('button',{name:'外观',exact:true}).tap();
  const pill=appearance.getByRole('switch',{name:'胶囊工具栏'});
  await pill.tap();
  assert.equal((await dimensions(view('narrow-primary'))).radius,10);
  await pill.tap();
  await appearance.getByRole('button',{name:'偏好',exact:true}).tap();
  await appearance.getByRole('button',{name:'雾调莫兰迪',exact:true}).tap();
  assert.deepEqual(await selection(page),zoomed,'appearance preferences preserve document and camera');
  await capture(page,'narrow-580-appearance',{panel:appearance});
  await press('settings-close');
  await press('board-toggle');
  await view('narrow-settings').getByRole('button',{name:'页面',exact:true}).tap();
  assert.equal(await view('page-list').locator('[aria-current=page]').count(),1);
  await press('narrow-back');
  await press('parameters-toggle');
  await view('debug-tab-diagnostics').tap();
  await view('diagnostic-content').waitFor();
  await press('narrow-close');
  assert.equal(await focusId(page),'parameters-toggle');

  await checkViewport(320,622);
  await view('narrow-more').press('ArrowDown');
  assert.equal(await page.evaluate(() => document.activeElement.textContent),'点选');
  const tools = view('narrow-tools');
  await tools.getByRole('button',{name:'图形',exact:true}).tap();
  await page.waitForFunction(() => sdk.readState().creationMode && sdk.readState().shape===0);
  await draw(page,[79,218],[240,322]);
  await page.waitForFunction(() => sdk.readSelection().kind === 1 && !sdk.readState().pending?.intents.length);
  await page.evaluate(async () => {
    await sdk.text.edit(sdk.readSelection().primary);
    await sdk.text.replace('重建笔迹');
    await sdk.text.finish();
  });
  assert.equal(await view('shape-toolbar').isVisible(),false);
  const selected = await selection(page);
  await openMenu(page,'narrow-more','narrow-sheet','light','narrow-320-more');
  const selectionRow = view('narrow-current-selection');
  assert.equal(await selectionRow.getByText('当前选区',{exact:true}).count(),0,'the object entry needs no separate selection heading');
  const selectionEntry = selectionRow.getByRole('button',{name:'编辑「重建笔迹」',exact:true});
  await selectionEntry.tap();
  const objectTools = view('narrow-selection');
  await touchTargets(['narrow-sheet']);
  await capture(page,'narrow-320-object',{panel:sheet});
  assert.deepEqual(await selection(page),selected);
  assert.equal(await view('shape-changeShape-toggle').isDisabled(),true);
  await press('shape-fill-toggle');
  await view('shape-fill-panel').getByRole('button',{name:'蓝',exact:true}).tap();
  await page.waitForFunction(() => Math.round(sdk.appearance.read().values.fill[2]*255) === 194);
  await page.keyboard.press('Escape');
  assert.equal(await focusId(page),'shape-fill-toggle');
  await press('shape-actions-toggle');
  await press('object-lock');
  assert.deepEqual(await label(objectTools.locator('button:visible')),['解锁']);
  await press('shape-unlock');
  await page.evaluate(() => sdk.multi.setPermission('contextUnavailable'));
  await page.waitForFunction(() => !sdk.appearance.read().writable &&
    document.getElementById('shape-fill-toggle').disabled);
  await press('shape-actions-toggle');
  assert.equal(await view('object-duplicate').isDisabled(),true);
  await page.evaluate(() => sdk.multi.setPermission('localSingleUser'));
  await page.keyboard.press('Escape');
  await page.keyboard.press('Escape');
  assert.equal(await selectionEntry.evaluate(entry=>entry===document.activeElement),true);
  await page.keyboard.press('Escape');
  assert.equal(await focusId(page),'narrow-more');

  const beforeResize = await selection(page);
  for (const [width,height,wide] of [[839,925,false],[1366,900,true],[1100,1280,false],[1366,900,true]]) {
    await page.setViewportSize({width,height});
    await page.waitForFunction(([width,wide]) => sdk.readState().surface.width === width &&
      document.body.dataset.landscapeChrome === String(wide),[width,wide]);
    assert.deepEqual(await selection(page),beforeResize);
    assert.equal(await view('drawing-tools').isVisible(),wide);
    assert.equal(await view('narrow-primary').isVisible(),!wide);
    if (width === 839) await capture(page,'narrow-839-after-resize',{bar:view('narrow-primary')});
  }
  await page.close();
}

async function conditionalTools() {
  const page = await open({width:1536,height:960},'dark');
  const toolbar = control(page,'shape-toolbar');
  const shapeMenu = control(page,'shape-options');
  const chooseShape = async label => {
    await control(page,'shape-tool').click();
    await shapeMenu.getByRole('button',{name:label,exact:true}).click();
  };
  const expectButtons = async expected => {
    await toolbar.waitFor();
    assert.deepEqual(await label(toolbarControls(page)),expected);
  };
  const first = [440,310], last = [640,435];
  await chooseShape('矩形');
  await draw(page,first,last);
  await expectButtons(['变换图形','填充','描边','外观','More actions']);
  await capture(page,'dark-empty-shape',{bar:control(page,'shape-toolbar-buttons')});
  const beforeLock = await selection(page);
  await openMenu(page,'shape-actions-toggle','shape-actions-panel','dark');
  await control(page,'object-lock').click();
  await expectButtons(['解锁']);
  assert.deepEqual((await selection(page)).selected,beforeLock.selected);
  await assert.rejects(page.evaluate(() => sdk.appearance.patch({opacity:.2})),/REJECTED|BUSY/);
  await capture(page,'dark-locked',{bar:control(page,'shape-toolbar-buttons')});
  await control(page,'shape-unlock').click();
  await control(page,'shape-fill-toggle').waitFor();
  await page.mouse.move(530,360);
  await page.mouse.down();
  await page.mouse.move(548,368,{steps:3});
  await toolbar.waitFor({state:'hidden'});
  await page.mouse.up();
  await toolbar.waitFor();

  await chooseShape('三角形');
  await draw(page,[780,330],[960,475]);
  await page.waitForFunction(() => sdk.readState().objects === 2 && !sdk.readState().creationMode &&
    !sdk.readState().pending?.intents.length);
  await page.locator('#drawing-tools [data-tool="tool:1"]').click();
  await page.waitForFunction(() => sdk.readState().selectionMode === 0 && sdk.readState().tool === 1);
  await draw(page,[380,255],[1010,510]);
  await page.waitForFunction(() => sdk.readSelection().count === 2);
  const multi = await openMenu(page,'shape-fill-toggle','shape-fill-panel','dark','multi');
  await multi.getByRole('button',{name:'绿',exact:true}).click();
  await page.waitForFunction(() => sdk.appearance.read().objects.every(o => o.values.fill[1] > .6));
  await escapeMenu(page,'shape-fill-toggle','shape-fill-panel');
  const beforePermission = await selection(page);
  const appearanceBefore = await page.evaluate(() => sdk.appearance.read());
  await page.evaluate(() => sdk.multi.setPermission('contextUnavailable'));
  await assert.rejects(page.evaluate(observation => sdk.appearance.patch({opacity:.3},observation),appearanceBefore),
    /STALE_APPEARANCE|REJECTED|BUSY/);
  await assert.rejects(page.evaluate(() => sdk.duplicateSelection()), /BUSY|REJECTED/);
  await openMenu(page,'shape-actions-toggle','shape-actions-panel','dark','permission');
  assert.equal(await control(page,'shape-fill-toggle').isDisabled(),true);
  assert.equal(await control(page,'object-duplicate').isDisabled(),true);
  assert.deepEqual(await selection(page),beforePermission);
  await escapeMenu(page,'shape-actions-toggle','shape-actions-panel');
  await page.evaluate(() => sdk.multi.setPermission('localSingleUser'));
  await toolbar.getByRole('button',{name:'组合',exact:true}).click();
  await page.waitForFunction(() => sdk.readSelection().kind === 9);
  await expectButtons(['取消组合','More actions']);
  assert.equal(await toolbar.getByRole('button',{name:'取消组合',exact:true}).isEnabled(),true);
  await openMenu(page,'shape-actions-toggle','shape-actions-panel','dark','group');
  await escapeMenu(page,'shape-actions-toggle','shape-actions-panel');

  await chooseShape('连线');
  await draw(page,[840,610],[1040,760]);
  await page.waitForFunction(() => sdk.readSelection().kind === 7);
  assert.equal(await control(page,'shape-fill-toggle').isVisible(),false);
  const route = await openMenu(page,'shape-routing-toggle','shape-routing-panel','dark','connector');
  assert.equal(await route.getByRole('group',{name:'起点',exact:true}).isVisible(),true);
  assert.equal(await route.getByRole('group',{name:'终点',exact:true}).isVisible(),true);
  await escapeMenu(page,'shape-routing-toggle','shape-routing-panel');

  await control(page,'sticky-tool').click();
  await page.mouse.click(260,580);
  await page.waitForFunction(() => sdk.readSelection().kind === 8 && sdk.text.read().phase !== 0 &&
    document.activeElement.matches('#canvas textarea'));
  await page.keyboard.insertText('便签');
  await page.waitForFunction(() => String.fromCharCode(...sdk.text.read().projection) === '便签');
  await page.keyboard.press('Control+Enter');
  await page.waitForFunction(() => sdk.text.read().phase === 0 && sdk.appearance.read().writable);
  await control(page,'shape-edit-text').waitFor();
  await capture(page,'dark-sticky',{bar:control(page,'shape-toolbar-buttons')});
  await control(page,'shape-edit-text').click();
  await page.waitForFunction(() => sdk.text.read().phase !== 0 && sdk.text.read().selection[1] === 2);
  await control(page,'shape-alignment-toggle').waitFor();
  await capture(page,'dark-sticky-edit',{bar:control(page,'shape-toolbar-buttons')});
  await page.keyboard.press('Control+Enter');
  await page.waitForFunction(() => sdk.text.read().phase === 0);
  await page.locator('#drawing-tools [data-tool="tool:4"]').click();
  await page.mouse.click(1110,400);
  await page.waitForFunction(() => sdk.text.read().phase !== 0 && document.activeElement.matches('#canvas textarea'));
  await page.keyboard.insertText('独立文字');
  await page.waitForFunction(() => String.fromCharCode(...sdk.text.read().projection) === '独立文字');
  await page.keyboard.press('Control+Enter');
  await page.waitForFunction(() => sdk.readSelection().kind === 4 && sdk.text.read().phase === 0 &&
    !sdk.readState().pending?.intents.length);
  await control(page,'shape-edit-text').waitFor();
  await expectButtons(['编辑文字','More actions']);
  await capture(page,'dark-text',{bar:control(page,'shape-toolbar-buttons')});
  await control(page,'shape-edit-text').click();
  await page.waitForFunction(() => sdk.text.read().selection[1] === 4);
  await expectButtons(['文字颜色','文字','文字对齐']);
  const beforeTheme = await selection(page);
  const textBeforeTheme = await page.evaluate(() => sdk.text.read());
  for (const theme of ['light','dark']) {
    await toggleTheme(page);
    await page.waitForFunction(theme => document.documentElement.dataset.appearance === theme,theme);
    // The settings dialog completes the IME composition (kApplied) without
    // ending the session or changing its selection, layout or text.
    assert.deepEqual(await page.evaluate(() => sdk.text.read()),{...textBeforeTheme,exit:3},
      'switching UI theme preserves an active text session');
    assert.deepEqual(await selection(page),beforeTheme);
  }
  await capture(page,'dark-text-edit',{bar:control(page,'shape-toolbar-buttons')});
  const typography = await openMenu(page,'shape-text-toggle','shape-text-panel','dark','text-edit-type');
  await typography.getByRole('button',{name:'粗体',exact:true}).click();
  await page.waitForFunction(() => sdk.text.read().phase !== 0 && sdk.text.read().format.bold);
  const color = await openMenu(page,'shape-textColor-toggle','shape-textColor-panel','dark');
  await color.getByRole('button',{name:'红',exact:true}).click();
  await page.waitForFunction(() => sdk.text.read().format.color[0] > .8 && sdk.text.read().format.color[1] < .25);
  const align = await openMenu(page,'shape-alignment-toggle','shape-alignment-panel','dark');
  await align.getByRole('button',{name:'右对齐',exact:true}).click();
  await page.waitForFunction(() => sdk.text.read().format.alignment === 3);
  await page.keyboard.press('Escape');
  await page.keyboard.press('Control+Enter');
  await control(page,'shape-edit-text').waitFor();
  await control(page,'shape-edit-text').click();
  await page.waitForFunction(() => sdk.text.read().phase !== 0 && sdk.text.read().format.bold &&
    sdk.text.read().format.alignment === 3 && sdk.text.read().format.color[0] > .8);
  await page.keyboard.press('Control+Enter');
  await control(page,'shape-actions-toggle').waitFor();
  await page.evaluate(() => sdk.panBy(125,0));
  await openMenu(page,'page-toggle','page-panel','dark');
  await toolbarClearOf(page,'page-panel');
  const actions = await openMenu(page,'shape-actions-toggle','shape-actions-panel','dark');
  await page.waitForFunction(() => document.getElementById('shape-actions-panel').getBoundingClientRect().right <
    document.getElementById('page-panel').getBoundingClientRect().left);
  await capture(page,'dark-drawer-avoidance',{menu:actions});
  await escapeMenu(page,'shape-actions-toggle','shape-actions-panel');
  await escapeMenu(page,'page-toggle','page-panel');
  await openMenu(page,'parameters-toggle','properties','dark');
  await toolbarClearOf(page,'properties');
  await escapeMenu(page,'parameters-toggle','properties');
  const inkCount = (await selection(page)).objects + 1;
  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await draw(page,[535,630],[690,670]);
  await page.waitForFunction(count => sdk.readState().objects === count && !sdk.readState().pending?.intents.length,inkCount);
  await page.locator('#drawing-tools [data-tool="tool:1"]').click();
  await page.mouse.click(610,650);
  await page.waitForFunction(() => [5,6].includes(sdk.readSelection().kind));
  const ink = await openMenu(page,'shape-more-toggle','properties','dark');
  assert.equal(await ink.getByRole('spinbutton',{name:'位置 X',exact:true}).isVisible(),true);
  await capture(page,'dark-selected-ink',{bar:control(page,'shape-toolbar-buttons'),panel:ink});
  await escapeMenu(page,'shape-more-toggle','properties');
  await page.close();
}

async function landscapeTouch() {
  const tablet = await open({width:1180,height:820},'light',true);
  const {header,footer} = await checkLandscapeBars(tablet,true);
  const bar = await dimensions(control(tablet,'drawing-tools'));
  const [identity,share] = await Promise.all(headerBars.map(id => dimensions(control(tablet,id))));
  assert.deepEqual([identity.height,bar.height,share.height],[46,46,46],'touch header row preserves its layout space');
  assert.equal(identity.y,share.y);
  assert(bar.y > share.y);
  [identity,share].forEach((row,index) => {
    const shell = header[index];
    assert.equal(shell.y + shell.height / 2,row.y + row.height / 2);
  });
  const activeTool = control(tablet,'drawing-tools').locator('button[aria-pressed=true]').first();
  const mainButtons = await control(tablet,'drawing-tools').locator('button:visible').all();
  const cells = await Promise.all(mainButtons.map(dimensions));
  for (let index = 1; index < cells.length; index++) {
    assert.equal(cells[index].x-cells[index-1].x,index===2 ? 45 : 44,'only the divider after select adds a pixel');
  }
  assert.deepEqual(await activeTool.evaluate(button => {
    const {width,height,borderRadius} = getComputedStyle(button,'::before');
    return [width,height,borderRadius];
  }),['32px','32px','50%']);
  const touchTargets = async areas => {
    for (const area of areas) {
      for (const button of await control(tablet,area).locator('button:visible').all()) {
        const {width,height} = await dimensions(button);
        assert(width >= 44 && height >= 44,`${(await label(button))[0]} in ${area} has ${width}×${height} touch target`);
      }
    }
  };
  await touchTargets([...headerBars,...footerBars]);
  await capture(tablet,'landscape-touch',{header:control(tablet,'tools'),footer:control(tablet,'board-chrome')});
  const tapAboveShell = async (triggerId,panelId,shell) => {
    const trigger = await dimensions(control(tablet,triggerId));
    const panel = control(tablet,panelId);
    const beforeMenu = await selection(tablet);
    assert(trigger.y + 1 < shell.y,'the tap is above the visible toolbar');
    await tablet.touchscreen.tap(trigger.x + trigger.width / 2,trigger.y + 1);
    await panel.waitFor({state:'visible'});
    assert.deepEqual(await selection(tablet),beforeMenu);
    return panel;
  };
  await tapAboveShell('board-toggle','board-tools',header[0]);
  await escapeMenu(tablet,'board-toggle','board-tools');
  const shapeMenu = await tapAboveShell('shape-tool','tool-options-row',footer[1]);
  const shapeBox = await dimensions(shapeMenu);
  assert.equal(shapeBox.y + shapeBox.height,bar.y - 6,'shape menu opens above the primary toolbar');
  await touchTargets(['shape-options']);
  await escapeMenu(tablet,'shape-tool','tool-options-row');
  const properties = await tapAboveShell('parameters-toggle','properties',header[1]);
  assert.equal((await dimensions(properties)).y,share.y + share.height + 10,'debug panel follows the header');
  await escapeMenu(tablet,'parameters-toggle','properties');
  const nav = await dimensions(control(tablet,'navigation-tools'));
  const map = await tapAboveShell('map-toggle','map-panel',footer[0]);
  const mapBounds = await dimensions(map);
  assert.equal(mapBounds.y + mapBounds.height,nav.y - 8);
  await control(tablet,'map-toggle').tap();
  await map.waitFor({state:'hidden'});
  const zoom = await tapAboveShell('zoom-level','zoom-preset-panel',footer[0]);
  const zoomBounds = await dimensions(zoom);
  assert.equal(zoomBounds.y + zoomBounds.height,nav.y - 14);
  await escapeMenu(tablet,'zoom-level','zoom-preset-panel');
  const pages = await tapAboveShell('page-toggle','page-panel',footer[2]);
  const pageBounds = await dimensions(pages);
  assert.equal(pageBounds.y + pageBounds.height,bar.y);
  await escapeMenu(tablet,'page-toggle','page-panel');
  await showPens(tablet);
  const brush = await openMenu(tablet,'brush-settings-toggle','brush-settings-panel','light','touch-brush');
  const brushBounds = await dimensions(brush);
  assert.equal(brushBounds.y + brushBounds.height,(await dimensions(control(tablet,'brush-tools'))).y - 8);
  await touchTargets(['shared-colors']);
  await control(tablet,'shared-custom-color').click();
  await touchTargets(['brush-settings-panel']);
  await tablet.keyboard.press('Escape');
  await escapeMenu(tablet,'brush-settings-toggle','brush-settings-panel');
  await tablet.close();
}

async function landscapeGlass(theme, touch = false) {
  const page = await open({width:1180,height:820},theme,touch);
  const name = 'glass-'+theme+(touch ? '-touch' : '');
  await openAppearance(page);
  const glass = control(page,'editor-settings').getByRole('switch',{name:'毛玻璃浮层'});
  assert.equal(await glass.getAttribute('aria-checked'),'false');
  const before = await selection(page);
  const positions = async () => Promise.all([...headerBars,...footerBars].map(id => control(page,id).boundingBox()));
  const solidPositions = await positions();
  await glass.press('Space');
  assert.equal(await glass.getAttribute('aria-checked'),'true');
  assert.deepEqual(await selection(page),before,'toggling glass preserves the board, camera and history');
  assert.deepEqual(await positions(),solidPositions,'the material does not move the controls');
  await control(page,'settings-close').click();

  const backdrop = async (id, pseudo) => control(page,id).evaluate((el, pseudo) =>
    getComputedStyle(el,pseudo).backdropFilter || getComputedStyle(el,pseudo).webkitBackdropFilter,pseudo);
  for (const id of ['identity','drawing-tools','share-tools','navigation-tools','page-navigation']) {
    assert.match(await backdrop(id+'-shell',null),/blur\(/,id+' blurs the actual backdrop');
  }
  await showPens(page);
  assert.match(await backdrop('brush-tools','::before'),/blur\(/);
  const triggerCheck = async (selector, state) => {
    const trigger = page.locator(selector);
    assert.equal(await trigger.getAttribute(state),'true');
    const values = await trigger.evaluate(el => {
      const glyphs = [...el.querySelectorAll('svg,.shared-ink,.debug-tag,.fill-chip,#zoom-level > span')]
        .filter(child => child.getClientRects().length).map(child => child.getBoundingClientRect());
      const bounds = el.getBoundingClientRect();
      const highlight = getComputedStyle(el,'::before');
      const x = bounds.left + el.clientLeft + parseFloat(highlight.left);
      const y = bounds.top + el.clientTop + parseFloat(highlight.top);
      const width = parseFloat(highlight.width), height = parseFloat(highlight.height);
      return {
        filter: highlight.backdropFilter || highlight.webkitBackdropFilter,
        surrounds: glyphs.length > 0 && glyphs.every(glyph => glyph.left >= x-width/2-1 &&
          glyph.right <= x+width/2+1 && glyph.top >= y-height/2-1 && glyph.bottom <= y+height/2+1),
      };
    });
    assert.match(values.filter,/blur\(/,selector+' uses a glass highlight');
    assert(values.surrounds,selector+' highlight covers its glyphs');
  };
  await triggerCheck('#drawing-tools [data-tool="tool:0"]','aria-pressed');
  const pens = await page.locator('#ink-options button[data-brush]:visible').all();
  const selectedPen = page.locator('#ink-options button[data-brush="round-handdrawn"]');
  const neighbor = pens[1];
  const nib = button => button.locator('.nib-icon').boundingBox();
  const [penFrame,neighborFrame] = await Promise.all([nib(selectedPen),nib(neighbor)]);
  assert.equal(penFrame.y,neighborFrame.y,'the selected nib stays on the same row');
  await checkBrushUnderline(selectedPen);
  await neighbor.click();
  assert.equal(await neighbor.getAttribute('aria-pressed'),'true');
  assert.deepEqual(await nib(neighbor),neighborFrame,'selecting a nib leaves its position unchanged');
  assert.deepEqual(await nib(selectedPen),penFrame,'deselecting a nib leaves its position unchanged');
  await checkBrushUnderline(neighbor);
  if (touch) {
    const strip = control(page,'ink-options');
    await strip.evaluate(node => { node.scrollLeft = node.scrollWidth; });
    await pens.at(-1).tap();
    assert.equal(await pens.at(-1).getAttribute('aria-pressed'),'true');
    assert.equal((await nib(pens.at(-1))).y,penFrame.y);
    await checkBrushUnderline(pens.at(-1));
    await pens.at(-2).hover();
    assert.equal(await pens.at(-2).evaluate(button => getComputedStyle(button,'::before').backdropFilter),'none',
      'touch layouts suppress a leftover hover highlight next to the selected pen');
    await capture(page,name+'-scrolled-pen',{tray:control(page,'brush-tools')});
    await strip.evaluate(node => { node.scrollLeft = 0; });
  }
  await selectedPen.click();
  for (const [trigger,panel] of [['board-toggle','board-tools'],['parameters-toggle','properties'],
    ['zoom-level','zoom-preset-panel'],['page-toggle','page-panel'],['brush-settings-toggle','brush-settings-panel']]) {
    if (trigger==='brush-settings-toggle') await showPens(page);
    await openMenu(page,trigger,panel,theme);
    await triggerCheck('#'+trigger,'aria-expanded');
    if (touch) await capture(page,name+'-'+trigger);
    await escapeMenu(page,trigger,panel);
  }
  await control(page,'map-toggle').click();
  await triggerCheck('#map-toggle','aria-expanded');
  await control(page,'map-toggle').click();
  assert.deepEqual(await selection(page),before);

  await draw(page,[500,557],[633,617]);
  await page.waitForFunction(() => sdk.readState().objects === 1 && sdk.readState().canUndo);
  await control(page,'zoom-level').click();
  await control(page,'zoom-preset-panel').getByRole('button',{name:'200%',exact:true}).click();
  await page.waitForFunction(() => sdk.readState().camera.scale === 2);
  await page.mouse.move(965,460);
  await showPens(page);
  await capture(page,name+'-on',{tray:control(page,'brush-tools'),header:control(page,'tools')});
  const withStroke = await selection(page);
  await openAppearance(page);
  await glass.click();
  await control(page,'settings-close').click();
  assert.deepEqual(await selection(page),withStroke,'toggling back preserves the stroke and zoom');
  assert.equal(await backdrop('identity-shell',null),'none');
  await page.mouse.move(965,460);
  await showPens(page);
  await capture(page,name+'-off',{tray:control(page,'brush-tools'),header:control(page,'tools')});
  await openAppearance(page);
  await glass.click();
  await page.reload();
  await page.locator('#tools[aria-busy="false"]').waitFor({timeout:30000});
  assert.match(await backdrop('identity-shell',null),/blur\(/,'the preference is restored on reload');
  await control(page,'shape-tool').click();
  await control(page,'shape-options').getByRole('button',{name:'矩形',exact:true}).click();
  await draw(page,[435,300],[616,415]);
  await control(page,'shape-fill-toggle').waitFor();
  const fillPanel = await openMenu(page,'shape-fill-toggle','shape-fill-panel',theme);
  assert.match(await backdrop('shape-toolbar-buttons','::before'),/blur\(/);
  await triggerCheck('#shape-fill-toggle','aria-expanded');
  await capture(page,name+'-selection',{bar:control(page,'shape-toolbar-buttons'),panel:fillPanel});
  await escapeMenu(page,'shape-fill-toggle','shape-fill-panel');
  await page.setViewportSize({width:900,height:800});
  await page.waitForFunction(() => document.body.dataset.landscapeChrome === 'false');
  await openAppearance(page);
  assert.equal(await glass.isVisible(),false);
  assert.equal(await backdrop('brush-tools','::before'),'none','narrow layout keeps its solid controls');
  await page.close();
}

async function brushBoardColors() {
  const page = await open({width:1440,height:900},'light');
  const tray = control(page,'brush-tools'), palette = control(page,'shared-colors');
  const pens = tray.locator('button[data-brush]');
  assert.equal(await pens.count(),8);
  // Gray paper exposes both white and black ink, including translucent material brushes.
  await page.evaluate(() => sdk.setBackground({...sdk.readBackground(),color:[.5,.5,.5,1]}));
  await page.waitForFunction(() => {
    const ctx = document.createElement('canvas').getContext('2d');
    ctx.drawImage(sdk.canvas,100,120,1,1,0,0,1,1);
    return ctx.getImageData(0,0,1,1).data[0]===128;
  });
  const pick = async (visible,dark) => {
    await showPens(page);
    await control(page,'brush-settings-toggle').click();
    const choice = palette.getByRole('button',{name:visible ? '白' : '黑',exact:true});
    await choice.click();
    await page.waitForFunction(label => document.querySelector('#shared-colors [aria-pressed=true]')?.ariaLabel === label,
      visible ? '白' : '黑');
    await page.keyboard.press('Escape');
    const canonical = (visible === 255) !== dark ? 1 : 0;
    assert.deepEqual(await page.evaluate(()=>sdk.readBrushConfig().color.slice(0,3)),[canonical,canonical,canonical]);
    assert.equal(await control(page,'ink-color').inputValue(),visible ? '#ffffff' : '#000000');
    assert.equal(await tray.locator('.shared-ink').evaluate(el=>getComputedStyle(el).backgroundColor),
      `rgb(${visible}, ${visible}, ${visible})`);
  };
  const sample = (x,y,white,live) => page.waitForFunction(({x,y,white,live}) => {
    const src = live ? document.querySelector('#canvas canvas[id$="-preview"]') : sdk.canvas;
    if (!src || (live && src.style.visibility !== 'visible')) return false;
    const ctx = document.createElement('canvas').getContext('2d');
    ctx.fillStyle = '#808080';
    ctx.fillRect(0,0,160,48);
    ctx.drawImage(src,x+56,y-24,160,48,0,0,160,48);
    const pixels = ctx.getImageData(0,0,160,48).data;
    let hits=0;
    for(let i=0;i<pixels.length;i+=4) {
      if (white ? pixels[i]>144 : pixels[i]<112) ++hits;
    }
    return hits>24;
  },{x,y,white,live});
  const row = i => 128+i*86;
  const drawInk = async (x,i,white) => {
    const y=row(i), before=await selection(page);
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(x+224,y,{steps:16});
    await sample(x,y,white,true);
    await page.mouse.up();
    if (i===7) {
      assert.deepEqual(await selection(page),before,'the laser stays transient');
    } else {
      await sample(x,y,white,false);
      await page.waitForFunction(n=>sdk.readState().objects===n,before.objects+1);
    }
  };
  for (let i=0;i<8;i++) {
    await showPens(page);
    if(i) await pens.nth(i).click();
    await pick(0,false);
    await drawInk(180,i,false);
    await pick(255,false);
    await drawInk(550,i,true);
  }
  await capture(page,'ink-palette-light');
  const before = await selection(page);
  await toggleTheme(page);
  await page.waitForFunction(()=>sdk.readBoardColorMode()==='dark');
  assert.deepEqual(await selection(page),before);
  for (let i=0;i<7;i++) {
    await sample(180,row(i),true,false);
    await sample(550,row(i),false,false);
  }
  await page.waitForFunction(()=>[...document.querySelectorAll('button[data-brush] .nib-ink')]
    .every(n=>getComputedStyle(n).fill==='rgb(0, 0, 0)'));
  for (let i=0;i<8;i++) {
    await showPens(page);
    await pens.nth(i).click();
    await pick(255,true);
    await drawInk(920,i,true);
  }
  await capture(page,'ink-palette-dark');
  await toggleTheme(page);
  for (let i=0;i<7;i++) await sample(920,row(i),false,false);
  await page.close();
}

async function landscapeBrushColors() {
  const page = await open({width:1536,height:960},'light');
  const tray = control(page,'brush-tools');
  const pen = tray.getByRole('button',{name:'Pen',exact:true});
  const marker = tray.getByRole('button',{name:'Marker',exact:true});
  const nib = button => button.locator('.nib-ink').evaluate(icon => getComputedStyle(icon).fill);
  const swatch = () => tray.locator('.shared-ink').evaluate(dot => getComputedStyle(dot).backgroundColor);
  await showPens(page);
  const penGlyphs = await tray.locator('button[data-brush] .nib-ink').evaluateAll(tips => tips.map(tip => {
    const outline = tip.ownerSVGElement.querySelector('path:not(.nib-ink)');
    return {tipHeight:tip.getBBox().height, weight:parseFloat(getComputedStyle(outline).strokeWidth)};
  }));
  assert.equal(penGlyphs.length,8);
  assert(penGlyphs.every(({tipHeight}) => tipHeight <= 6),'each pen confines its color accent to a small tip');
  assert(penGlyphs.every(({weight}) => weight <= 1.4),'all pen outlines use a fine stroke');
  await checkBrushUnderline(pen);
  const before = await selection(page);
  const palette = await openMenu(page,'brush-settings-toggle','brush-settings-panel','light');
  await palette.getByRole('button',{name:'朱红',exact:true}).click();
  await escapeMenu(page,'brush-settings-toggle','brush-settings-panel');
  assert.equal(await nib(marker),'rgb(255, 235, 59)','changing Pen keeps Marker yellow');
  assert.equal(await nib(pen),'rgb(242, 120, 108)');
  assert.equal(await swatch(),'rgb(242, 120, 108)');
  await checkBrushUnderline(pen);
  assert.deepEqual(await selection(page),before);
  await draw(page,[360,280],[600,280]);
  await page.waitForFunction(() => sdk.readState().objects === 1);

  await showPens(page);
  await marker.click();
  await page.waitForFunction(() => sdk.readBrushConfig().family === 2);
  assert.equal(await swatch(),'rgb(255, 235, 59)');
  await openMenu(page,'parameters-toggle','properties','light');
  await control(page,'ink-color').fill('#71b9b5');
  await page.waitForFunction(() => Math.round(sdk.readBrushConfig().color[0]*255) === 113);
  await escapeMenu(page,'parameters-toggle','properties');
  await showPens(page);
  assert.equal(await nib(pen),'rgb(242, 120, 108)');
  assert.equal(await swatch(),'rgb(113, 185, 181)');
  await draw(page,[360,343],[600,343]);
  await page.waitForFunction(() => sdk.readState().objects === 2);
  const pixels = await page.evaluate(async () => {
    const {bytes} = await sdk.exportImage({format:'png',bounds:[430,270,470,353],padding:0,background:'transparent'});
    const bitmap = await createImageBitmap(new Blob([bytes],{type:'image/png'}));
    const canvas = new OffscreenCanvas(bitmap.width,bitmap.height);
    const context = canvas.getContext('2d');
    context.drawImage(bitmap,0,0);
    return [10,73].map(y => [...context.getImageData(20,y,1,1).data]);
  });
  assert(pixels[0][0] > 220 && pixels[0][1] < 140 && pixels[0][3] > 230,'exported Pen stroke is red');
  assert(pixels[1][1] > 165 && pixels[1][0] < 135 && pixels[1][3] > 60,'exported Marker stroke is teal');
  await showPens(page);
  await capture(page,'brush-colors-marker',{tray});

  await pen.click();
  await page.waitForFunction(() => sdk.readBrushConfig().family === 1);
  assert.equal(await swatch(),'rgb(242, 120, 108)');
  assert.equal(await nib(marker),'rgb(113, 185, 181)','inactive Marker retains its own color');
  await capture(page,'brush-colors-pen',{tray});
  await page.reload();
  await page.locator('#tools[aria-busy="false"]').waitFor({timeout:30000});
  await showPens(page);
  assert.equal(await swatch(),'rgb(242, 120, 108)');
  assert.equal(await nib(marker),'rgb(113, 185, 181)');
  await showPens(page);
  await marker.click();
  await page.waitForFunction(() => sdk.readBrushConfig().family === 2);
  assert.equal(await swatch(),'rgb(113, 185, 181)');
  assert.equal(await page.evaluate(() => sdk.readState().canUndo),false);
  await page.close();
}

async function responsiveFooter(touch) {
  const page = await open({width:1366,height:820},touch ? 'light' : 'dark',touch);
  const touchInput = touch ? await page.context().newCDPSession(page) : null;
  const view = id => control(page,id);
  await view('shape-tool').click();
  await view('shape-options').getByRole('button',{name:'矩形',exact:true}).click();
  await draw(page,[440,280],[650,405]);
  await page.waitForFunction(() => sdk.readState().selected.length === 1 && sdk.readState().canUndo);
  const before = await selection(page);
  const controls = ['fit','anchor-zoom-out','anchor-zoom-in'];
  await page.locator('#drawing-tools [data-tool="tool:0"]').press('ArrowDown');
  await view('brush-tools').waitFor();
  let lastWidth = Infinity;
  const sizes = [[1366,touch ? 3 : 0],[1200,touch ? 3 : 1],[1150,3],[1110,3],[1060,4],[1030,5]];
  if (touch) sizes.splice(2,0,[1180,3]);
  for (const [width,folded] of sizes) {
    await page.setViewportSize({width,height:820});
    await page.waitForFunction(width => sdk.readState().surface.width === width,width);
    const navigation = view('navigation-tools');
    const overflow = await navigation.evaluate(node => [node.scrollWidth-node.clientWidth,node.scrollHeight-node.clientHeight]);
    assert.deepEqual(overflow,[0,0],`${width}px navigation fits without scrolling (${touch ? 'touch' : 'mouse'})`);
    const tray = await dimensions(view('brush-tools'));
    const main=await dimensions(view('drawing-tools'));
    assert(Math.abs(tray.x+tray.width/2-main.x-main.width/2)<1,'pen tray centered over tools');
    assert(await view('undo').isVisible() && await view('redo').isVisible());
    assert(touch ? tray.width <= lastWidth : tray.width < lastWidth,
      `${width}px pen tray makes room without shrinking the pen buttons`);
    lastWidth = tray.width;
    const left = await dimensions(navigation), right = await dimensions(view('page-navigation'));
    const dock = await dimensions(view('tool-cluster'));
    assert(left.x + left.width < dock.x && dock.x + dock.width < right.x,'bottom controls do not overlap');
    assert(tray.y + tray.height < dock.y,'the pen tray is above the dock');
    if (touch && width === 1180) {
      const leftGap = dock.x - (left.x + left.width), rightGap = right.x - (dock.x + dock.width);
      assert(leftGap >= 8 && rightGap >= 8,`1180px footer gaps are ${leftGap}px and ${rightGap}px`);
      const fullPens = await view('ink-options').evaluate(strip => {
        const bounds = strip.getBoundingClientRect();
        return [...strip.querySelectorAll('button[data-brush]')].filter(button => {
          const pen = button.getBoundingClientRect();
          return pen.left >= bounds.left && pen.right <= bounds.right;
        }).length;
      });
      assert.equal(fullPens,5,'the touch tray initially shows five complete pen buttons');
      await capture(page,'footer-touch-1180',{tray:view('brush-tools'),nav:navigation});
    }
    const strip = await view('ink-options').evaluate(node => ({
      overflow: node.scrollWidth > node.clientWidth,
      scrollbar: getComputedStyle(node).scrollbarWidth,
      vertical: node.scrollHeight - node.clientHeight,
    }));
    assert.deepEqual(strip,{overflow:touch ? width < 1340 : folded > 0,scrollbar:'none',vertical:0});
    for (const [index,id] of controls.entries()) {
      assert.equal(await view(id).isVisible(),index >= folded,`${id} visibility at ${width}px`);
    }
    assert.deepEqual(await selection(page),before,`resizing to ${width}px preserves the board`);
  }

  const strip = view('ink-options');
  const ink = await dimensions(view('brush-settings-toggle'));
  const eraser = view('brush-eraser');
  const eraserBefore = await dimensions(eraser);
  if (touchInput) {
    const {x,y,width,height} = await dimensions(strip);
    // Chrome's synthetic gestures also check the host window's content bounds.
    const {windowId} = await touchInput.send('Browser.getWindowForTarget');
    await touchInput.send('Browser.setWindowBounds',{windowId,bounds:{width:1366,height:920}});
    await touchInput.send('Input.synthesizeScrollGesture',{
      x:Math.round(x+width-22),y:Math.round(y+height/2),xDistance:-190,
      speed:500,gestureSourceType:'touch',preventFling:true,
    });
  } else {
    await strip.hover();
    await page.mouse.wheel(0,300);
  }
  await page.waitForFunction(() => document.getElementById('ink-options').scrollLeft > 80);
  assert.equal((await dimensions(view('brush-settings-toggle'))).x,ink.x,'the color swatch stays fixed while the pen strip scrolls');
  assert.equal((await dimensions(eraser)).width,44);
  if (touch) assert.deepEqual(await dimensions(eraser),eraserBefore,'the eraser stays fixed while the pen strip scrolls');
  assert.deepEqual(await selection(page),before,'scrolling pens leaves the board alone');
  await capture(page,`footer-${touch ? 'touch' : 'mouse'}-1030`,{tray:view('brush-tools'),nav:view('navigation-tools')});

  const zoom = await openMenu(page,'zoom-level','zoom-preset-panel',touch ? 'light' : 'dark','footer-overflow');
  assert.equal(await view('zoom-level').getAttribute('aria-expanded'),'true');
  for (const id of controls) assert.equal(await zoom.locator('#'+id).isVisible(),true,`${id} is available in zoom`);
  assert.equal(await view('redo').isDisabled(),true);
  if (touch) {
    for (const option of await zoom.locator('button:visible').all()) {
      const {width,height} = await dimensions(option);
      assert(width >= 44 && height >= 44,'the zoom menu preserves touch targets');
    }
  }
  await view('anchor-zoom-out').click();
  await page.waitForFunction(() => Math.abs(sdk.readState().camera.scale - .8) < .000001);
  await view('anchor-zoom-in').click();
  await page.waitForFunction(() => Math.abs(sdk.readState().camera.scale - 1) < .000001);
  await view('fit').click();
  await page.waitForFunction(() => sdk.readState().camera.scale !== 1);
  assert.equal((await selection(page)).operation,before.operation,'view actions do not enter history');
  await view('undo').click();
  await page.waitForFunction(() => sdk.readState().objects === 0 && sdk.readState().canRedo);
  assert.equal(await view('undo').isDisabled(),true);
  await view('redo').click();
  await page.waitForFunction(() => sdk.readState().objects === 1 && !sdk.readState().canRedo);
  await escapeMenu(page,'zoom-level','zoom-preset-panel');

  const after = await selection(page);
  await page.setViewportSize({width:1023,height:820});
  await page.waitForFunction(() => sdk.readState().surface.width === 1023 && document.body.dataset.landscapeChrome === 'false');
  await view('narrow-primary').waitFor();
  assert.equal(await view('navigation-tools').isVisible(),false);
  assert.deepEqual(await selection(page),after);
  await view('board-toggle').click();
  await view('narrow-settings').getByRole('button',{name:'视图与历史',exact:true}).click();
  for (const id of controls) assert.equal(await view(id).isVisible(),true,`${id} restored in narrow navigation`);
  const sheet = view('narrow-sheet');
  assert.equal(await sheet.evaluate(node => getComputedStyle(node).scrollbarWidth),'none');
  assert.equal(await sheet.evaluate(node => node.scrollWidth - node.clientWidth),0);
  await page.close();
}

try {
  if (output) await fs.mkdir(output,{recursive:true});
  const narrowOnly = process.env.AXIOM_EDITOR_NARROW_ONLY;
  const footerOnly = process.env.AXIOM_EDITOR_FOOTER_ONLY;
  if (!narrowOnly) {
    await responsiveFooter(false);
    await responsiveFooter(true);
  }
  if (!footerOnly) await narrowEditor();
  if (!narrowOnly && !footerOnly) {
    await desktop('dark');
    await desktop('light');
    await conditionalTools();
    await landscapeTouch();
    await landscapeBrushColors();
    await brushBoardColors();
    await landscapeGlass('light');
    await landscapeGlass('dark',true);
  }
  assert.deepEqual(errors,[]);
  if (output) await fs.writeFile(path.join(output,'measurements.json'),JSON.stringify({screenshots,measures},null,2));
  if (!narrowOnly) console.log('Chrome verified footer reflow, scroll-free navigation, pen scrolling and zoom overflow commands for mouse and touch.');
  if (!footerOnly) console.log('Chrome verified narrow layouts, brush and eraser controls, both settings and selection sheets, and resize continuity.');
  if (!narrowOnly && !footerOnly) console.log('Chrome verified both editor themes, menu focus, explicit actions and undo/redo.');
  if (!narrowOnly && !footerOnly) console.log('Chrome verified per-brush nibs, swatches, exported stroke color and persistence.');
  if (!narrowOnly && !footerOnly) console.log('Chrome verified glass on desktop and touch, its persistence, and solid narrow layout.');
} finally {
  await browser.close();
}

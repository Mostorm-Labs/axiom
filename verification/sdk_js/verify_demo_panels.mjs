import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true, args: ['--no-proxy-server'],
});
try {
  const page = await browser.newPage({viewport:{width:1100,height:820},ignoreHTTPSErrors:true});
  page.setDefaultTimeout(7000);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const initialization = 'sdk = await openDemoRuntime(';
    assert(source.includes(initialization), 'missing Demo runtime initialization');
    const html = source.replace(initialization, 'sdk = window.sdk = await openDemoRuntime(');
    await route.fulfill({response, body:html});
  });
  // Keep the iframe cross-origin and its controls deterministic for the drag/interaction test.
  await page.route('https://www.youtube.com/embed/**', route => route.fulfill({
    contentType:'text/html', body:'<button onclick="this.textContent=\'Playing\'">Play</button>',
  }));
  const control = id => page.locator('#'+id);
  const open = id => control(id).click();
  const waitFor = (test, arg) => page.waitForFunction(test,arg,{timeout:7000});
  const load = async () => {
    await page.goto(url);
    await page.locator('#tools[aria-busy="false"]').waitFor();
    await waitFor(() => sdk.readState().surface.available);
  };
  const geometry = () => page.evaluate(() => {
    const {surface,camera,generation} = sdk.readState();
    const {x,y,width,height} = sdk.canvas.getBoundingClientRect();
    const dock = document.getElementById('tools').getBoundingClientRect().toJSON();
    return {surface,camera,generation,canvas:[x,y,width,height],dock};
  });
  const expectGeometry = async baseline => {
    // Allow a newly scheduled resize to reach the consumer SDK.
    await page.evaluate(() => new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve))));
    assert.deepEqual(await geometry(),baseline);
  };
  const expectCentered = async id => {
    const panel = await control(id).boundingBox();
    assert(panel && Math.abs(panel.x + panel.width / 2 - page.viewportSize().width / 2) < 2, id);
  };
  const expectRightProperties = async () => {
    const rect = await control('properties').boundingBox();
    assert(rect && Math.abs(rect.x + rect.width - (page.viewportSize().width - 12)) < 2);
  };
  const drag = async (x,y,dx,dy) => {
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(x+dx,y+dy,{steps:5});
    await page.mouse.up();
  };
  await load();
  const baseline = await geometry();
  const primary = await page.locator('#drawing-tools button').evaluateAll(buttons => buttons.map(button => ({
    name: button.getAttribute('aria-label'), icon: Boolean(button.querySelector('svg')),
  })));
  assert.deepEqual(primary.map(({name}) => name), ['平移','选择','画笔','橡皮擦','文字','便签','图形','插入']);
  assert(primary.every(({icon}) => icon), 'primary tools use labelled icons');
  for (const id of ['background-open','table-open','properties','shape-toolbar','page-panel','map-panel']) {
    assert.equal(await control(id).isVisible(),false,`${id} stays behind its entry on startup`);
  }
  await expectCentered('drawing-tools');
  await expectCentered('brush-tools');
  const brushDock = await control('brush-tools').boundingBox();
  assert(brushDock.y > 720 && brushDock.y + brushDock.height > 790);
  assert((await control('identity').boundingBox()).x < 30);
  assert((await control('navigation-tools').boundingBox()).y > 750);
  const [name, menu, parameters, pages, share] = await Promise.all(
    ['board-name','board-toggle','parameters-toggle','page-toggle','board-share'].map(id => control(id).boundingBox()));
  assert(name.x < menu.x && parameters.x < pages.x && pages.x < share.x);
  const background = await page.evaluate(() => sdk.readBackground());
  await open('appearance-toggle');
  await waitFor(() => document.documentElement.dataset.appearance === 'dark');
  assert.equal(await control('drawing-tools').evaluate(node => getComputedStyle(node).backgroundColor), 'rgb(36, 37, 46)');
  assert.deepEqual(await page.evaluate(() => sdk.readBackground()), background, 'interface theme keeps the board background');
  await expectGeometry(baseline);
  await open('appearance-toggle');
  await waitFor(() => document.documentElement.dataset.appearance === 'light');

  await open('brush-settings-toggle');
  const brushPanel = control('brush-settings-panel');
  const roundButton = page.locator('[data-brush="round-handdrawn"]');
  assert.equal(await roundButton.getAttribute('aria-pressed'), 'true');
  const readRoundDefaults = () => page.evaluate(() => {
    const {family, pressureSource, size, opacity, thinning, streamline, smoothing, startTaper, endTaper,
      easing, pressureModel, startCap, endCap, color} = sdk.readBrushConfig();
    return {family, pressureSource, size, opacity, thinning, streamline, smoothing, startTaper, endTaper,
      easing, pressureModel, startCap, endCap, color: color.map(value => Math.round(value * 255))};
  });
  const roundDefaults = {
    family: 1, pressureSource: 1, size: 16, opacity: 1, thinning: .5, streamline: 0, smoothing: .5,
    startTaper: 0, endTaper: 0, easing: 1, pressureModel: 2, startCap: true, endCap: true, color: [10,62,219,255],
  };
  assert(await page.evaluate(() => sdk.brushPresets().some(preset =>
    preset.profileId === 'round-handdrawn' && preset.revision === 6)), 'SDK must expose the new round pen preset');
  assert.deepEqual(await readRoundDefaults(), roundDefaults);
  const widthChoices = brushPanel.getByRole('button').and(brushPanel.locator('.group button'));
  assert.deepEqual(await widthChoices.allTextContents(), ['4','8','12','16','20']);
  assert.equal(await widthChoices.nth(3).getAttribute('aria-pressed'), 'true');
  assert.equal(await control('brush-settings-width').isVisible(), false);
  for (const width of [4,8,12,16,20]) {
    const choice = brushPanel.getByRole('button',{name:String(width),exact:true});
    await choice.click();
    await waitFor(value => sdk.readBrushConfig().size === value, width);
    assert.equal(await choice.getAttribute('aria-pressed'), 'true');
  }
  await page.keyboard.press('Escape');
  assert.equal(await control('brush-settings-panel').isVisible(),false);
  const brushNumber = label => control('properties').getByRole('spinbutton', {name:`${label}数值`});
  const setBrushNumber = async (label, value) => {
    const input = brushNumber(label);
    await input.fill(String(value));
    await input.press('Tab');
  };
  await open('brush-settings-toggle');
  await open('brush-parameters-open');
  await control('ink-round-mode').waitFor();
  assert.equal(await brushPanel.isVisible(),false);
  await setBrushNumber('颜色 Alpha', .375);
  await waitFor(() => sdk.readBrushConfig().color[3] === .375 && sdk.readBrushConfig().opacity === 1);
  await setBrushNumber('笔宽', .75);
  await waitFor(() => sdk.readBrushConfig().size === .75);
  await setBrushNumber('笔宽', 0);
  assert.equal(await brushNumber('笔宽').inputValue(), '0.75');
  await control('ink-round-mode').selectOption('1');
  await waitFor(() => sdk.readBrushConfig().roundMode === 1);
  assert.equal(await control('ink-thinning').isVisible(),false);
  assert.equal(await control('ink-pressure').isVisible(),false);
  assert.deepEqual(await page.evaluate(() => {
    const {size,color} = sdk.readBrushConfig();
    return [size,color[3]];
  }), [.75,.375]);
  await control('ink-round-mode').selectOption('2');
  await waitFor(() => sdk.readBrushConfig().roundMode === 2);
  await control('ink-thinning').waitFor();
  await open('properties-close');
  const highlighterPreset = await page.evaluate(() => sdk.brushPresets().find(preset =>
    preset.profileId === 'highlighter-compact-v1'));
  assert.deepEqual(highlighterPreset, {profileId:'highlighter-compact-v1', revision:1});
  const highlighter = page.getByRole('button', {name:'Marker',exact:true});
  await highlighter.click();
  await waitFor(() => sdk.readBrushConfig().family === 2);
  const highlightConfig = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(highlightConfig.size, 24);
  assert(Math.abs(highlightConfig.opacity - .45) < .000001);
  assert.equal(highlightConfig.markerAngle, Math.PI / 4);
  assert.equal(highlightConfig.markerFlatness, .6);
  assert.equal(highlightConfig.thinning, 0);
  assert.equal(highlightConfig.streamline, 0);
  assert.equal(highlightConfig.smoothing, .5);
  assert.equal(highlightConfig.startTaper, 0);
  assert.equal(highlightConfig.endTaper, 0);
  assert.equal(highlightConfig.startCap, false);
  assert.equal(highlightConfig.endCap, false);
  assert.equal(highlightConfig.pressureSource, 1);
  assert.equal(highlightConfig.pressureModel, 2);
  assert.equal(highlightConfig.easing, 1);
  assert.deepEqual(highlightConfig.color.map(value => Math.round(value * 255)), [255,235,59,255]);
  await open('brush-settings-toggle');
  assert.deepEqual(await widthChoices.allTextContents(), ['12','18','24','32','40']);
  const highlightWidth = brushPanel.getByRole('button', {name:'32', exact:true});
  await highlightWidth.click();
  await waitFor(() => sdk.readBrushConfig().size === 32);
  assert.equal(await highlightWidth.getAttribute('aria-pressed'), 'true');
  await page.keyboard.press('Escape');
  await open('parameters-toggle');
  const angle = control('properties').getByRole('spinbutton', {name:'笔头角度（度）数值'});
  assert.equal(await angle.inputValue(), '45');
  assert.equal(await control('properties').getByRole('spinbutton', {name:'透明度数值'}).inputValue(), '0.45');
  for (const field of ['ink-pressure', 'ink-color', 'ink-size', 'ink-opacity', 'ink-thinning',
    'ink-streamline', 'ink-smoothing', 'ink-startTaper', 'ink-endTaper', 'ink-markerAngle',
    'ink-markerFlatness', 'ink-easing', 'ink-pressure-model', 'ink-start-cap', 'ink-end-cap']) {
    const id = await control(field).getAttribute('aria-describedby');
    assert(id, field);
    assert(await control(id).isVisible(), field);
  }
  await angle.fill('-30.25');
  await angle.press('Tab');
  await waitFor(() => Math.abs(sdk.readBrushConfig().markerAngle - (-30.25 * Math.PI / 180)) < .000001);
  assert.equal(await control('ink-markerAngle').inputValue(), '-30.25');
  await setBrushNumber('起笔收尖（世界单位）', 2048);
  await waitFor(() => sdk.readBrushConfig().startTaper === 2048);
  await open('properties-close');
  const steel = page.getByRole('button', {name:'钢笔',exact:true});
  await steel.click();
  await waitFor(() => document.querySelector('[data-brush="fountain-pen-v1"]')?.getAttribute('aria-pressed') === 'true');
  assert.equal(await roundButton.getAttribute('aria-pressed'), 'false');
  const fountain = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(fountain.size, 8);
  assert.deepEqual(fountain.color, [0, 0, 0, 1]);
  await open('brush-settings-toggle');
  const fountainWidths = widthChoices;
  assert.deepEqual(await fountainWidths.allTextContents(), ['4','6','8','10','12']);
  assert.equal(await fountainWidths.nth(2).getAttribute('aria-pressed'), 'true');
  assert.equal(await control('brush-settings-width').isVisible(), false);
  for (const width of [4,6,8,10,12]) {
    const choice = brushPanel.getByRole('button',{name:String(width),exact:true});
    await choice.click();
    await waitFor(value => sdk.readBrushConfig().size === value, width);
    assert.equal(await choice.getAttribute('aria-pressed'), 'true');
  }
  await page.keyboard.press('Escape');
  await page.getByRole('button', {name:'铅笔',exact:true}).click();
  await waitFor(() => sdk.readBrushConfig().version === 3);
  const pencil = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(pencil.size, 16);
  assert.equal(pencil.thinning, 1);
  assert.equal(pencil.minWidthRatio, .1);
  assert.equal(pencil.maxWidthRatio, 1);
  await open('parameters-toggle');
  for (const [label, key, initial, value] of [
    ['最细比例', 'minWidthRatio', '0.1', '0.2'], ['最粗比例', 'maxWidthRatio', '1', '3'],
  ]) {
    const input = control('properties').getByRole('spinbutton', {name:`${label}数值`});
    assert.equal(await input.inputValue(), initial);
    await input.fill(value);
    await input.press('Tab');
    await waitFor(([key, expected]) => sdk.readBrushConfig()[key] === expected, [key, Number(value)]);
  }
  const pencilMaximum = control('properties').getByRole('spinbutton', {name:'最粗比例数值'});
  assert.equal(await pencilMaximum.getAttribute('max'), '3');
  await pencilMaximum.fill('0');
  await pencilMaximum.press('Tab');
  await waitFor(() => sdk.readBrushConfig().maxWidthRatio === 0 && sdk.readBrushConfig().minWidthRatio === 0);
  await open('properties-close');
  for (const [brush, family, color, field, label] of [
    ['粉笔', 3, [47,158,68,255], 'density', '粉笔覆盖率'],
    ['蜡笔', 4, [224,49,49,255], 'deposition', '蜡笔沉积'],
    ['水彩笔', 5, [115,185,239,255], 'wetEdge', '水彩湿边'],
  ]) {
    await page.getByRole('button', {name:brush,exact:true}).click();
    await waitFor(family => sdk.readBrushConfig().family === family, family);
    assert.deepEqual(await page.evaluate(() => sdk.readBrushConfig().color.map(value => Math.round(value * 255))), color);
    await open('parameters-toggle');
    await setBrushNumber(label, .25);
    await waitFor(field => sdk.readBrushConfig()[field] === .25, field);
    await setBrushNumber('纸纹尺度', 128);
    await waitFor(() => sdk.readBrushConfig().textureScale === 128);
    await setBrushNumber('最粗比例', 2);
    await waitFor(() => sdk.readBrushConfig().version === 3 && sdk.readBrushConfig().maxWidthRatio === 2);
    assert.equal(await control('ink-smoothing').isVisible(), false);
    await open('properties-close');
  }
  await page.getByRole('button', {name:'激光笔',exact:true}).click();
  await waitFor(() => sdk.readBrushConfig().family === 6);
  const laser = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(laser.size, 16);
  assert.equal(laser.opacity, .75);
  assert.equal(laser.laserTailLength, 1500);
  assert.equal(laser.laserFadeMs, 1500);
  assert.deepEqual(laser.color.map(channel => Math.round(channel * 255)), [255, 27, 12, 255]);
  await open('parameters-toggle');
  assert.equal(await control('ink-color').inputValue(), '#ff1b0c');
  for (const [field, key, value] of [
    ['拖尾长度（画板单位）数值', 'laserTailLength', 523],
    ['淡出时长（毫秒）数值', 'laserFadeMs', 1400],
  ]) {
    const input = control('properties').getByRole('spinbutton', {name:field});
    await input.fill(String(value));
    await input.press('Tab');
    await waitFor(([key,value]) => sdk.readBrushConfig()[key] === value, [key,value]);
  }
  await open('properties-close');
  await roundButton.click();
  await waitFor(() => sdk.readBrushConfig().family === 1);
  assert.deepEqual(await readRoundDefaults(), roundDefaults);
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 4));
  const historicalRound = await readRoundDefaults();
  assert.equal(historicalRound.thinning, .99);
  assert.equal(historicalRound.streamline, .13);
  assert.equal(historicalRound.smoothing, .61);
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 5));
  assert.deepEqual(await readRoundDefaults(), {...roundDefaults, color:[16,26,49,255]});
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 6));
  assert.deepEqual(await readRoundDefaults(), roundDefaults);
  assert.equal(parameters.y,pages.y);
  assert.equal(pages.y,share.y);
  assert.equal(await control('parameters-toggle').evaluate(button => button.parentElement.id),'parameters-entry');
  for (const [id,label] of [['board-toggle','菜单'],['parameters-toggle','参数'],['undo','撤销'],['redo','重做']]) {
    assert.equal(await control(id).getAttribute('aria-label'),label);
    assert.equal(await control(id).locator('svg').count(),1);
  }
  assert.equal(await control('undo').isDisabled(),true);
  assert.equal(await control('redo').isDisabled(),true);
  assert.equal((await control('board-name').textContent()).trim(),'无名称');
  await open('board-name');
  await control('board-title-input').fill('  导航验证  ');
  await control('board-title-input').press('Enter');
  assert.equal((await control('board-name').textContent()).trim(),'导航验证');
  await open('page-toggle');
  assert.match(await control('page-list').textContent(),/第 1 页 · 导航验证/);
  const pagePanel = await control('page-panel').boundingBox();
  assert(pagePanel.y >= share.y + share.height && pagePanel.y < 120,'pagination opens below its new top entry');
  await open('page-tab-sections');
  assert.equal(await control('page-list').textContent(),'暂无分区');
  await open('page-toggle');
  await control('page-panel').waitFor({state:'hidden'});
  await open('map-toggle');
  assert.equal(await control('map-message').textContent(),'画板为空');
  const mapSize = async () => {
    const {width,height} = await control('map-frame').boundingBox();
    return [width,height];
  };
  assert.deepEqual(await mapSize(),[240,150]);
  await open('map-toggle');
  await control('map-panel').waitFor({state:'hidden'});
  await expectGeometry(baseline);

  await page.locator('#drawing-tools [data-tool="tool:1"]').click();
  await control('ink-options').waitFor({state:'hidden'});
  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await control('ink-options').waitFor();
  await expectCentered('brush-tools');
  await expectGeometry(baseline);

  await open('parameters-toggle');
  await control('ink-size').waitFor();
  await expectRightProperties();
  await expectGeometry(baseline);
  const brush = await page.evaluate(() => sdk.readBrushConfig());
  const exactWidth = control('properties').getByRole('spinbutton', {name:'笔宽数值'});
  await exactWidth.fill('23');
  await exactWidth.press('Tab');
  await waitFor(() => sdk.readBrushConfig().size === 23);
  assert.equal(await control('ink-size').inputValue(), '23');
  await control('ink-easing').selectOption('4');
  await waitFor(() => sdk.readBrushConfig().easing === 4);
  await control('ink-pressure-model').selectOption(brush.pressureModel === 1 ? '2' : '1');
  await waitFor(previous => sdk.readBrushConfig().pressureModel !== previous, brush.pressureModel);
  await control('ink-start-cap').setChecked(!brush.startCap);
  await waitFor(previous => sdk.readBrushConfig().startCap !== previous, brush.startCap);
  await control('ink-pressure').selectOption('2');
  await control('ink-pressure-model').waitFor({state:'hidden'});
  await control('ink-pressure').selectOption('1');
  await control('ink-pressure-model').waitFor();
  await open('board-toggle');
  await control('background-open').waitFor();
  assert((await control('board-tools').boundingBox()).x < 30);
  assert.equal(await control('anchor-video').isVisible(),false);
  assert.equal(await control('object-paste').isVisible(),false);
  assert.equal(await control('fit').evaluate(fit =>
    fit.parentElement.contains(document.getElementById('anchor-zoom-out')) &&
    fit.parentElement.contains(document.getElementById('anchor-zoom-in'))),true);
  assert.equal(await control('properties').isVisible(),true, 'board menu and properties can coexist');
  await expectGeometry(baseline);
  await open('background-open');
  await control('background-panel').waitFor();
  assert.deepEqual(await control('background-mode').locator('option').evaluateAll(options => options.map(option => option.value)),
    ['plain', 'dots', 'grid', 'parchment', 'notebook']);
  await expectGeometry(baseline);
  await open('background-cancel');
  await control('background-open').waitFor();
  await expectGeometry(baseline);
  await open('properties-close');
  await drag(620,225,0,315);
  await control('background-open').waitFor({state:'hidden'});
  await waitFor(() => sdk.readState().objects === 1);
  await open('map-toggle');
  await control('map-preview').waitFor();
  await waitFor(() => {
    const image = document.getElementById('map-image');
    return image.naturalWidth === 240 && image.naturalHeight === 150;
  });
  assert.deepEqual(await mapSize(),[240,150],'a portrait drawing keeps the landscape map');
  await open('undo');
  await waitFor(() => sdk.readState().objects === 0 && document.getElementById('map-message').textContent === '画板为空');
  assert.deepEqual(await mapSize(),[240,150]);
  assert.equal(await control('undo').isDisabled(),true);
  await open('redo');
  await waitFor(() => sdk.readState().objects === 1 && !document.getElementById('map-preview').hidden);
  assert.equal(await control('redo').isDisabled(),true);
  assert.deepEqual(await mapSize(),[240,150]);
  const boardWithInk = await geometry();
  await open('map-preview');
  assert.notDeepEqual((await geometry()).camera,boardWithInk.camera);
  await open('map-toggle');
  await page.evaluate(async camera => {
    const current = sdk.readState().camera;
    await sdk.panBy(current.x - camera.x, current.y - camera.y);
  }, boardWithInk.camera);
  await expectGeometry(boardWithInk);

  await open('insert-toggle');
  await expectCentered('insert-tools');
  const unusedInsertWidth = await control('insert-tools').evaluate(panel =>
    panel.getBoundingClientRect().right - Math.max(...Array.from(panel.querySelectorAll('button'), button =>
      button.getBoundingClientRect().right)));
  assert(unusedInsertWidth < 28,'Insert fits its rows of actions');
  assert.equal(await control('anchor-video').isVisible(),true);
  assert.equal(await control('anchor-video-mode').isDisabled(),true);
  await open('anchor-comment');
  await control('comment-placement').waitFor();
  assert.equal(await page.locator('.anchor-note').count(),0);
  await page.keyboard.press('Escape');
  await control('comment-placement').waitFor({state:'hidden'});
  await open('insert-toggle');
  await open('anchor-comment');
  await page.mouse.click(735,590);
  const note = page.locator('.anchor-note');
  await note.waitFor();
  const placed = await note.boundingBox();
  assert(Math.abs(placed.x + placed.width/2 - 735) < 2 && Math.abs(placed.y + placed.height/2 - 590) < 2);
  await drag(placed.x + placed.width - 6,placed.y + 7,52,-31);
  const moved = await note.boundingBox();
  assert(Math.abs(moved.x - placed.x - 52) < 2 && Math.abs(moved.y - placed.y + 31) < 2);
  await expectGeometry(boardWithInk);
  await open('page-toggle');
  await open('page-tab-comments');
  await control('page-list').getByRole('button',{name:'评论标记'}).waitFor();
  await open('page-toggle');
  await open('insert-toggle');
  await open('anchor-comment');
  await note.waitFor({state:'hidden'});
  await open('anchor-video');
  const video = page.locator('.anchor-video');
  const iframe = video.locator('iframe');
  await control('video-toolbar').waitFor();
  assert.equal(await iframe.evaluate(frame => frame.inert),true);
  const original = await video.boundingBox();
  await drag(original.x + 75,original.y + original.height - 45,66,34);
  const translated = await video.boundingBox();
  assert(Math.abs(translated.x - original.x - 66) < 2 && Math.abs(translated.y - original.y - 34) < 2);
  await open('video-url-open');
  await expectCentered('video-link-panel');
  const src = await iframe.getAttribute('src');
  await control('video-url').fill('https://youtube.com.example.test/watch?v=dQw4w9WgXcQ');
  await open('video-url-apply');
  assert.equal(await iframe.getAttribute('src'),src);
  assert.equal(await control('video-link-panel').isVisible(),true);
  await control('video-url').fill('https://youtu.be/dQw4w9WgXcQ');
  await open('video-url-apply');
  await control('video-link-panel').waitFor({state:'hidden'});
  assert.equal(await iframe.getAttribute('src'),'https://www.youtube.com/embed/dQw4w9WgXcQ');
  assert.deepEqual(await video.boundingBox(),translated);
  const corner = await video.locator('.anchor-resize').boundingBox();
  await drag(corner.x + corner.width/2,corner.y + corner.height/2,44,25);
  const enlarged = await video.boundingBox();
  assert(enlarged.width > translated.width + 30 && Math.abs(enlarged.width/enlarged.height - 16/9) < .01);
  await open('video-shrink');
  assert((await video.boundingBox()).width < enlarged.width);
  await open('video-player-mode');
  const embed = page.frameLocator('.anchor-video iframe');
  await embed.getByRole('button',{name:'Play',exact:true}).click();
  await embed.getByRole('button',{name:'Playing',exact:true}).waitFor();
  await open('insert-toggle');
  await open('anchor-video-mode');
  assert.equal(await iframe.evaluate(frame => frame.inert),true);
  assert.equal(await video.evaluate(element => {
    const {x,y,width,height}=element.getBoundingClientRect();
    return document.elementFromPoint(x+width/2,y+height/2)===sdk.canvas;
  }),true);
  await open('anchor-video');
  await video.waitFor({state:'hidden'});
  await expectGeometry(boardWithInk);
  await open('insert-toggle');
  await control('table-open').waitFor();
  await open('table-open');
  await control('table-open').waitFor({state:'hidden'});
  await page.mouse.click(290,350);
  await waitFor(() => sdk.readSelection().kind === 11);
  await page.keyboard.press('Control+Enter');
  await waitFor(() => sdk.text.read().phase === 0);
  const actions = page.getByRole('toolbar',{name:'选中对象操作'});
  await actions.waitFor();
  assert.equal(await actions.getByRole('button',{name:'删除',exact:true}).isVisible(),true);
  const footprint = await actions.boundingBox();
  const footer = await control('board-chrome').boundingBox();
  assert(footprint.y + footprint.height <= footer.y && footer.y - footprint.y < 70);
  assert.equal(await actions.getByRole('button',{name:'粘贴',exact:true}).isVisible(),true);
  const table = await geometry();
  await open('parameters-toggle');
  await control('table-row-height').waitFor();
  await expectRightProperties();
  await expectGeometry(table);
  assert.deepEqual(await actions.boundingBox(),footprint);
  await page.keyboard.press('Escape');
  await control('table-row-height').waitFor({state:'hidden'});
  assert.equal(await control('table-add-row').isVisible(),true);
  await page.evaluate(() => Object.defineProperty(navigator,'clipboard',{value:undefined}));
  await open('object-copy');
  await open('object-paste');
  await waitFor(() => sdk.readState().objects === 3);
  await open('object-delete');
  await waitFor(() => sdk.readState().objects === 2);

  const section = await page.evaluate(async () => {
    await sdk.createSection({boundary:[700,350,920,510],title:'设计稿'});
    return sdk.readBoardOverview().sections[0]?.objectId;
  });
  assert(section);
  await open('page-toggle');
  await open('page-tab-sections');
  await control('page-list').getByRole('button',{name:'设计稿'}).waitFor();
  const beforeJump = await geometry();
  await control('page-list').getByRole('button',{name:'设计稿'}).click();
  assert.notDeepEqual((await geometry()).camera,beforeJump.camera);
  await open('undo');
  await open('page-toggle');
  await waitFor(() => document.getElementById('page-list').textContent === '暂无分区');
  await open('redo');
  await open('page-toggle');
  await control('page-list').getByRole('button',{name:'设计稿'}).waitFor();

  await page.setViewportSize({width:370,height:700});
  await load();
  const narrow = await geometry();
  await open('board-toggle');
  await control('export-open').waitFor();
  await expectGeometry(narrow);
  const panel = await control('board-tools').boundingBox();
  await expectCentered('drawing-tools');
  await expectCentered('brush-tools');
  assert(panel.x >= 0 && panel.x+panel.width <= 370 && panel.y+panel.height <= 700);
  const toolbar = await control('drawing-tools').boundingBox();
  assert(panel.y >= toolbar.y + toolbar.height, 'Settings stay below the primary tools on narrow screens');
  await open('background-open');
  await control('background-panel').waitFor();
  await expectGeometry(narrow);
  await open('background-cancel');
  await open('shape-tool');
  await drag(55,270,110,85);
  await waitFor(() => sdk.readSelection().kind === 1);
  const narrowShape = await geometry();
  await open('shape-stroke-toggle');
  await waitFor(() => {
    const quick = document.getElementById('shape-stroke-panel').getBoundingClientRect();
    const panel = document.getElementById('properties').getBoundingClientRect();
    return quick.height > 0 && panel.height > 0 && quick.bottom <= panel.top;
  });
  await expectGeometry(narrowShape);
  assert.deepEqual(errors,[]);
  console.log('Board chrome on desktop and narrow screens, layout without canvas resize, live map, section and comment lists, and existing editing panels passed.');
} finally {
  await browser.close();
}

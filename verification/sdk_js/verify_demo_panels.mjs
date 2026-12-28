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
  const errors = [], failedRequests = [];
  page.on('pageerror', error => errors.push(error.message));
  page.on('requestfailed', request => failedRequests.push(`${new URL(request.url()).pathname}: ${request.failure()?.errorText}`));
  const initialization = 'sdk = await openDemoRuntime(';
  const source = await (await page.request.get(url)).text();
  assert(source.includes(initialization), 'missing Demo runtime initialization');
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const html = source.replace(initialization, 'sdk = window.sdk = await openDemoRuntime(');
    await route.fulfill({contentType:'text/html; charset=utf-8', body:html});
  });
  // Keep the iframe cross-origin and its controls deterministic for the drag/interaction test.
  await page.route('https://www.youtube.com/embed/**', route => route.fulfill({
    contentType:'text/html', body:'<button onclick="this.textContent=\'Playing\'">Play</button>',
  }));
  const control = id => page.locator('#'+id);
  const open = id => control(id).click();
  async function openAppearance(page) {
    if (!await control('settings-open').isVisible()) await open('board-toggle');
    await page.locator('#settings-open').click();
    await page.locator('#settings-nav').getByRole('button',{name:'外观'}).click();
  }
  async function toggleTheme(page) {
    await openAppearance(page);
    await page.locator('#settings-theme').click();
    await page.locator('#settings-close').click();
  }
  const waitFor = (test, arg) => page.waitForFunction(test,arg,{timeout:7000});
  const load = async () => {
    await page.goto(url);
    try {
      await page.locator('#tools[aria-busy="false"]').waitFor({timeout:30000});
    } catch (cause) {
      const message = await control('status').textContent({timeout:1000}).catch(() => '');
      throw new Error(`Demo did not initialize. ${[message,...errors,...failedRequests].join('\n')}`, {cause});
    }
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
    const tools = await control('drawing-tools').boundingBox();
    const center = id==='brush-tools' ? tools.x+tools.width/2 : page.viewportSize().width/2;
    assert(panel && Math.abs(panel.x + panel.width / 2 - center) < 2, id);
  };
  const expectRightProperties = async () => {
    const rect = await control('properties').boundingBox();
    assert(rect && Math.abs(rect.x + rect.width - (page.viewportSize().width - 20)) < 2);
  };
  const drag = async (x,y,dx,dy) => {
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(x+dx,y+dy,{steps:5});
    await page.mouse.up();
  };
  await load();
  await open('parameters-toggle');
  await open('debug-tab-canvas');
  const navigation = control('navigation-settings');
  const field = name => navigation.locator('[name="'+name+'"]');
  await field('extent').selectOption('width');
  await field('pan').selectOption('y');
  await navigation.locator('[type=submit]').click();
  await waitFor(() => document.querySelector('#navigation-settings output').textContent.includes('1920 × ∞'));
  await page.evaluate(() => sdk.panBy(45,60));
  assert.deepEqual(await page.evaluate(() => sdk.readState().camera),{x:0,y:-60,scale:1});
  await field('width').fill('-1');
  await navigation.locator('[type=submit]').click();
  await navigation.locator('[role=alert]').waitFor();
  await field('restore').click();
  await waitFor(() => document.querySelector('#navigation-settings output').textContent.includes('无限'));
  await page.evaluate(() => sdk.panBy(45,-60));
  assert.deepEqual(await page.evaluate(() => sdk.readState().camera),{x:-45,y:0,scale:1});
  await load();
  async function showPens() {
    if (!await control('brush-tools').isVisible()) await page.locator('#drawing-tools [data-tool="tool:0"]').click();
    await control('brush-tools').waitFor();
  }
  assert.equal(await control('brush-tools').isVisible(),false);
  const baseline = await geometry();
  const primary = await page.locator('#drawing-tools button:visible').evaluateAll(buttons => buttons.map(button => ({
    name: button.getAttribute('aria-label'), icon: Boolean(button.querySelector('svg')),
  })));
  assert.deepEqual(primary.map(({name}) => name), ['平移','点选','画笔','文字','便签','图形','表格','分区','插入','评论']);
  assert(primary.every(({icon}) => icon), 'primary tools use labelled icons');
  for (const [id,size] of [['shape-tool',19],['table-open',18]]) {
    const icon = await control(id).locator('svg:visible').boundingBox();
    assert.deepEqual([icon.width,icon.height],[size,size],id+' icon size');
  }
  for (const id of ['background-open','properties','shape-toolbar','page-panel','map-panel']) {
    assert.equal(await control(id).isVisible(),false,`${id} stays behind its entry on startup`);
  }
  await expectCentered('tool-cluster');
  await showPens();
  await expectCentered('brush-tools');
  const brushDock = await control('brush-tools').boundingBox();
  const mainDock = await control('drawing-tools').boundingBox();
  assert(mainDock.y > 750 && brushDock.y + brushDock.height < mainDock.y);
  assert.equal(brushDock.height,56,'landscape pen tray matches the design height');
  const nibs = control('ink-options').locator('.brush-option');
  const nibLayout = await nibs.evaluateAll(buttons => buttons.map(button => {
    const icon = button.querySelector('svg');
    const [tip,outline] = icon.querySelectorAll('path');
    const {width,height} = button.getBoundingClientRect();
    const marker = getComputedStyle(button,'::after');
    return {name:button.getAttribute('aria-label'), width,height, tip:tip?.getAttribute('d'),
      outline:(outline ?? tip)?.getAttribute('d'), iconTop:Math.round(icon.getBoundingClientRect().top-button.getBoundingClientRect().top),
      background:getComputedStyle(button).backgroundColor, marker:marker.width};
  }));
  assert.deepEqual(nibLayout.map(({name}) => name),['Pen','Marker','钢笔','铅笔','粉笔','蜡笔','水彩笔','激光笔','切换橡皮擦']);
  assert(nibLayout.every(({width,height,outline}) => width === 44 && height === 44 && outline));
  assert.match(nibLayout[0].tip,/^M10\.35 7l0-2\.65/,'the round pen uses the original pen.dev path');
  assert.equal(new Set(nibLayout.map(({outline}) => outline)).size,9);
  assert(nibLayout.every(({iconTop}) => iconTop === 10),'selection keeps nibs at the same height');
  assert.equal(nibLayout[0].background,'rgba(0, 0, 0, 0)');
  assert.equal(nibLayout[0].marker,'14px');
  assert(brushDock.width <= 459,'the floating tray fits all pens');
  assert.equal((await control('brush-settings-toggle').locator('.shared-ink').boundingBox()).width,17);
  assert((await control('identity').boundingBox()).x < 30);
  assert((await control('navigation-tools').boundingBox()).y > 750);
  const [home, name, menu, parameters, pages, share] = await Promise.all(
    ['board-home','board-name','board-toggle','parameters-toggle','page-toggle','board-share'].map(id => control(id).boundingBox()));
  assert(home && home.x < name.x && name.x < menu.x);
  assert(parameters.x < share.x && pages.y > 750);
  assert.equal(await control('page-position').textContent(), '1 / 1');
  assert(await control('page-previous').isDisabled() && await control('page-next').isDisabled());
  await open('board-home');
  await control('switch-board-panel').waitFor();
  await open('switch-board-cancel');

  await open('insert-toggle');
  await control('image-import').waitFor();
  assert(await control('pdf-import').isDisabled());
  assert.equal(await control('table-open').isVisible(),true);
  await open('anchor-comment');
  await control('comment-placement').waitFor();
  assert.equal(await control('insert-tools').isVisible(),false);
  await control('table-open').waitFor();
  assert.equal(await control('image-import').isVisible(),false);
  await page.keyboard.press('Escape');

  await open('map-toggle');
  await control('map-panel').waitFor();
  await open('zoom-level');
  assert.equal(await control('map-panel').isVisible(),false);
  await control('zoom-preset-panel').getByRole('button',{name:'67%',exact:true}).click();
  await waitFor(() => Math.abs(sdk.readState().camera.scale - .67) < .000001);
  await control('map-panel').waitFor();
  assert.equal(await control('undo').isDisabled(),true);
  assert.equal(await page.evaluate(() => document.activeElement.id), 'zoom-level');
  await open('zoom-level');
  await control('zoom-preset-panel').getByRole('button',{name:'100%',exact:true}).click();
  await open('map-toggle');
  const restored = await geometry();
  assert(Math.abs(restored.camera.x - baseline.camera.x) < .001 && Math.abs(restored.camera.y - baseline.camera.y) < .001,
    'presets preserve the world point at the viewport center');
  await load();
  await expectGeometry(baseline);
  const background = await page.evaluate(() => sdk.readBackground());
  await toggleTheme(page);
  await waitFor(() => document.documentElement.dataset.appearance === 'dark');
  assert.equal(await control('drawing-tools-shell').evaluate(node => getComputedStyle(node).backgroundColor), 'rgb(24, 25, 29)');
  assert.deepEqual(await page.evaluate(() => sdk.readBackground()), background, 'interface theme keeps the board background');
  await expectGeometry(baseline);
  await toggleTheme(page);
  await waitFor(() => document.documentElement.dataset.appearance === 'light');

  // Exercise the actual palette. A direct SDK patch with [0,0,0,1] would
  // miss a swatch labelled black that actually writes blue-gray.
  await open('shape-tool');
  await control('shape-options').getByRole('button',{name:'矩形',exact:true}).click();
  await drag(365,310,250,146);
  await control('shape-fill-toggle').waitFor();
  const fillSwatch = label => control('shape-fill-panel').getByRole('button',{name:label,exact:true});
  const chooseFill = async label => {
    await open('shape-fill-toggle');
    await fillSwatch(label).click();
    await waitFor(label => document.querySelector(`#shape-fill-panel button[aria-label="${label}"]`)?.getAttribute('aria-pressed')==='true',label);
    await page.keyboard.press('Escape');
  };
  const checkRectangle = async (mode,visible) => {
    await waitFor(({mode,visible}) => {
      const src = sdk.canvas;
      const ctx = document.createElement('canvas').getContext('2d');
      ctx.drawImage(src,400,345,1,1,0,0,1,1);
      const [r,g,b,a] = ctx.getImageData(0,0,1,1).data;
      const chip = document.querySelector('#shape-fill-toggle .fill-chip');
      return sdk.readBoardColorMode()===mode && a===255 && r===visible && g===r && b===r &&
        getComputedStyle(chip).backgroundColor===`rgb(${r}, ${g}, ${b})`;
    },{mode,visible});
    await open('shape-fill-toggle');
    assert.equal(await fillSwatch(visible ? '白' : '黑').getAttribute('aria-pressed'),'true');
    await page.keyboard.press('Escape');
  };
  const switchBoard = async (mode,visible) => {
    const snapshot = () => page.evaluate(() => {
      const {generation,selected,canUndo,canRedo,camera} = sdk.readState();
      return {generation,selected,canUndo,canRedo,camera,values:sdk.appearance.read().values};
    });
    const before = await snapshot();
    await toggleTheme(page);
    await checkRectangle(mode,visible);
    assert.deepEqual(await snapshot(),before);
  };
  await chooseFill('黑');
  assert.deepEqual(await page.evaluate(() => sdk.appearance.read().values.fill),[0,0,0,1]);
  await checkRectangle('light',0);
  await switchBoard('dark',255);
  await chooseFill('黑');
  await checkRectangle('dark',0);
  await switchBoard('light',255);
  await chooseFill('黑');
  await chooseFill('白');
  await switchBoard('dark',0);
  await chooseFill('白');
  await switchBoard('light',0);
  await toggleTheme(page);
  await waitFor(() => sdk.readBoardColorMode()==='dark' && document.getElementById('ink-color').value==='#2458f5');
  await chooseFill('红');
  const colorBytes = rgba => rgba.map(c => Math.round(c*255));
  assert.deepEqual(colorBytes(await page.evaluate(() => sdk.appearance.read().values.fill)),[206,31,31,255]);
  await waitFor(() => {
    const ctx = document.createElement('canvas').getContext('2d');
    ctx.drawImage(sdk.canvas,400,345,1,1,0,0,1,1);
    return ctx.getImageData(0,0,1,1).data.join(',')==='224,49,49,255' &&
      getComputedStyle(document.querySelector('#shape-fill-toggle .fill-chip')).backgroundColor==='rgb(224, 49, 49)';
  });
  await open('board-toggle');
  await open('background-open');
  await control('background-mode').selectOption('grid');
  await control('background-color').fill('#474747');
  await control('background-pattern-color').fill('#1f2937');
  assert.equal(await control('background-preview').evaluate(el => el.style.backgroundColor),'rgb(71, 71, 71)');
  await open('background-apply');
  await waitFor(() => sdk.readBackground().mode==='grid');
  const authored = await page.evaluate(() => sdk.readBackground());
  assert.deepEqual(colorBytes(authored.color),[184,184,184,255]);
  assert.deepEqual(colorBytes(authored.patternColor).slice(0,3),[200,210,224]);
  await toggleTheme(page);
  await waitFor(() => sdk.readBoardColorMode()==='light' && document.getElementById('background-color').value==='#b8b8b8');
  assert.equal(await control('background-pattern-color').inputValue(),'#c8d2e0');
  assert.deepEqual(await page.evaluate(() => sdk.readBackground()),authored);
  await load();
  await expectGeometry(baseline);

  const readPaintState = () => page.evaluate(() => {
    const {generation, canUndo, canRedo} = sdk.readState();
    return {generation, canUndo, canRedo, brush: sdk.readBrushConfig()};
  });
  const previewBaseline = await readPaintState();
  await open('parameters-toggle');
  assert.equal(await control('ink-preview-canonical').getAttribute('aria-pressed'), 'true');
  assert.equal(await control('ink-preview-color').isVisible(), false);
  assert.equal(await control('ink-preview-hold').inputValue(), '0');
  await control('ink-preview-hold-slider').press('End');
  await waitFor(() => sdk.diagnostics.readInkPreviewHoldMs() === 1000);
  assert.equal(await control('ink-preview-hold').inputValue(), '1000');
  await control('ink-preview-hold').fill('125');
  await control('ink-preview-hold').press('Tab');
  await waitFor(() => sdk.diagnostics.readInkPreviewHoldMs() === 125);
  assert.equal(await control('ink-preview-hold-slider').inputValue(), '125');
  await open('ink-preview-fixed');
  await control('ink-preview-color').fill('#13a262');
  await control('ink-preview-opacity').press('End');
  await waitFor(() => sdk.diagnostics.readInkPreviewColor()?.[3] === 1);
  const fixedPaint = await page.evaluate(() => sdk.diagnostics.readInkPreviewColor());
  assert.deepEqual(fixedPaint.map(value => Math.round(value * 255)), [19, 162, 98, 255]);
  await open('ink-preview-canonical');
  await waitFor(() => sdk.diagnostics.readInkPreviewColor() === null);
  assert.equal(await control('ink-preview-hold').inputValue(), '125');
  await control('ink-preview-hold').fill('0');
  await control('ink-preview-hold').press('Tab');
  await waitFor(() => sdk.diagnostics.readInkPreviewHoldMs() === 0);
  assert.equal(await control('ink-preview-opacity').isVisible(), false);
  await open('ink-preview-fixed');
  assert.equal(await control('ink-preview-color').inputValue(), '#13a262');
  assert.equal(await control('ink-preview-opacity').inputValue(), '100');
  await open('ink-preview-canonical');
  await open('properties-close');
  assert.deepEqual(await readPaintState(), previewBaseline);
  await expectGeometry(baseline);

  const brushPanel = control('brush-settings-panel');
  const roundButton = page.locator('[data-brush="round-handdrawn"]');
  assert.equal(await roundButton.getAttribute('aria-pressed'), 'true');
  await showPens();
  await roundButton.click();
  const readRoundDefaults = () => page.evaluate(() => {
    const {family, pressureSource, size, opacity, thinning, streamline, smoothing, startTaper, endTaper,
      easing, pressureModel, startCap, endCap, color} = sdk.readBrushConfig();
    return {family, pressureSource, size, opacity, thinning, streamline, smoothing, startTaper, endTaper,
      easing, pressureModel, startCap, endCap, color: color.map(value => Math.round(value * 255))};
  });
  const roundDefaults = {
    family: 1, pressureSource: 1, size: 4, opacity: 1, thinning: 0, streamline: 0, smoothing: .5,
    startTaper: 0, endTaper: 0, easing: 1, pressureModel: 2, startCap: true, endCap: true, color: [10,62,219,255],
  };
  assert(await page.evaluate(() => sdk.brushPresets().some(preset =>
    preset.profileId === 'round-handdrawn' && preset.revision === 7)), 'SDK must expose the new round pen preset');
  assert.deepEqual(await readRoundDefaults(), roundDefaults);
  const widthChoices = brushPanel.locator('.brush-width-choices button:visible');
  assert.deepEqual(await widthChoices.evaluateAll(buttons => buttons.map(b => b.getAttribute('aria-label'))), ['4','8','12','16','20']);
  assert.equal(await widthChoices.nth(0).getAttribute('aria-pressed'), 'true');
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
  await showPens();
  await roundButton.click();
  await page.keyboard.press('Escape');
  await open('parameters-toggle');
  await control('ink-round-mode').waitFor();
  assert.equal(await brushPanel.isVisible(),false);
  await setBrushNumber('颜色 Alpha', .375);
  await waitFor(() => sdk.readBrushConfig().color[3] === .375 && sdk.readBrushConfig().opacity === 1);
  await setBrushNumber('笔宽', .75);
  await waitFor(() => sdk.readBrushConfig().size === .75);
  await setBrushNumber('笔宽', 0);
  assert.equal(await brushNumber('笔宽').inputValue(), '0.75');
  await control('ink-round-mode-1').click();
  await waitFor(() => sdk.readBrushConfig().roundMode === 1);
  assert.equal(await control('ink-thinning').isVisible(),false);
  assert.equal(await control('ink-pressure').isVisible(),false);
  assert.deepEqual(await page.evaluate(() => {
    const {size,color} = sdk.readBrushConfig();
    return [size,color[3]];
  }), [.75,.375]);
  await control('ink-round-mode-2').click();
  await waitFor(() => sdk.readBrushConfig().roundMode === 2);
  await control('ink-thinning').waitFor();
  await open('properties-close');
  const highlighterPreset = await page.evaluate(() => sdk.brushPresets().find(preset =>
    preset.profileId === 'highlighter-compact-v1'));
  assert.deepEqual(highlighterPreset, {profileId:'highlighter-compact-v1', revision:1});
  const highlighter = page.getByRole('button', {name:'Marker',exact:true});
  await showPens();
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
  await showPens();
  await highlighter.click();
  assert.deepEqual(await widthChoices.evaluateAll(buttons => buttons.map(b => b.getAttribute('aria-label'))), ['12','18','24','32','40']);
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
  await showPens();
  await steel.click();
  await waitFor(() => document.querySelector('[data-brush="fountain-pen-v1"]')?.getAttribute('aria-pressed') === 'true');
  assert.equal(await roundButton.getAttribute('aria-pressed'), 'false');
  const fountain = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(fountain.size, 4);
  assert.equal(fountain.thinning, .86);
  assert.equal(fountain.smoothing, .28);
  assert.deepEqual(fountain.color, [0, 0, 0, 1]);
  await showPens();
  await steel.click();
  const fountainWidths = widthChoices;
  assert.deepEqual(await fountainWidths.evaluateAll(buttons => buttons.map(b => b.getAttribute('aria-label'))), ['2','4','8','12','16']);
  assert.equal(await fountainWidths.nth(1).getAttribute('aria-pressed'), 'true');
  assert.equal(await control('brush-settings-width').isVisible(), false);
  for (const width of [2,4,8,12,16]) {
    const choice = brushPanel.getByRole('button',{name:String(width),exact:true});
    await choice.click();
    await waitFor(value => sdk.readBrushConfig().size === value, width);
    assert.equal(await choice.getAttribute('aria-pressed'), 'true');
  }
  await page.keyboard.press('Escape');
  const pencilButton = page.getByRole('button', {name:'铅笔',exact:true});
  await showPens();
  await pencilButton.click();
  await waitFor(() => sdk.readBrushConfig().version === 3);
  const pencil = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(pencil.size, 12);
  assert.equal(pencil.thinning, 1);
  assert.equal(pencil.minWidthRatio, .1);
  assert.equal(pencil.maxWidthRatio, 1);
  assert.equal(pencil.pressureModel, 1);
  assert.deepEqual(pencil.color.map(value => Math.round(value * 255)), [16,26,49,255]);
  const expectBrushWidths = async (button, labels, selected) => {
    await button.click();
    assert.deepEqual(await widthChoices.evaluateAll(buttons => buttons.map(b => b.getAttribute('aria-label'))), labels);
    assert.equal(await brushPanel.getByRole('button',{name:selected,exact:true}).getAttribute('aria-pressed'),'true');
    await page.keyboard.press('Escape');
  };
  await expectBrushWidths(pencilButton, ['12','16','20','24','28'], '12');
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
  for (const [brush, family, color, size, field, value, label] of [
    ['粉笔', 3, [47,158,68,255], 12, 'density', .72, '粉笔覆盖率'],
    ['蜡笔', 4, [224,49,49,255], 18, 'deposition', .75, '蜡笔沉积'],
    ['水彩笔', 5, [115,185,239,255], 40, 'wetEdge', .4, '水彩湿边'],
  ]) {
    const brushButton = page.getByRole('button', {name:brush,exact:true});
    await showPens();
    await brushButton.click();
    await waitFor(family => sdk.readBrushConfig().family === family, family);
    const config = await page.evaluate(() => sdk.readBrushConfig());
    assert.deepEqual(config.color.map(channel => Math.round(channel * 255)), color);
    assert.equal(config.size, size, brush);
    assert.equal(config[field], value, brush);
    if (family === 4) await expectBrushWidths(brushButton, ['12','18','24','32','40'], '18');
    else await expectBrushWidths(brushButton, [.5,.75,1,1.25,1.5].map(ratio=>String(size*ratio)), String(size));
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
  const laserButton = page.getByRole('button', {name:'激光笔',exact:true});
  await showPens();
  await laserButton.click();
  await waitFor(() => sdk.readBrushConfig().family === 6);
  const laser = await page.evaluate(() => sdk.readBrushConfig());
  assert.equal(laser.size, 16);
  assert.equal(laser.opacity, .75);
  assert.equal(laser.laserTailLength, 4000);
  assert.equal(laser.laserFadeMs, 4000);
  assert.deepEqual(laser.color.map(channel => Math.round(channel * 255)), [255, 27, 12, 255]);
  await expectBrushWidths(laserButton, ['8','12','16','20','24'], '16');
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
  await showPens();
  await roundButton.click();
  await waitFor(() => sdk.readBrushConfig().family === 1);
  assert.deepEqual(await readRoundDefaults(), {...roundDefaults, size:.75, color:[10,62,219,96]});
  await open('brush-settings-toggle');
  assert.equal(await widthChoices.count(),0);
  await control('shared-colors').getByRole('button',{name:'湖青',exact:true}).click();
  const readNibColor = button => button.locator('.nib-ink').evaluate(ink => getComputedStyle(ink).fill);
  await waitFor(() => getComputedStyle(document.querySelector('[data-brush="round-handdrawn"] .nib-ink'))
    .fill === 'rgb(113, 185, 181)');
  assert.equal(await readNibColor(highlighter),'rgb(255, 235, 59)');
  await showPens();
  await highlighter.click();
  await waitFor(() => sdk.readBrushConfig().family === 2);
  assert.deepEqual(await page.evaluate(() => {
    const {color,size,opacity} = sdk.readBrushConfig();
    return [color.map(value => Math.round(value*255)),size,Number(opacity.toFixed(4))];
  }), [[255,235,59,255],32,.45]);
  await showPens();
  await roundButton.click();
  await waitFor(() => sdk.readBrushConfig().family === 1);
  assert.equal(await page.evaluate(() => sdk.readBrushConfig().size),.75);
  await page.evaluate(async () => {
    const marker = document.querySelector('[data-brush="highlighter-compact-v1"]');
    const pen = document.querySelector('[data-brush="round-handdrawn"]');
    await Promise.all([marker.onclick(), pen.onclick()]);
  });
  const afterRapidSwitch = await readRoundDefaults();
  assert.equal(afterRapidSwitch.family, 1);
  assert.equal(afterRapidSwitch.size, .75, 'rapid switching keeps the width attached to its brush');
  assert.deepEqual(afterRapidSwitch.color,[113,185,181,96]);
  await page.keyboard.press('Escape');
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 4));
  const historicalRound = await readRoundDefaults();
  assert.equal(historicalRound.thinning, .99);
  assert.equal(historicalRound.streamline, .13);
  assert.equal(historicalRound.smoothing, .61);
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 5));
  assert.deepEqual(await readRoundDefaults(), {...roundDefaults, size:16, thinning:.5, color:[16,26,49,255]});
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 6));
  assert.deepEqual(await readRoundDefaults(), {...roundDefaults, size:16, thinning:.5});
  await page.evaluate(() => sdk.selectBrush('round-handdrawn', 7));
  assert.deepEqual(await readRoundDefaults(), roundDefaults);
  await showPens();
  await open('brush-eraser');
  await control('eraser-parameters').waitFor();
  await waitFor(() => sdk.readState().tool === 2);
  assert.equal(await control('brush-settings-toggle').isDisabled(),true);
  assert.equal(await control('brush-eraser').getAttribute('aria-pressed'),'true');
  assert.equal(await roundButton.getAttribute('aria-pressed'),'false');
  assert.equal(await page.evaluate(() => sdk.readState().eraserMode), 1);
  const eraserMenu = control('eraser-parameters');
  assert.deepEqual(await eraserMenu.locator('[data-eraser]').allTextContents(),['局部擦除','整个对象']);
  assert.equal(await eraserMenu.locator('.eraser-sizes').isVisible(),false);
  await eraserMenu.getByRole('button',{name:'局部擦除'}).click();
  await control('eraser-size-24').waitFor();
  assert.deepEqual(await eraserMenu.locator('.eraser-sizes button').allTextContents(),Array(5).fill(''));
  assert.equal(await control('clear-ink').isDisabled(), true);
  await control('eraser-size-72').click();
  await waitFor(() => sdk.readState().eraserDiameter === 72);
  await eraserMenu.getByRole('button',{name:'整个对象'}).click();
  await waitFor(() => sdk.readState().eraserMode === 1);
  await showPens();
  await roundButton.click();
  await waitFor(() => sdk.readState().tool === 0);
  assert.equal(await control('brush-settings-toggle').isEnabled(),true);
  assert.equal(parameters.y,share.y);
  assert.equal(await control('parameters-toggle').evaluate(button => button.parentElement.id),'parameters-entry');
  for (const [id,label] of [['board-toggle','菜单'],['parameters-toggle','参数'],['undo','撤销'],['redo','重做']]) {
    assert.equal(await control(id).getAttribute('aria-label'),label);
    assert.equal(await control(id).locator('svg:visible').count(),1);
  }
  assert.equal(await control('undo').isDisabled(),true);
  assert.equal(await control('redo').isDisabled(),true);
  assert.equal((await control('board-name').textContent()).trim(),'无名称');
  await open('board-name');
  await control('board-title-input').fill('  导航验证  ');
  await control('board-title-input').press('Enter');
  assert.equal((await control('board-name').textContent()).trim(),'导航验证');
  await open('page-toggle');
  assert.equal(await control('page-list').locator('[aria-current="page"]').innerText(),'第 1 页\n导航验证');
  const pagePanel = await control('page-panel').boundingBox();
  assert(pagePanel.y >= share.y + share.height && pagePanel.y + pagePanel.height < pages.y,
    'page drawer occupies the right edge above the page controls');
  await open('page-tab-sections');
  await waitFor(() => document.getElementById('page-list').textContent === '暂无分区');
  await open('page-toggle');
  await control('page-panel').waitFor({state:'hidden'});
  await open('map-toggle');
  assert.equal(await control('map-message').textContent(),'画板为空');
  const mapSize = async () => {
    const {width,height} = await control('map-frame').boundingBox();
    return [width,height];
  };
  assert.deepEqual(await mapSize(),[220,104]);
  await open('map-toggle');
  await control('map-panel').waitFor({state:'hidden'});
  await expectGeometry(baseline);

  await page.locator('#drawing-tools [data-tool="tool:1"]').click();
  await control('ink-options').waitFor({state:'hidden'});
  assert.equal(await roundButton.getAttribute('aria-pressed'),'true','selection preserves the tray’s remembered brush');
  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  assert.equal(await brushPanel.isVisible(), false, 'the pen tool activates ink without opening a width menu');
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
  await control('ink-pressure-2').click();
  await control('ink-pressure-model').waitFor({state:'hidden'});
  await control('ink-pressure-1').click();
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
    return image.naturalWidth === 220 && image.naturalHeight === 104;
  });
  assert.deepEqual(await mapSize(),[220,104],'a portrait drawing keeps the landscape map');
  await open('undo');
  await waitFor(() => sdk.readState().objects === 0 && document.getElementById('map-message').textContent === '画板为空');
  assert.deepEqual(await mapSize(),[220,104]);
  assert.equal(await control('undo').isDisabled(),true);
  await open('redo');
  await waitFor(() => sdk.readState().objects === 1 && !document.getElementById('map-preview').hidden);
  assert.equal(await control('redo').isDisabled(),true);
  assert.deepEqual(await mapSize(),[220,104]);
  const boardWithInk = await geometry();
  await open('map-preview');
  assert.notDeepEqual((await geometry()).camera,boardWithInk.camera);
  await open('map-toggle');
  await page.evaluate(async camera => {
    const current = sdk.readState().camera;
    await sdk.panBy(current.x - camera.x, current.y - camera.y);
  }, boardWithInk.camera);
  await expectGeometry(boardWithInk);

  assert.equal(await control('more-toggle').count(),0);
  assert.equal(await control('anchor-video').isVisible(),false);
  assert.equal(await control('anchor-comment').evaluate(n=>n.parentElement.id),'drawing-tools');
  await open('anchor-comment');
  await control('comment-placement').waitFor();
  assert.equal(await page.locator('.anchor-note').count(),0);
  assert.equal(await page.locator('#drawing-tools button[aria-pressed=true]').count(),1);
  assert.equal(await control('anchor-comment').getAttribute('aria-pressed'),'true');
  await open('anchor-comment');
  await control('comment-placement').waitFor({state:'hidden'});
  await open('anchor-comment');
  await page.keyboard.press('Escape');
  await control('comment-placement').waitFor({state:'hidden'});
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
  await open('anchor-comment');
  await note.waitFor({state:'hidden'});
  await open('parameters-toggle');
  await open('debug-tab-diagnostics');
  assert.equal(await control('diagnostic-page').locator('#anchor-video').isVisible(),true);
  await open('anchor-video');
  await control('properties').waitFor({state:'hidden'});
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
  await open('anchor-video-mode');
  assert.equal(await iframe.evaluate(frame => frame.inert),true);
  assert.equal(await video.evaluate(element => {
    const {x,y,width,height}=element.getBoundingClientRect();
    return document.elementFromPoint(x+width/2,y+height/2)===sdk.canvas;
  }),true);
  await open('parameters-toggle');
  await open('debug-tab-diagnostics');
  assert.equal(await control('diagnostic-page').locator('#anchor-video').isVisible(),true);
  await open('anchor-video');
  await control('properties').waitFor({state:'hidden'});
  await video.waitFor({state:'hidden'});
  await expectGeometry(boardWithInk);
  await open('table-open');
  await waitFor(()=>sdk.readState().creationMode && sdk.readState().shape===6);
  await page.mouse.click(290,350);
  await waitFor(() => sdk.readSelection().kind === 11);
  await page.keyboard.press('Control+Enter');
  await waitFor(() => sdk.text.read().phase === 0);
  await open('shape-fill-toggle');
  const tableFill = control('shape-fill-panel');
  await tableFill.getByRole('group',{name:'表格填充',exact:true}).getByRole('button',{name:'白',exact:true}).click();
  await waitFor(() => sdk.table.read().cells.every(cell => cell.fill.join(',') === '1,1,1,1'));
  await tableFill.getByRole('group',{name:'单元格底色',exact:true}).getByRole('button',{name:'红',exact:true}).click();
  await waitFor(() => sdk.table.read().cells.filter(cell => cell.fill[1] < .25).length === 1);
  await page.keyboard.press('Escape');
  assert.equal(await control('shape-fill-toggle').locator('.fill-chip').getAttribute('data-fill-kind'),'mixed');
  await open('shape-actions-toggle');
  const actions = page.getByRole('toolbar',{name:'选中对象操作'});
  await actions.waitFor();
  assert.equal(await actions.getByRole('button',{name:'Delete',exact:true}).isVisible(),true);
  assert.equal(await actions.evaluate(element => element.closest('#shape-toolbar')?.id),'shape-toolbar');
  assert.equal(await actions.getByRole('button',{name:'Paste',exact:true}).isVisible(),false);
  const commands = await actions.locator('button:visible').evaluateAll(buttons =>
    buttons.map(button => [button.id,Boolean(button.querySelector('svg')),button.getBoundingClientRect().y]));
  assert.deepEqual(commands.map(([id]) => id),[
    'object-copy','object-duplicate','object-cut','object-front','object-back','object-lock','object-wrap','object-delete',
  ]);
  assert(commands.every(([,icon,top],i) => icon && (!i || top>commands[i-1][2])),'each command has its own row');
  const commandIconSizes = await actions.locator('button:visible svg:visible').evaluateAll(icons =>
    icons.map(icon => [icon.getBoundingClientRect().width,icon.getBoundingClientRect().height]));
  assert.deepEqual(commandIconSizes,Array.from({length:8},() => [17,17]));
  const table = await geometry();
  await open('parameters-toggle');
  await control('table-row-height').waitFor();
  await expectRightProperties();
  await expectGeometry(table);
  await open('properties-close');
  await control('table-row-height').waitFor({state:'hidden'});
  assert.equal(await control('table-add-row').isVisible(),true);
  await page.evaluate(() => Object.defineProperty(navigator,'clipboard',{value:undefined}));
  if (!await actions.isVisible()) await open('shape-actions-toggle');
  await open('object-copy');
  await open('shape-actions-toggle');
  await open('object-paste');
  await waitFor(() => sdk.readState().objects === 3);
  if (!await actions.isVisible()) await open('shape-actions-toggle');
  await open('object-lock');
  await control('shape-unlock').waitFor();
  assert.deepEqual(await page.locator('#shape-toolbar-buttons button:visible').evaluateAll(buttons =>
    buttons.map(button => button.getAttribute('aria-label') || button.textContent)), ['解锁']);
  await open('shape-unlock');
  if (!await actions.isVisible()) await open('shape-actions-toggle');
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
  await open('page-tab-sections');
  await waitFor(() => document.getElementById('page-list').textContent === '暂无分区');
  await open('redo');
  await control('page-list').getByRole('button',{name:'设计稿'}).waitFor();

  await page.setViewportSize({width:1536,height:960});
  await load();
  await toggleTheme(page);
  await waitFor(() => document.documentElement.dataset.appearance === 'dark' && sdk.readState().camera.scale === 1);
  await open('shape-tool');
  await control('shape-options').getByRole('button',{name:'矩形',exact:true}).click();
  await drag(440,382,248,144);
  await waitFor(() => sdk.readSelection().kind === 1);
  await page.mouse.click(540,450);
  await waitFor(() => sdk.text.read().phase !== 0);
  await page.keyboard.insertText('对照 UI');
  await page.keyboard.press('Control+Enter');
  await waitFor(() => sdk.text.read().phase === 0 && sdk.text.read().hasText);
  await waitFor(() => sdk.appearance.read().writable);
  const shapeBar = control('shape-toolbar-buttons');
  await control('shape-actions-toggle').waitFor();
  await control('shape-stroke-toggle').waitFor();
  const shapeBarBounds = await shapeBar.boundingBox();
  assert.equal(shapeBarBounds.height,40);
  assert.equal(shapeBarBounds.width,265);
  assert.deepEqual(await shapeBar.locator('button:visible').evaluateAll(buttons => buttons.map(button => button.id)),
    ['shape-changeShape-toggle','shape-fill-toggle','shape-stroke-toggle','shape-more-toggle',
      'shape-textColor-toggle','shape-text-toggle','shape-alignment-toggle','shape-actions-toggle']);
  assert.deepEqual(await shapeBar.locator('button:visible svg:visible').evaluateAll(icons =>
    icons.map(icon => [icon.getBoundingClientRect().width,icon.getBoundingClientRect().height])),
    [[20,20],[21,21],[16,16],[20,20],[20,20],[20,20],[18,18]]);
  assert(await control('shape-changeShape-toggle').isDisabled());
  assert.match(await control('shape-actions-toggle').locator('svg:visible path').getAttribute('d'), /^M12 5v/);
  const commandSeparator = control('shape-actions-toggle').locator('xpath=preceding-sibling::*[1]');
  const separatorBounds = await commandSeparator.boundingBox();
  assert.equal(await commandSeparator.getAttribute('aria-hidden'),'true');
  assert.deepEqual([separatorBounds.width,separatorBounds.height],[1,16]);
  assert.equal((await control('shape-fill-toggle').locator('.fill-chip').boundingBox()).width,16);
  await page.evaluate(() => sdk.text.format({fontSize:23,alignment:1,bold:true}));
  const selectedStyle = () => page.evaluate(() => {
    const {generation,canUndo,canRedo,lastCommit:{ordinal}} = sdk.readState();
    return {generation,canUndo,canRedo,ordinal,appearance:sdk.appearance.read().values,text:sdk.text.read().format};
  });
  const expectShapeMenuSide = (name,side) => waitFor(({name,side}) => {
    const toolbar = document.getElementById('shape-toolbar');
    const bar = toolbar.getBoundingClientRect();
    const panel = document.getElementById(`shape-${name}-panel`).getBoundingClientRect();
    if (name==='actions') return panel.height>0 && panel.top>=0 && panel.bottom<=innerHeight &&
      (Math.abs(bar.top-panel.bottom-6)<.1 || Math.abs(panel.top-bar.bottom-6)<.1);
    return toolbar.dataset.placement === side && panel.height > 0 &&
      Math.abs((side === 'above' ? bar.top-panel.bottom : panel.top-bar.bottom)-6) < .1;
  },{name,side});
  const beforeMenu = await selectedStyle();
  for (const name of ['more','fill','stroke','textColor','text','alignment','actions']) {
    const trigger = control(`shape-${name}-toggle`);
    await trigger.click();
    await expectShapeMenuSide(name,'above');
    assert.equal(await trigger.getAttribute('aria-expanded'),'true');
    assert.deepEqual(await selectedStyle(),beforeMenu,`opening ${name} leaves the document and history intact`);
    await control('shape-fill-toggle').focus();
    await page.keyboard.press('Escape');
    assert.equal(await trigger.getAttribute('aria-expanded'),'false');
    assert.equal(await page.evaluate(() => document.activeElement.id),`shape-${name}-toggle`);
  }
  await open('shape-textColor-toggle');
  await control('shape-textColor-panel').getByRole('button',{name:'红',exact:true}).click();
  // The selected red is #e03131 on screen. Its authored counterpart in dark mode is #ce1f1f.
  await waitFor(() => sdk.text.read().format.color.map(value => Math.round(value * 255)).join(',') === '206,31,31,255');
  assert.deepEqual((await selectedStyle()).appearance,beforeMenu.appearance,'changing text color preserves fill and stroke');
  await page.keyboard.press('Escape');
  await open('shape-fill-toggle');
  const fillPanel = control('shape-fill-panel');
  await waitFor(() => {
    const panel = document.getElementById('shape-fill-panel').getBoundingClientRect();
    const toolbar = document.getElementById('shape-toolbar-buttons').getBoundingClientRect();
    return panel.height > 0 && panel.bottom <= toolbar.top;
  });
  const paletteLayout = await fillPanel.locator('[data-quick="color"] :is(button,input):visible').evaluateAll(controls =>
    controls.map(control => Math.round(control.getBoundingClientRect().y)));
  assert.deepEqual(paletteLayout,[...Array(5).fill(paletteLayout[0]),...Array(5).fill(paletteLayout[5])]);
  assert(paletteLayout[5] > paletteLayout[0]);
  await fillPanel.getByRole('button',{name:'绿',exact:true}).click();
  await fillPanel.getByRole('button',{name:'斜线',exact:true}).click();
  await waitFor(() => sdk.appearance.read().values.fillKind === 'hachure');
  assert.equal(await control('shape-fill-toggle').locator('.fill-chip').getAttribute('data-fill-kind'),'hachure');
  await page.keyboard.press('Escape');
  assert.equal(await page.evaluate(() => document.activeElement.id),'shape-fill-toggle');
  await open('shape-stroke-toggle');
  const strokePanel = control('shape-stroke-panel');
  await strokePanel.getByRole('button',{name:'粗',exact:true}).click();
  await strokePanel.getByRole('button',{name:'虚线',exact:true}).click();
  await waitFor(() => sdk.appearance.read().values.strokeWidth === 4 && sdk.appearance.read().values.dash.length > 0);
  assert(await control('shape-stroke-toggle').locator('svg path[stroke-dasharray]').getAttribute('stroke-dasharray'));
  const beforeColor = await page.evaluate(() => sdk.readState().generation);
  await strokePanel.getByRole('button',{name:'自定义颜色',exact:true}).click();
  const colorEditor = strokePanel.getByRole('group',{name:'自定义颜色',exact:true});
  await colorEditor.getByRole('slider',{name:'色相',exact:true}).fill('212');
  await colorEditor.getByRole('slider',{name:'饱和度与明度',exact:true}).press('End');
  assert.equal(await page.evaluate(() => sdk.readState().generation),beforeColor);
  await page.keyboard.press('Escape');
  await colorEditor.waitFor({state:'hidden'});
  assert.equal(await page.evaluate(() => sdk.readState().generation),beforeColor);
  await strokePanel.getByRole('button',{name:'自定义颜色',exact:true}).click();
  await colorEditor.getByRole('slider',{name:'色相',exact:true}).fill('212');
  await colorEditor.getByRole('slider',{name:'饱和度与明度',exact:true}).press('End');
  await colorEditor.getByRole('button',{name:'采用自定义颜色',exact:true}).click();
  await waitFor(generation => sdk.readState().generation !== generation,beforeColor);
  await colorEditor.waitFor({state:'hidden'});
  assert.equal(await strokePanel.getByRole('button',{name:'自定义颜色',exact:true}).getAttribute('aria-pressed'),'true');
  await page.keyboard.press('Escape');
  await open('shape-text-toggle');
  const format = control('shape-text-panel');
  await expectShapeMenuSide('text','above');
  const formatBounds = await format.boundingBox();
  assert.deepEqual([formatBounds.width,formatBounds.height],[180,136]);
  const formatSizes = await format.locator('button:visible').evaluateAll(buttons => buttons.map(button => {
    const {width,height} = button.getBoundingClientRect();
    return [width,height];
  }));
  assert.deepEqual(formatSizes,Array.from({length:11},()=>[32,32]));
  assert.equal(await format.getByRole('button',{name:'粗体',exact:true}).getAttribute('aria-pressed'),'true');
  await format.getByRole('button',{name:'大标题',exact:true}).click();
  await waitFor(() => sdk.text.read().format.fontSize === 32);
  assert.equal(await format.getByRole('button',{name:'大标题',exact:true}).locator('svg').count(),1);
  await page.keyboard.press('Escape');
  assert.equal(await page.evaluate(() => document.activeElement.id),'shape-text-toggle');
  await open('shape-alignment-toggle');
  assert.equal(await control('shape-alignment-panel').getByRole('button',{name:'左对齐',exact:true}).getAttribute('aria-pressed'),'true');
  await page.keyboard.press('Escape');
  await open('shape-actions-toggle');
  await control('shape-actions-panel').waitFor();
  const moreBounds = await control('shape-actions-panel').boundingBox();
  assert(moreBounds.width===240 && moreBounds.height>200);
  await page.keyboard.press('Escape');

  // Bring the object close enough to the top that an upward menu would be clipped.
  await page.evaluate(() => sdk.panBy(0,235));
  await waitFor(() => !document.getElementById('shape-toolbar').hidden &&
    document.getElementById('shape-toolbar').dataset.placement === 'below');
  for (const name of ['text','actions']) {
    await open(`shape-${name}-toggle`);
    await expectShapeMenuSide(name,'below');
    await page.keyboard.press('Escape');
  }

  await page.setViewportSize({width:370,height:700});
  await load();
  const narrow = await geometry();
  await open('board-toggle');
  await control('narrow-settings').waitFor();
  await expectGeometry(narrow);
  const panel = await control('narrow-sheet').boundingBox();
  await expectCentered('narrow-cluster');
  assert(panel.x >= 0 && panel.x+panel.width <= 370 && panel.y+panel.height <= 700);
  const top = await control('tools').boundingBox();
  assert(panel.y >= top.y + top.height, 'Settings stay below the corner buttons on narrow screens');
  await control('narrow-settings').getByRole('button',{name:'页面',exact:true}).click();
  await control('page-list').waitFor();
  await open('narrow-back');
  await control('export-open').waitFor();
  await open('background-open');
  await control('background-panel').waitFor();
  await expectGeometry(narrow);
  await open('background-cancel');
  await open('narrow-close');
  await open('narrow-more');
  await control('narrow-tools').getByRole('button',{name:'图形',exact:true}).click();
  await control('shape-options').getByRole('button',{name:'矩形',exact:true}).click();
  await drag(55,270,110,85);
  await waitFor(() => sdk.readSelection().kind === 1);
  const narrowShape = await geometry();
  await open('narrow-more');
  await control('narrow-current-selection').getByRole('button').click();
  await open('shape-stroke-toggle');
  await control('shape-stroke-panel').waitFor();
  assert.equal(await control('properties').isVisible(),false);
  assert.equal(await control('narrow-sheet').evaluate(sheet => sheet.scrollWidth),await control('narrow-sheet').evaluate(sheet => sheet.clientWidth));
  await expectGeometry(narrowShape);
  assert.deepEqual(errors,[]);
  console.log('Board chrome on desktop and narrow screens, layout without canvas resize, live map, section and comment lists, and existing editing panels passed.');
} finally {
  await browser.close();
}

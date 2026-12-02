import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url, output] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true, args: ['--no-proxy-server'],
});
try {
  const page = await browser.newPage({viewport:{width:1100,height:850},ignoreHTTPSErrors:true});
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  // The probe reads the same public SDK as the Demo. Pointer and toolbar input use the actual page.
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const response = await route.fetch();
    const html = (await response.text()).replace('sdk = await createRuntime', 'sdk = window.sdk = await createRuntime');
    await route.fulfill({response, body:html});
  });
  const control = id => page.locator(`#${id}`);
  const toolbar = control('shape-toolbar');
  const waitFor = (test, arg) => page.waitForFunction(test, arg, {timeout:5000});
  const openPanel = async name => {
    await control(`shape-${name}-toggle`).click();
    await control('properties').waitFor({timeout:5000});
  };
  const openDemo = async () => {
    await page.goto(url);
    await page.waitForFunction(() => document.querySelector('#tools[aria-busy="false"],#status[data-error="true"]'), null,{timeout:30000});
    assert.equal(await control('tools').getAttribute('aria-busy'),'false',await control('status').textContent());
  };
  const selectObject = async (kind, x, y) => {
    if (await page.evaluate(kind => sdk.readState().tool === 1 && sdk.readSelection().kind === kind, kind)) return;
    await page.locator('#drawing-tools [data-tool="tool:1"]').click();
    await page.mouse.click(x,y);
    await waitFor(kind => sdk.readSelection().count === 1 && sdk.readSelection().kind === kind, kind);
  };
  const setValue = async (id, value) => {
    await control(id).click();
    await control(id).fill(value);
    await control(id).press('Tab');
  };
  const assertPlacement = async expected => {
    await page.locator(`#shape-toolbar[data-placement="${expected}"]`).waitFor({timeout:5000});
    const result = await page.evaluate(() => {
      const bounds = sdk.readSelection().bounds;
      const {camera} = sdk.readState();
      const bar = document.getElementById('shape-toolbar').getBoundingClientRect();
      return {top:bar.top,bottom:bar.bottom,left:bar.left,right:bar.right,
        selectionTop:bounds[1]*camera.scale+camera.y,selectionBottom:bounds[3]*camera.scale+camera.y,
        header:document.getElementById('tools').getBoundingClientRect().bottom, width:innerWidth,height:innerHeight};
    });
    assert(result.top >= result.header && result.bottom < result.height && result.left >= 0 && result.right <= result.width);
    assert(expected === 'above' ? result.bottom < result.selectionTop : result.top > result.selectionBottom);
  };

  await openDemo();
  assert.equal(await control('parameters-toggle').evaluate(button => button.parentElement.id), 'parameters-entry');
  await control('shape-tool').click();
  await control('parameters-toggle').click();
  await setValue('sketch-stroke-width','3');
  await waitFor(() => sdk.appearance.readDefaults().values.strokeWidth === 3);
  assert.equal(await page.evaluate(() => sdk.readState().canUndo),false);
  await control('properties-close').click();
  await page.mouse.move(330,350); await page.mouse.down();
  await page.mouse.move(570,495,{steps:10}); await page.mouse.up();
  await waitFor(() => sdk.readSelection().count === 1 && sdk.readSelection().kind === 1);
  assert.equal(await page.evaluate(() => sdk.appearance.read().values.strokeWidth),3);
  await assertPlacement('above');
  assert.equal(await control('shape-text-toggle').isVisible(), false, 'empty shape omits text controls');
  assert.equal(await control('properties').isVisible(), false, 'details start folded');

  const panToDock = await page.evaluate(() => {
    const {camera} = sdk.readState();
    const selectionTop = sdk.readSelection().bounds[1] * camera.scale + camera.y;
    return selectionTop - document.getElementById('tools').getBoundingClientRect().bottom - 24;
  });
  await page.evaluate(dy => sdk.panBy(0,dy),panToDock);
  await assertPlacement('below');
  await openPanel('more');
  assert(await control('object-duplicate').isVisible() && await control('corner-radius-value').isVisible());
  await page.keyboard.press('Escape');
  assert.equal(await control('shape-more-panel').isVisible(), false);
  await page.evaluate(dy => sdk.panBy(0,-dy),panToDock);
  await assertPlacement('above');
  const toolbarWidth = (await toolbar.boundingBox()).width;
  await page.evaluate(() => sdk.zoomAt(450,420,1.3));
  await waitFor(() => {
    const y = sdk.readSelection().bounds[1], {camera} = sdk.readState();
    const bar = document.getElementById('shape-toolbar').getBoundingClientRect();
    return Math.abs(y*camera.scale+camera.y-bar.bottom-42)<2;
  });
  assert.equal((await toolbar.boundingBox()).width, toolbarWidth, 'toolbar keeps its screen size during zoom');
  await page.evaluate(() => sdk.zoomAt(450,420,1));

  await openPanel('stroke');
  const strokePanel = control('shape-stroke-panel');
  const thickness = strokePanel.getByRole('group',{name:'线宽',exact:true});
  const strokeColor = strokePanel.getByRole('group',{name:'描边色',exact:true});
  assert.equal(await thickness.locator('input,select').count(),0);
  assert.equal(await strokeColor.getByRole('button').count(),11,'ten colors and no stroke');
  await strokeColor.getByRole('button',{name:'无',exact:true}).click();
  await waitFor(() => !sdk.appearance.read().values.strokeEnabled && !document.getElementById('sketch-stroke-enabled').checked);
  await strokeColor.getByRole('button',{name:'红',exact:true}).click();
  await waitFor(() => sdk.appearance.read().values.strokeEnabled && document.getElementById('sketch-stroke-enabled').checked);
  assert.equal(await strokeColor.getByRole('button',{name:'红',exact:true}).getAttribute('aria-pressed'),'true');
  const propertiesBounds = await control('properties').boundingBox();
  assert(propertiesBounds.x + propertiesBounds.width > 1080 && propertiesBounds.x > 700);
  await control('sketch-stroke-color').fill('#544278');
  await waitFor(() => Math.abs(sdk.appearance.read().values.stroke[0]*255-84)<1);
  assert.equal(await strokeColor.locator('[aria-pressed="true"]').count(),0,'custom color clears the shortcut');
  await setValue('sketch-stroke-width','6');
  await waitFor(() => sdk.appearance.read().values.strokeWidth === 6);
  await setValue('sketch-stroke-width','6.25');
  await waitFor(() => document.getElementById('sketch-stroke-width').value === '6');
  assert.equal(await page.evaluate(() => sdk.appearance.read().values.strokeWidth),6,'fractional width is rejected');
  assert.equal(await thickness.locator('[aria-pressed="true"]').count(),0,'custom width clears the shortcut');
  await thickness.getByRole('button',{name:'粗',exact:true}).click();
  await waitFor(() => document.getElementById('sketch-stroke-width').value === '4');
  assert.equal(await control('properties').isVisible(),true);
  assert.equal(await thickness.getByRole('button',{name:'粗',exact:true}).getAttribute('aria-pressed'),'true');
  await setValue('sketch-stroke-width','2');
  await waitFor(() => sdk.appearance.read().values.strokeWidth === 2);
  assert.equal(await thickness.getByRole('button',{name:'标准',exact:true}).getAttribute('aria-pressed'),'true');
  await control('sketch-dash').selectOption('dash');
  await waitFor(() => {
    const v = sdk.appearance.read().values;
    return v.strokeEnabled && v.strokeWidth === 2 && v.dash.length > 0 && Math.abs(v.stroke[0]*255-84)<1;
  });
  await openPanel('fill');
  await control('shape-fill-panel').getByRole('button',{name:'交叉线',exact:true}).click();
  await waitFor(() => document.getElementById('sketch-fill-kind').value === 'crosshatch');
  await control('shape-fill-panel').getByRole('button',{name:'青',exact:true}).click();
  assert.equal(await control('sketch-fill-kind').inputValue(),'crosshatch','color changes preserve the fill pattern');
  await control('sketch-fill-kind').selectOption('solid');
  await control('sketch-fill-color').fill('#d8c5f4');
  await waitFor(() => {
    const {fillKind,fill} = sdk.appearance.read().values;
    return fillKind === 'solid' && Math.abs(fill[1]*255-197)<1;
  });
  await openPanel('more');
  await setValue('sketch-opacity','0.37');
  await waitFor(() => document.getElementById('quick-opacity').value === '0.37');
  await control('quick-opacity').press('Home');
  await waitFor(() => document.getElementById('sketch-opacity').value === '0');
  await control('quick-opacity').press('End');
  await waitFor(() => document.getElementById('sketch-opacity').value === '1');
  await page.keyboard.press('Escape');

  await page.mouse.click(450,420);
  await waitFor(() => sdk.text.read().phase === 1);
  assert.equal(await control('shape-text-toggle').isVisible(), false, 'an empty editor omits text controls');
  await page.keyboard.insertText('图形文字');
  await control('shape-text-toggle').waitFor({timeout:5000});
  await page.keyboard.press('Control+Enter');
  await waitFor(() => sdk.text.read().phase === 0 && sdk.text.read().hasText === true);
  await openPanel('text');
  await control('shape-text-color').fill('#183b70');
  await setValue('text-size','32');
  await control('shape-text-align').selectOption('3');
  await control('shape-text-panel').getByRole('button',{name:'粗体',exact:true}).click();
  await waitFor(() => {
    const {format} = sdk.text.read();
    return format.fontSize === 32 && format.alignment === 3 && format.bold && Math.abs(format.color[2]*255-112)<1;
  });
  const textPanel = control('shape-text-panel');
  await textPanel.getByRole('button',{name:'左对齐',exact:true}).click();
  await textPanel.getByRole('button',{name:'删除线',exact:true}).click();
  await waitFor(() => document.getElementById('shape-text-align').value === '1' && sdk.text.read().format.strikethrough);
  if (output) {
    await fs.mkdir(output,{recursive:true});
    await page.screenshot({path:path.join(output,'shape-toolbar.png')});
  }
  await openPanel('actions');
  for (const container of [control('shape-actions-panel'), control('parameter-actions')]) {
    for (const action of ['拷贝','粘贴','复制副本','剪切','置顶','置底','锁定','删除']) {
      assert.equal(await container.getByRole('button',{name:action,exact:true}).count(),1);
    }
  }

  await page.keyboard.press('Escape');
  await page.mouse.click(450,420);
  await waitFor(() => sdk.text.read().phase === 1);
  await page.evaluate(() => sdk.text.select(0,2));
  await openPanel('text');
  await control('shape-text-panel').getByRole('button',{name:'粗体',exact:true}).click();
  await waitFor(() => sdk.text.read().phase === 1 && sdk.text.read().format.bold === false);
  await page.evaluate(() => sdk.text.select(2,2));
  assert.equal(await page.evaluate(() => sdk.text.read().format.bold), true, 'formatting a text range preserves the remaining text');
  await page.keyboard.press('Escape');
  await page.evaluate(() => sdk.text.replace('',[0,sdk.text.read().projection.length]));
  await page.evaluate(() => sdk.text.finish());
  await waitFor(() => sdk.text.read().phase === 0 && sdk.text.read().hasText === false);
  await control('shape-text-toggle').waitFor({state:'hidden'});
  await openPanel('more');
  await control('object-duplicate').click();
  await waitFor(() => sdk.readState().objects === 2);
  await control('shape-more-panel').waitFor({state:'hidden'});
  await page.mouse.click(680,660);
  await toolbar.waitFor({state:'hidden'});
  assert.equal(await control('status').getAttribute('data-error'), 'false');

  await openDemo();
  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await page.mouse.move(340,360); await page.mouse.down();
  await page.mouse.move(520,360,{steps:16}); await page.mouse.up();
  await waitFor(() => sdk.readState().objects === 1);
  await selectObject(5,430,360);
  await page.getByRole('toolbar',{name:'笔迹工具栏'}).waitFor({timeout:5000});
  await assertPlacement('above');
  for (const name of ['stroke','fill','text']) assert.equal(await control(`shape-${name}-toggle`).isVisible(), false);
  await openPanel('more');
  const inkX = Number(await control('ink-position-x').inputValue()) + 18;
  await setValue('ink-position-x',String(inkX));
  await waitFor(x => sdk.readSelection().transform[4] === x,inkX);
  await openPanel('actions');
  await control('shape-actions-panel').getByRole('button',{name:'锁定',exact:true}).click();
  await waitFor(() => sdk.readSelection().actions[3].available);
  assert(await control('object-unlock').isEnabled());
  assert.equal(await control('object-delete').isVisible(), false);
  await control('parameter-actions').getByRole('button',{name:'解锁',exact:true}).click();
  await openPanel('more');
  await control('object-duplicate').click();
  await waitFor(() => sdk.readState().objects === 2);

  await openDemo();
  await control('insert-toggle').click();
  await page.locator('#insert-tools [data-tool="shape:5"]').click();
  await page.mouse.click(390,340);
  await waitFor(() => sdk.readState().objects === 1);
  await page.evaluate(() => sdk.text.finish());
  await selectObject(8,390,340);
  await page.getByRole('toolbar',{name:'便签工具栏'}).waitFor({timeout:5000});
  await openPanel('fill');
  await control('sketch-fill-color').fill('#f7ca8b');
  await waitFor(() => Math.abs(sdk.appearance.read().values.fill[1]*255-202)<1);
  await openPanel('text');
  await control('shape-text-panel').getByRole('button',{name:'编辑文字'}).click();
  await waitFor(() => sdk.text.read().phase === 1);
  await page.keyboard.insertText('便签文字');
  await waitFor(() => sdk.text.read().projection.length === 4);
  await page.evaluate(() => sdk.text.selectAll());
  await setValue('text-size','24');
  await waitFor(() => sdk.text.read().format.fontSize === 24);
  await page.evaluate(() => sdk.text.finish());
  assert.equal(await control('status').getAttribute('data-error'), 'false');
  if (output) await page.screenshot({path:path.join(output,'sticky-toolbar.png')});

  await openDemo();
  await page.locator('#drawing-tools [data-tool="tool:4"]').click();
  await control('parameters-toggle').click();
  await control('shape-text-color').fill('#174f99');
  await waitFor(() => sdk.text.readCreationDefaults().color[2] > .59);
  assert.equal(await page.evaluate(() => sdk.readState().canUndo),false);
  assert.equal(await control('text-size').isVisible(),false);
  await page.mouse.click(390,350);
  await waitFor(() => sdk.text.read().phase === 1);
  await page.keyboard.insertText('画板文本');
  await page.keyboard.press('Control+Enter');
  await waitFor(() => sdk.readState().objects === 1 && sdk.text.read().phase === 0);
  await selectObject(4,410,358);
  assert.equal(await control('shape-text-color').inputValue(),'#174f99');
  await page.getByRole('toolbar',{name:'文本工具栏'}).waitFor({timeout:5000});
  assert.equal(await control('shape-stroke-toggle').isVisible(), false);
  assert.equal(await control('shape-fill-toggle').isVisible(), false);
  await openPanel('text');
  await control('shape-text-panel').getByRole('button',{name:'编辑文字'}).click();
  await waitFor(() => sdk.text.read().phase === 1 && sdk.text.read().selection[1] === 4);
  await control('shape-text-panel').getByRole('button',{name:'粗体',exact:true}).click();
  await waitFor(() => sdk.text.read().format.bold === true);
  await page.evaluate(() => sdk.text.finish());
  await page.mouse.click(680,660);
  await toolbar.waitFor({state:'hidden'});
  assert.equal(await control('status').getAttribute('data-error'), 'false');
  assert.deepEqual(errors,[]);
  console.log('Selection toolbar: side panel, exact shortcut matching in both directions, ink actions, sticky and standalone text passed.');
} finally {
  await browser.close();
}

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
  const page = await browser.newPage({viewport:output ? {width:1536,height:960} : {width:1100,height:880},ignoreHTTPSErrors:true});
  if (output) {
    await fs.mkdir(output,{recursive:true});
    await page.addInitScript(() => localStorage.setItem('axiom.demo.appearance','dark'));
  }
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const response = await route.fetch();
    const html = (await response.text()).replace('sdk = await openDemoRuntime', 'sdk = window.sdk = await openDemoRuntime');
    await route.fulfill({response, body:html});
  });
  const control = id => page.locator('#' + id);
  const bar = name => page.getByRole('toolbar',{name});
  const wait = (condition, arg) => page.waitForFunction(condition,arg,{timeout:5000});
  const click = id => control(id).click({timeout:5000});
  // The dark board reflects lightness. Its white swatch stores black in the document.
  const expectWhiteFill = () => wait(expected => sdk.table.read().cells.every(cell =>
    cell.fill.join(',') === expected),output ? '0,0,0,1' : '1,1,1,1');
  const capture = async name => {
    if (output) {
      await page.screenshot({path:path.join(output,`dark-${name}.png`)});
      await control('shape-toolbar-buttons').screenshot({path:path.join(output,`dark-${name}-bar.png`)});
    }
  };
  await page.goto(url);
  await page.locator('#tools[aria-busy="false"]').waitFor();

  const image = (await page.evaluate(() => {
    const canvas = document.createElement('canvas');
    canvas.width = 240; canvas.height = 160;
    const ctx = canvas.getContext('2d');
    ctx.fillStyle = '#183b70'; ctx.fillRect(0,0,120,160);
    ctx.fillStyle = '#f38770'; ctx.fillRect(120,0,120,160);
    return canvas.toDataURL().split(',')[1];
  }));
  await click('insert-toggle');
  const importing = page.waitForEvent('filechooser',{timeout:5000});
  await click('image-import');
  await (await importing).setFiles({name:'first.png',mimeType:'image/png',buffer:Buffer.from(image,'base64')});
  await bar('图片工具栏').waitFor({timeout:5000});
  assert(await bar('图片工具栏').getByRole('button',{name:'替换图片'}).isVisible());
  await capture('image');
  const original = await page.evaluate(() => sdk.readSelectedImage());
  await click('image-crop');
  await bar('图片裁剪工具栏').waitFor({timeout:5000});
  assert.equal(await control('image-replace').isVisible(),false);
  await control('crop-zoom').fill('175');
  await wait(() => sdk.readCrop().scale === 1.75);
  await capture('image-crop');
  await click('crop-cancel');
  await bar('图片工具栏').waitFor({timeout:5000});
  assert.deepEqual(await page.evaluate(() => sdk.readSelectedImage()),original);
  await click('image-crop');
  await control('crop-zoom').fill('175');
  await wait(() => sdk.readCrop().scale === 1.75);
  const {x,y,width,generation} = await page.evaluate(() => {
    const {width,height,sourceRect} = sdk.readCrop().content;
    const [a,b,c,d,tx,ty] = sdk.readSelection().transform;
    const {camera,generation} = sdk.readState();
    const canvas = sdk.canvas.getBoundingClientRect();
    return {x:canvas.left+(a*width+c*height+tx)*camera.scale+camera.x,
      y:canvas.top+(b*width+d*height+ty)*camera.scale+camera.y,width:sourceRect[2],generation};
  });
  await page.mouse.move(x,y); await page.mouse.down();
  await page.mouse.move(x-20,y-12,{steps:5}); await page.mouse.up();
  await wait(width => sdk.readCrop().content.sourceRect[2] < width, width);
  assert.equal(await page.evaluate(() => sdk.readState().generation),generation);
  await click('crop-done');
  await wait(() => !sdk.readCrop().active && sdk.readSelectedImage().content.sourceRect[2] < 1);
  const downloaded = page.waitForEvent('download',{timeout:5000});
  await click('image-download');
  const file = await downloaded;
  assert.equal(file.suggestedFilename(),'axiom-image.png');
  assert.deepEqual(await fs.readFile(await file.path()),Buffer.from(image,'base64'));

  const expected = await page.evaluate(() => {
    const {generation,selectionRevision} = sdk.readSelection();
    return {objectId:sdk.readSelectedImage().objectId,generation,selectionRevision};
  });
  const replacement = await page.evaluate(() => {
    const c = document.createElement('canvas'); c.width = 240; c.height = 160;
    return c.toDataURL().split(',')[1];
  });
  const chosen = page.waitForEvent('filechooser',{timeout:5000});
  await click('image-replace');
  await (await chosen).setFiles({name:'replacement.png',mimeType:'image/png',buffer:Buffer.from(replacement,'base64')});
  await wait(resource => sdk.readSelectedImage().content.resourceId !== resource, original.content.resourceId);
  assert.equal(await page.evaluate(() => sdk.readSelectedImage().objectId),original.objectId);
  await assert.rejects(page.evaluate(({expected,image}) => sdk.replaceImage(Uint8Array.from(atob(image),c=>c.charCodeAt(0)),'image/png',expected),
    {expected,image}),/STALE_SELECTION/);

  await click('table-open');
  await page.mouse.click(185,335);
  await bar('表格工具栏').waitFor({timeout:5000});
  assert.equal(await control('shape-text-toggle').isVisible(),false);
  await wait(() => sdk.text.read().phase === 1);
  await page.keyboard.insertText('单元格文字');
  await control('shape-text-toggle').waitFor({timeout:5000});
  await page.keyboard.press('Control+a');
  await wait(() => sdk.text.read().selection[1] === 5);
  await click('shape-text-toggle');
  await control('shape-text-panel').getByRole('button',{name:'粗体',exact:true}).click();
  await wait(() => sdk.text.read().phase === 1 && sdk.text.read().format.bold);
  await page.evaluate(() => sdk.canvas.focus());
  await page.keyboard.press('Control+Enter');
  await wait(() => sdk.table.read().cells[0].text === '单元格文字' && sdk.table.read().cells[0].format.bold);
  await page.keyboard.press('Escape');
  await control('shape-text-panel').waitFor({state:'hidden',timeout:5000});
  await click('table-add-row');
  await wait(() => sdk.table.read().rows.length === 3);
  await click('table-add-column');
  await wait(() => sdk.table.read().columns.length === 3);
  await click('shape-fill-toggle');
  await control('shape-fill-panel').getByRole('group',{name:'表格填充',exact:true})
    .getByRole('button',{name:'白',exact:true}).click();
  await expectWhiteFill();
  await capture('table-fill');
  await click('parameters-toggle');
  await control('table-cell-size').fill('24');
  await control('table-cell-size').press('Tab');
  await wait(() => sdk.table.read().cells[0].format.fontSize === 24);
  await click('table-clear-content');
  await wait(() => sdk.table.read().cells.every(cell => !cell.text));
  await click('board-toggle');
  await click('undo');
  await wait(() => sdk.table.read().cells[0].text === '单元格文字' && sdk.table.read().cells[0].format.fontSize === 24);
  await page.evaluate(() => sdk.lockSelection(true));
  const locked = await page.evaluate(() => sdk.table.read());
  assert.equal(locked.editable,false);
  await assert.rejects(page.evaluate(({objectId,generation}) => sdk.table.clearContent({objectId,generation}),locked),/TABLE_REJECTED/);
  assert.deepEqual(await page.evaluate(() => sdk.table.read()),locked);

  await page.setViewportSize({width:390,height:622});
  await wait(() => sdk.readState().surface.width === 390 && document.body.dataset.landscapeChrome === 'false');
  const openNarrowTools = async name => {
    await click('narrow-more');
    await control('narrow-tools').getByRole('button',{name,exact:true}).click();
  };
  const openNarrowSelection = async () => {
    await click('narrow-more');
    await control('narrow-current-selection').getByRole('button').click();
  };
  await openNarrowTools('插入文件');
  assert.equal(await control('pdf-import').isDisabled(),true);
  const narrowImport = page.waitForEvent('filechooser');
  await click('image-import');
  await (await narrowImport).setFiles({name:'narrow.png',mimeType:'image/png',buffer:Buffer.from(image,'base64')});
  await wait(() => sdk.readSelectedImage().available);
  const narrowOriginal = await page.evaluate(() => sdk.readSelectedImage());
  await openNarrowSelection();
  await click('image-crop');
  await control('narrow-crop').waitFor();
  await control('crop-zoom').fill('160');
  await wait(() => sdk.readCrop().scale === 1.6);
  if (output) await page.screenshot({path:path.join(output,'dark-narrow-crop.png')});
  await click('crop-cancel');
  await wait(() => !sdk.readCrop().active);
  assert.deepEqual(await page.evaluate(() => sdk.readSelectedImage()),narrowOriginal);

  await openNarrowTools('表格');
  await page.mouse.click(65,195);
  await wait(() => sdk.table.read().editable && sdk.text.read().phase === 1);
  await page.keyboard.insertText('窄屏表格');
  await page.keyboard.press('Control+a');
  await wait(() => sdk.text.read().selection[1] === 4);
  // Opening the object sheet while typing keeps the editor and its draft alive.
  const textBefore = await page.evaluate(() => sdk.text.read());
  await openNarrowSelection();
  assert.deepEqual(await page.evaluate(() => sdk.text.read()),textBefore);
  await click('shape-text-toggle');
  await control('shape-text-panel').getByRole('button',{name:'粗体',exact:true}).click();
  await wait(() => sdk.text.read().phase === 1 && sdk.text.read().format.bold);
  await click('narrow-close');
  assert.equal(await page.locator('#canvas textarea').evaluate(input=>input===document.activeElement),true);
  await page.keyboard.press('Control+Enter');
  await wait(() => sdk.table.read().cells[0].text === '窄屏表格' && sdk.table.read().cells[0].format.bold);
  await openNarrowSelection();
  await click('table-add-row');
  await wait(() => sdk.table.read().rows.length === 3);
  await click('shape-fill-toggle');
  await control('shape-fill-panel').getByRole('group',{name:'表格填充',exact:true})
    .getByRole('button',{name:'白',exact:true}).click();
  await expectWhiteFill();
  if (output) await page.screenshot({path:path.join(output,'dark-narrow-table-fill.png')});
  assert.deepEqual(errors,[]);
  console.log('Chrome verified desktop image replacement, crop, original download and table undo, plus narrow image import, crop and table editing.');
} finally {
  await browser.close();
}

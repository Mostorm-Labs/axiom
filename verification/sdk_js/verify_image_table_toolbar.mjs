import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true, args: ['--no-proxy-server'],
});
try {
  const page = await browser.newPage({viewport:{width:1100,height:880},ignoreHTTPSErrors:true});
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route(request => request.pathname === new URL(url).pathname, async route => {
    const response = await route.fetch();
    const html = (await response.text()).replace('sdk = await createRuntime', 'sdk = window.sdk = await createRuntime');
    await route.fulfill({response, body:html});
  });
  const control = id => page.locator('#' + id);
  const bar = name => page.getByRole('toolbar',{name});
  const wait = (condition, arg) => page.waitForFunction(condition,arg,{timeout:5000});
  const click = id => control(id).click({timeout:5000});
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
  const original = await page.evaluate(() => sdk.readSelectedImage());
  await click('image-crop');
  await bar('图片裁剪工具栏').waitFor({timeout:5000});
  assert.equal(await control('image-replace').isVisible(),false);
  await control('crop-zoom').fill('175');
  await wait(() => sdk.readCrop().scale === 1.75);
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

  await click('insert-toggle');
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
  await click('table-cell-bold');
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
  await control('table-fill').fill('#ffffff');
  await wait(() => sdk.table.read().cells.every(cell => cell.fill.join(',') === '1,1,1,1'));
  await click('shape-text-toggle');
  await control('table-cell-size').fill('24');
  await control('table-cell-size').press('Tab');
  await wait(() => sdk.table.read().cells[0].format.fontSize === 24);
  await click('shape-more-toggle');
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
  assert.deepEqual(errors,[]);
  console.log('Chrome verified image replacement, crop preview/cancel/commit, original download, table actions and undo.');
} finally {
  await browser.close();
}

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
  await page.route('**/example.html', async route => {
    const response = await route.fetch();
    const html = (await response.text()).replace('sdk = await createRuntime', 'sdk = window.sdk = await createRuntime');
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
  const drag = async (x,y,dx,dy) => {
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(x+dx,y+dy,{steps:5});
    await page.mouse.up();
  };
  await load();
  const baseline = await geometry();
  const primary = await page.locator('#drawing-tools button').allTextContents();
  assert.deepEqual(primary, ['平移','选择','画笔','橡皮擦','图形','文字','插入','画板','参数']);
  for (const id of ['undo','background-open','table-open','ink-options','properties','shape-toolbar']) {
    assert.equal(await control(id).isVisible(),false,`${id} stays behind its entry on startup`);
  }

  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await control('ink-options').waitFor();
  await expectCentered('tool-options-row');
  await expectGeometry(baseline);
  await page.keyboard.press('Escape');
  await control('ink-options').waitFor({state:'hidden'});

  await open('parameters-toggle');
  await control('ink-size').waitFor();
  await expectCentered('properties');
  await expectGeometry(baseline);
  const brush = await page.evaluate(() => sdk.readBrushConfig());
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
  await expectCentered('board-tools');
  assert.equal(await control('anchor-video').isVisible(),false);
  assert.equal(await control('object-paste').isVisible(),false);
  assert.equal(await control('fit').evaluate(fit =>
    fit.parentElement.contains(document.getElementById('anchor-zoom-out')) &&
    fit.parentElement.contains(document.getElementById('anchor-zoom-in'))),true);
  assert.equal(await control('properties').isVisible(),false);
  await expectGeometry(baseline);
  await open('background-open');
  await control('background-panel').waitFor();
  assert.deepEqual(await control('background-mode').locator('option').evaluateAll(options => options.map(option => option.value)),
    ['plain', 'dots', 'grid', 'parchment', 'notebook']);
  await expectGeometry(baseline);
  await open('background-cancel');
  await control('background-open').waitFor();
  await expectGeometry(baseline);
  await page.mouse.click(620,540);
  await control('background-open').waitFor({state:'hidden'});
  await waitFor(() => sdk.readState().objects === 1);
  const boardWithInk = await geometry();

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
  assert(footprint.y + footprint.height > 740);
  assert.equal(await actions.getByRole('button',{name:'粘贴',exact:true}).isVisible(),true);
  const table = await geometry();
  await open('parameters-toggle');
  await control('table-row-height').waitFor();
  await expectCentered('shape-more-panel');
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

  await page.setViewportSize({width:370,height:700});
  await load();
  const narrow = await geometry();
  await open('board-toggle');
  await control('export-open').waitFor();
  await expectGeometry(narrow);
  const panel = await control('board-tools').boundingBox();
  await expectCentered('board-tools');
  assert(panel.x >= 0 && panel.x+panel.width <= 370 && panel.y+panel.height <= 700);
  assert.deepEqual(errors,[]);
  console.log('Centered panels, stable canvas, comment placement and drag, and YouTube drag, resize, URL and iframe interaction passed.');
} finally {
  await browser.close();
}

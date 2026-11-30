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
  await load();
  const baseline = await geometry();
  for (const id of ['undo','background-open','table-open','ink-options','properties','shape-toolbar']) {
    assert.equal(await control(id).isVisible(),false,`${id} stays behind its entry on startup`);
  }

  await page.locator('#drawing-tools [data-tool="tool:0"]').click();
  await control('ink-options').waitFor();
  await expectGeometry(baseline);
  await page.keyboard.press('Escape');
  await control('ink-options').waitFor({state:'hidden'});

  await open('parameters-toggle');
  await control('ink-size').waitFor();
  await expectGeometry(baseline);
  await open('board-toggle');
  await control('background-open').waitFor();
  assert.equal(await control('properties').isVisible(),false);
  await expectGeometry(baseline);
  await open('background-open');
  await control('background-panel').waitFor();
  await expectGeometry(baseline);
  await open('background-cancel');
  await control('background-open').waitFor();
  await expectGeometry(baseline);
  await page.mouse.click(620,540);
  await control('background-open').waitFor({state:'hidden'});
  await waitFor(() => sdk.readState().objects === 1);

  await open('insert-toggle');
  await control('table-open').waitFor();
  await open('table-open');
  await control('table-open').waitFor({state:'hidden'});
  await page.mouse.click(290,350);
  await waitFor(() => sdk.readSelection().kind === 11);
  await page.keyboard.press('Control+Enter');
  const table = await geometry();
  await open('parameters-toggle');
  await control('table-row-height').waitFor();
  await expectGeometry(table);
  await page.keyboard.press('Escape');
  await control('table-row-height').waitFor({state:'hidden'});
  assert.equal(await control('table-add-row').isVisible(),true);

  await page.setViewportSize({width:370,height:700});
  await load();
  const narrow = await geometry();
  await open('board-toggle');
  await control('export-open').waitFor();
  await expectGeometry(narrow);
  const panel = await control('board-tools').boundingBox();
  assert(panel.x >= 0 && panel.x+panel.width <= 370 && panel.y+panel.height <= 700);
  assert.deepEqual(errors,[]);
  console.log('Dashboard entries and nested panels leave the canvas and camera stable on desktop and narrow screens.');
} finally {
  await browser.close();
}

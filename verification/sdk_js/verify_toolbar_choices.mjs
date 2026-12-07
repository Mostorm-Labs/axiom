import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url, screenshot] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  headless: true, args: ['--no-proxy-server'],
});
try {
  const page = await browser.newPage({viewport:{width:1100,height:820},ignoreHTTPSErrors:true});
  page.setDefaultTimeout(8000);
  const errors = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.route(request => request.href === new URL(url).href, async route => {
    const response = await route.fetch();
    const source = await response.text();
    const initialization = 'sdk = await openDemoRuntime(';
    assert(source.includes(initialization));
    await route.fulfill({response, body:source.replace(initialization, 'sdk = window.sdk = await openDemoRuntime(')});
  });
  await page.goto(url);
  await page.locator('#tools[aria-busy="false"]').waitFor();
  const toolbar = page.locator('#drawing-tools');
  const tool = code => toolbar.locator(`[data-tool="tool:${code}"]`);
  const selection = tool(1), brush = tool(0), pan = tool(3);
  const shape = toolbar.locator('#shape-tool'), insert = toolbar.locator('#insert-toggle');
  const icon = button => button.locator('svg').first().innerHTML();
  const changed = async (button, oldIcon, choice) => {
    assert.notEqual(await icon(button), oldIcon, choice);
    assert((await button.getAttribute('title')).includes(choice), choice);
  };
  const pointIcon = await icon(selection);
  await selection.click();
  await page.locator('#selection-parameters [data-selection="lasso"]').click();
  await page.waitForFunction(() => sdk.readState().selectionMode === 2);
  await changed(selection, pointIcon, '套索');
  const lassoIcon = await icon(selection);
  await selection.click();
  await page.locator('#selection-parameters [data-selection="rectangle"]').click();
  await page.waitForFunction(() => sdk.readState().selectionMode === 1);
  await changed(selection, lassoIcon, '框选');
  assert.notEqual(await icon(selection), pointIcon);
  const boxIcon = await icon(selection);
  await pan.click();
  assert.equal(await icon(selection), boxIcon);
  assert.equal(await selection.getAttribute('aria-pressed'), 'false');

  await brush.click();
  const penIcon = await icon(brush);
  await page.locator('#ink-options [data-brush="fountain-pen-v1"]').click();
  await changed(brush, penIcon, '钢笔');
  const fountainIcon = await icon(brush);
  await page.locator('#ink-options [data-brush="pencil-compact-v1"]').click();
  await changed(brush, fountainIcon, '铅笔');
  const pencilIcon = await icon(brush);
  assert.notEqual(pencilIcon, penIcon, 'round brush presets have distinct icons');
  await pan.click();
  assert.equal(await icon(brush), pencilIcon);

  const rectangleIcon = await icon(shape);
  await shape.click();
  await page.locator('#shape-options').getByRole('button',{name:'三角形',exact:true}).click();
  await page.waitForFunction(() => sdk.readState().creationMode && sdk.readState().shape === 2);
  assert.equal(await icon(shape),rectangleIcon,'desktop keeps the four-shape glyph');
  assert.match(await shape.getAttribute('title'), /三角形/);
  await page.mouse.move(320,240);
  await page.mouse.down();
  await page.mouse.move(500,370,{steps:5});
  await page.mouse.up();
  await page.waitForFunction(() => sdk.readState().objects === 1 && !sdk.readState().creationMode);
  assert.equal(await icon(shape), rectangleIcon);
  assert.equal(await shape.getAttribute('aria-pressed'), 'false');
  await shape.click();
  assert.equal(await page.locator('#shape-options').getByRole('button',{name:'三角形',exact:true}).getAttribute('aria-pressed'),'true');
  assert.equal(await page.evaluate(() => sdk.readState().creationMode),false);
  await page.locator('#shape-options').getByRole('button',{name:'三角形',exact:true}).click();
  await page.waitForFunction(() => sdk.readState().creationMode && sdk.readState().shape === 2);
  await page.keyboard.press('Escape');
  await pan.click();

  const insertIcon = await icon(insert);
  await page.locator('#more-toggle').click();
  await page.locator('#table-open').click();
  await page.waitForFunction(() => sdk.readState().creationMode && sdk.readState().shape === 6);
  assert.equal(await icon(insert),insertIcon);
  await insert.click();
  const chooseFile = async files => {
    const picker = page.waitForEvent('filechooser');
    await page.locator('#image-import').click();
    await (await picker).setFiles(files);
  };
  await chooseFile([]);
  assert.equal(await icon(insert), insertIcon);
  await insert.click();
  await chooseFile({name:'sample.png',mimeType:'image/png',buffer:Buffer.from(await page.evaluate(() => {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = 8;
    const ctx = canvas.getContext('2d');
    ctx.fillStyle = '#336699';
    ctx.fillRect(0,0,8,8);
    return Array.from(atob(canvas.toDataURL().split(',')[1]), character => character.charCodeAt(0));
  }))});
  await page.waitForFunction(() => sdk.readState().objects === 2);
  assert.equal(await icon(insert), insertIcon);
  assert.equal(await icon(shape), rectangleIcon);
  assert.equal(await icon(brush), pencilIcon);

  await page.setViewportSize({width:390,height:800});
  await page.waitForFunction(() => document.body.dataset.landscapeChrome === 'false');
  if (process.env.AXIOM_NARROW_BASELINE) await page.screenshot({path:process.env.AXIOM_NARROW_BASELINE});
  assert.equal(await toolbar.isVisible(),false,'narrow editor must not show the legacy top strip');
  const compact = page.locator('#narrow-primary');
  assert.deepEqual(await compact.locator('button:visible').evaluateAll(buttons=>buttons.map(button=>button.id)),
    ['narrow-pen','narrow-more']);
  await page.locator('#narrow-more').click();
  await page.locator('#narrow-tools').getByRole('button',{name:'其他工具',exact:true}).click();
  await page.locator('#section-create').click();
  await page.waitForFunction(() => sdk.readState().creationMode && sdk.readState().shape === 7);
  if (screenshot) await page.screenshot({path:screenshot});
  assert.deepEqual(errors,[]);
  console.log('Primary toolbar reports selection and brush choices, uses the desktop creation menus, and remembers compact choices.');
} finally {
  await browser.close();
}

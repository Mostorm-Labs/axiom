import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';

const url = new URL(process.argv[2]);
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args: ['--no-proxy-server'],
});
try {
  for (const layout of ['integrated', 'split']) {
    if (layout === 'split') url.searchParams.set('layout', 'split');
    const page = await browser.newPage({viewport: {width: 1280, height: 820}, ignoreHTTPSErrors: true});
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    const source = await (await page.request.get(url.href)).text();
    await page.route(url.href, route => route.fulfill({contentType: 'text/html',
      body: source.replace('sdk = await openDemoRuntime(', 'sdk = window.sdk = await openDemoRuntime(')}));
    await page.goto(url.href);
    await page.locator('#tools[aria-busy=false]').waitFor();
    page.setDefaultTimeout(5000);
    const click = id => page.locator('#' + id).click();
    const open = async () => {
      if (!await page.locator('#background-open').isVisible()) await click('board-toggle');
      await click('background-open');
    };
    const toggle = async () => {
      if (!await page.locator('#settings-open').isVisible()) await click('board-toggle');
      await click('settings-open');
      await page.locator('#settings-nav').getByRole('button', {name:'外观'}).click();
      await click('settings-theme');
      await click('settings-close');
    };
    const check = async (color, theme) => {
      await page.waitForFunction(color => {
        const context = document.createElement('canvas').getContext('2d');
        context.drawImage(window.sdk.canvas, 480, 400, 1, 1, 0, 0, 1, 1);
        return [...context.getImageData(0, 0, 1, 1).data.slice(0, 3)]
          .every((channel, i) => Math.abs(channel - parseInt(color.slice(1+2*i,3+2*i),16)) <= 1);
      }, color);
      assert.equal(await page.locator('html').getAttribute('data-appearance'), theme, color);
      assert.equal(await page.locator('#settings-theme').getAttribute('aria-checked'), String(theme === 'dark'));
      assert.equal(await page.locator('#shared-colors .quick-color').first().getAttribute('aria-label'), theme === 'dark' ? '白' : '黑');
      assert.equal(await page.locator('#background-color').inputValue(), color);
    };
    const choose = async (hex, commit = true) => {
      await open();
      await page.locator('#background-color').fill(hex);
      await click(commit ? 'background-apply' : 'background-cancel');
      await page.locator('#background-panel').waitFor({state:'hidden'});
    };
    await choose('#000000', false);
    await check('#ffffff', 'light');
    await open();
    await page.locator('#background-swatches button[aria-label="深蓝"]').click();
    await click('background-apply');
    await check('#13274d', 'dark');
    await click('undo');
    await check('#ffffff', 'light');
    await click('redo');
    await check('#13274d', 'dark');
    for (const [color, theme] of [
      ['#000000','dark'], ['#ffffff','light'], ['#7f7f7f','dark'], ['#808080','light'],
      ['#0000ff','dark'], ['#ffff00','light'], ['#13274d','dark'], ['#f3dfb5','light'],
    ]) {
      await choose(color);
      await check(color, theme);
      if (color === '#0000ff' || color === '#ffff00') {
        await toggle();
        await check(theme==='dark' ? '#9999ff' : '#666600', theme==='dark' ? 'light' : 'dark');
        await toggle();
        await check(color, theme);
      }
    }
    const snapshot = () => page.evaluate(() => [sdk.readBackground(), sdk.readState().generation, sdk.readBrushConfig().color]);
    const before = await snapshot();
    await toggle();
    await check('#4a360c', 'dark');
    await toggle();
    await check('#f3dfb5', 'light');
    assert.deepEqual(await snapshot(), before, 'view changes preserve document colors and history');
    // Select the first palette slot through the real pen rack and draw a line.
    // Its authored paint stays black when the same stroke is shown on dark paper.
    if (layout === 'split') await click('pen-toggle');
    const pen = page.locator('#brush-tools button[data-brush-idx="0"]');
    await pen.click();
    if (!await page.locator('#shared-colors').isVisible()) await pen.click();
    await page.locator('#shared-colors').getByRole('button',{name:'黑',exact:true}).click();
    await page.waitForFunction(() => document.querySelector('#ink-color').value === '#000000');
    await page.keyboard.press('Escape');
    await page.mouse.move(390, 335);
    await page.mouse.down();
    await page.mouse.move(710, 335, {steps:25});
    await page.mouse.up();
    await page.waitForFunction(() => sdk.readState().inkStrokeCount === 1);
    const ink = async value => page.waitForFunction(expected => {
      const context = document.createElement('canvas').getContext('2d');
      const box = sdk.canvas.getBoundingClientRect();
      context.drawImage(sdk.canvas, 535-box.x, 330-box.y, 8, 10, 0, 0, 8, 10);
      const pixels = context.getImageData(0,0,8,10).data;
      return pixels.some((v,i) => i%4===0 && v===expected && pixels[i+1]===expected &&
        pixels[i+2]===expected && pixels[i+3]===255);
    }, value);
    await ink(0);
    const drawn = await snapshot();
    await toggle();
    await ink(255);
    assert.deepEqual(await snapshot(), drawn);
    await toggle();
    await ink(0);
    assert.deepEqual(errors, []);
    await page.close();
    console.log(layout, 'paper, theme, default ink and rendered pixels passed');
  }
} finally {
  await browser.close();
}

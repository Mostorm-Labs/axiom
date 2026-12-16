// Exercise both consumers against a staged Demo with its matching Web SDK and rn-web.html.
import {chromium} from '../node_modules/playwright/index.mjs';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';

const [origin,output] = process.argv.slice(2);
if (!origin) throw Error('Pass the staged Demo origin and an optional screenshot directory');
if (output) await fs.mkdir(output,{recursive:true});
const browser = await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
try {
  for (const rn of [false,true]) for (const narrow of [false,true]) {
    const name = (rn?'rn':'web') + (narrow?'-phone':'-desktop');
    const page = await browser.newPage({viewport:narrow?{width:390,height:844}:{width:1280,height:960},
      hasTouch:narrow, isMobile:narrow, ignoreHTTPSErrors:true});
    page.setDefaultTimeout(12000);
    const errors=[];
    page.on('pageerror', error=>errors.push(error.message));
    const button = (scope,name) => scope.getByRole('button',{name,exact:true});
    await page.goto(new URL(rn?'/rn-web.html':'/example.html',origin).href);
    if (!rn) await page.locator('#tools[aria-busy="false"]').waitFor();
    if (narrow) {
      if (rn) {
        await button(page,'画板设置').click();
        await button(page.getByTestId('demo-dock-panel'),'控制台').click();
      } else {
        await page.locator('#narrow-settings-toggle').click();
        await page.locator('#narrow-settings').getByRole('button',{name:/控制台/}).click();
      }
    } else {
      if (rn) {
        const bar=page.getByTestId('demo-parameters-entry');
        await button(bar,'切换为深色').click();
        await button(bar,'参数').click();
      } else {
        await page.locator('#appearance-toggle').click();
        await page.locator('#parameters-toggle').click();
      }
    }
    const panel = rn?page.getByTestId('demo-parameters'):page.locator('#properties');
    const tab = label=>panel.getByRole(rn?'button':'tab',{name:label,exact:true});
    const snapshot = async suffix=>{
      const rect=await panel.boundingBox();
      assert(rect && rect.x>=0 && rect.x+rect.width <= page.viewportSize().width+1,name);
      if (!narrow) assert.equal(Math.round(rect.width),304);
      assert(await panel.evaluate(el=>el.scrollWidth <= el.clientWidth+1),'panel overflows '+name);
      if (output) await panel.screenshot({path:path.join(output,name+'-'+suffix+'.png')});
    };
    await button(panel,'指定颜色').click();
    const hold=rn?panel.getByLabel('正式笔迹上屏后停留数值',{exact:true}):panel.locator('#ink-preview-hold');
    await hold.fill('623');
    await hold.press('Tab');
    await snapshot('parameters');
    await tab('诊断').click();
    await panel.getByText('共享上限',{exact:true}).waitFor();
    if (rn) {
      await panel.getByRole('button',{name:/缓存档位 ·/}).click();
      await button(panel,'低').click();
    } else await panel.locator('#cache-profile').selectOption('low');
    assert(await button(panel,'应用并重开').isEnabled());
    await snapshot('diagnostics');
    await tab('绘图风格').click();
    await button(panel,'手绘草图').click();
    await button(panel,'黑白').click();
    await panel.getByText('新建对象预览',{exact:true}).waitFor();
    await snapshot('drawing');
    await button(panel,'取消更改').click();
    assert.equal(await button(panel,'黑白').isVisible(),false);
    await tab('参数').click();
    assert.equal(await hold.inputValue(),'623');
    await button(panel,'跟随正式笔迹').click();
    assert.deepEqual(errors,[]);
    console.log(name,'PASS');
    await page.close();
  }
} finally {
  await browser.close();
}

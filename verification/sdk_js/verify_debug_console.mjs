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
    const menu=()=>button(rn?page.getByTestId('demo-board-identity'):page.locator('#identity'),'菜单').click();
    const settings=rn?page.getByTestId('demo-settings'):page.locator('#editor-settings');
    const right=rn?page.getByTestId('demo-parameters-entry'):page.locator('#share-tools');
    const openSettings=async()=>{
      await menu();
      const list=rn?page.getByTestId('demo-dock-panel'):page.locator(narrow?'#narrow-settings':'#board-tools');
      assert.equal(await list.getByText(/绘图默认设置|^诊断$|^外观$/).count(),0);
      await button(list,'设置').click();
      await settings.waitFor();
    };
    const press=label=>button(settings,label).click();
    const selected=async label=>assert.equal(await button(settings,label).evaluate(el=>el.getAttribute('aria-pressed')??el.getAttribute('aria-selected')),'true',label);
    const toggle=label=>settings.getByRole('switch',{name:label,exact:true});
    const checked=label=>toggle(label).getAttribute('aria-checked');
    const capture=async suffix=>{
      const rect=await settings.boundingBox();
      assert(rect && rect.x>=0 && rect.x+rect.width<=page.viewportSize().width+1 && rect.y>=0 && rect.y+rect.height<=page.viewportSize().height+1,name);
      assert(await settings.evaluate(el=>el.scrollWidth<=el.clientWidth+1));
      assert(rect.height<=(narrow?335:295),name+' settings are compact');
      if(narrow)for(const control of await settings.getByRole('button').or(settings.getByRole('switch')).all()){
        const target=await control.boundingBox();
        assert(target.height>=44 && target.width>=44,'small touch target '+await control.getAttribute('aria-label'));
      }
      if(output)await settings.screenshot({path:path.join(output,name+'-settings-'+suffix+'.png')});
    };
    await openSettings();
    assert.equal(await right.getByRole('button').count(),2);
    const standard=button(settings,'标准绘图'), sketch=button(settings,'手绘草图');
    const first=await standard.boundingBox(), second=await sketch.boundingBox();
    assert.equal(Math.round(first.y),Math.round(second.y),name+' has inline choices');
    assert.doesNotMatch(await settings.innerText(),/笔宽|墨盘在/);
    assert(!await button(settings,'暖色').isVisible());
    if(narrow){
      const rect=await settings.boundingBox();
      assert(page.viewportSize().height-rect.y-rect.height<=12,name+' opens above the bottom safe area');
    }
    await press('手绘草图');
    await press('黑白');
    await press('雾调莫兰迪');
    await capture('preferences');
    await press('外观');
    assert.equal(await settings.getByRole('switch').count(),narrow?2:3);
    assert.equal(await checked('深色模式'),'false');
    await toggle('深色模式').press('Space');
    assert.equal(await checked('深色模式'),'true');
    if(narrow) await toggle('深色模式').click();
    const initialPill=await checked('胶囊工具栏');
    await toggle('胶囊工具栏').click();
    assert.notEqual(await checked('胶囊工具栏'),initialPill);
    if(!narrow)await toggle('毛玻璃浮层').click();
    await capture('appearance');
    await press('关于');
    await settings.getByText('SDK 版本',{exact:true}).waitFor();
    await settings.getByText(/^\d+\.\d+\.\d+([.+-].*)?$/).first().waitFor();
    await settings.getByText(/^\d+$/).first().waitFor();
    await capture('about');
    await press('关闭设置');
    await menu();
    await button(page,'新建画板').click();
    if(rn) {
      for(const label of ['手绘草图','黑白']) assert.equal(await button(page,label).getAttribute('aria-pressed'),'true');
      await button(page,'取消').click();
    } else {
      assert.equal(await page.locator('#drawing-mode').inputValue(),'sketch');
      assert.equal(await page.locator('#sketch-palette').inputValue(),'blackWhite');
      await page.locator('#drawing-preset-cancel').click();
    }
    await page.reload();
    if (!rn) await page.locator('#tools[aria-busy="false"]').waitFor();
    await openSettings();
    for(const label of ['手绘草图','黑白','雾调莫兰迪'])await selected(label);
    await press('外观');
    assert.equal(await checked('深色模式'),String(!narrow));
    assert.notEqual(await checked('胶囊工具栏'),initialPill);
    if(!narrow) assert.equal(await checked('毛玻璃浮层'),'true');
    await press('关闭设置');
    await button(right,'参数').click();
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
    await button(panel,'黑白').waitFor();
    await button(panel,'标准绘图').click();
    await panel.getByText('新建对象预览',{exact:true}).waitFor();
    await snapshot('drawing');
    await button(panel,'取消更改').click();
    await button(panel,'黑白').waitFor();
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

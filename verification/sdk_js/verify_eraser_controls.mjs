// Real SDK sessions in both Demo shells. Expose only the public controller in the test page.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const [origin,output]=process.argv.slice(2);
if (!origin) throw Error('Pass the staged Web/RN Web origin and optional screenshot directory');
if (output) await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
const button=(scope,name)=>scope.getByRole('button',{name,exact:true});
const wait=async (page,props)=>{
  const deadline=Date.now()+15000;
  let state;
  do {
    state=await page.evaluate(async()=>await window.inkSdk?.readState());
    if (state?.surface.available && !state.pending?.intents.length &&
        Object.entries(props).every(([k,v])=>state[k]===v)) return state;
    await page.waitForTimeout(50);
  } while(Date.now()<deadline);
  assert.fail('Expected '+JSON.stringify(props)+' but received '+JSON.stringify(state)?.slice(0,700));
};
async function verify(rn,phone,split=false) {
  const name=(rn?'rn':split?'web-split':'web')+(phone?'-phone':'-wide');
  const viewport=phone ? {width:390,height:844}:{width:1280,height:900};
  const page=await browser.newPage({viewport,hasTouch:phone,isMobile:phone,ignoreHTTPSErrors:true});
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  page.setDefaultTimeout(9000);
  const url=new URL(rn?'/rn-web.html':split?'/example.html?layout=split':'/example.html',origin).href;
  if(rn) {
    const original=new URL('/axiom.mjs',origin).href;
    await page.route(original,route=>route.fulfill({contentType:'text/javascript',body:`
      import {createController as open} from './ink-upstream.mjs';
      export * from './ink-upstream.mjs';
      export async function createController(options){return window.inkSdk=await open(options)}`}));
    await page.route(new URL('/ink-upstream.mjs',origin).href,async route=>
      route.fulfill({response:await route.fetch({url:original})}));
  }else{
    const source=await (await page.request.get(url)).text();
    await page.route(url,route=>route.fulfill({contentType:'text/html; charset=utf-8',
      body:source.replace('sdk = await openDemoRuntime(', 'sdk = window.inkSdk = await openDemoRuntime(')}));
  }
  try {
    await page.goto(url);
    if (rn) await button(page.getByTestId('demo-brush-tools'),'圆头笔').waitFor();
    else await page.locator('#tools[aria-busy="false"]').waitFor();
    await wait(page,{objects:0,inkStrokeCount:0});
    const drag=async(x,y,u,v)=>{
      await page.mouse.move(x,y);
      await page.mouse.down();
      await page.mouse.move(u,v,{steps:12});
      await page.mouse.up();
    };
    await page.evaluate(()=>window.inkSdk.selectShape('rectangle'));
    await wait(page,{creationMode:true});
    await drag(60,150,165,220);
    await wait(page,{objects:1,inkStrokeCount:0});
    const penToggle=page.locator('#pen-toggle');
    if(split) await penToggle.click();
    else await page.evaluate(()=>window.inkSdk.selectTool('ink'));
    await wait(page,{creationMode:false,tool:0});
    await drag(55,280,230,280);
    await wait(page,{objects:2,inkStrokeCount:1});
    const navigation=rn?page.getByTestId('demo-board-navigation'):page.locator(phone?'#compact-view':'#navigation-tools');
    const history=rn?navigation.getByTestId('demo-history'):navigation.locator('#history-tools');
    const undo=button(history,'撤销'), redo=button(history,'重做');
    const historyBox=await history.boundingBox();
    const navBox=await navigation.boundingBox();
    assert(navBox && navBox.x<=24 && navBox.y>viewport.height*.7);
    assert(historyBox && historyBox.x>navBox.x && historyBox.x+historyBox.width<=navBox.x+navBox.width+1);
    assert(Math.abs(historyBox.y+historyBox.height/2-navBox.y-navBox.height/2)<6);
    assert((await undo.boundingBox()).x < (await redo.boundingBox()).x);
    await undo.click();
    await wait(page,{objects:1,inkStrokeCount:0});
    await redo.click();
    await wait(page,{objects:2,inkStrokeCount:1});
    if(split) {
      await penToggle.click();
      await page.locator('#brush-tools').waitFor({state:'hidden'});
    }
    await drag(60,355,225,375);
    const drawn=await wait(page,{objects:3,inkStrokeCount:2});
    if(split) await penToggle.click();
    const tool=rn?button(page.getByTestId('demo-brush-tools'),'橡皮擦'):page.locator('#brush-eraser');
    const menu=rn?page.getByTestId('eraser-parameters'):page.locator('#eraser-parameters');
    await tool.click({position:{x:10,y:40}});
    await wait(page,{tool:2,eraserMode:1});
    assert(!await menu.isVisible());
    await page.waitForTimeout(350);
    await tool.click();
    await menu.waitFor();
    const sizes=menu.getByRole('button',{name:/^\d+ px$/});
    const expectWhole=async()=>{
      await menu.getByText('橡皮大小').waitFor({state:'hidden'});
      assert.equal(await sizes.count(),0);
      assert.doesNotMatch(await menu.innerText(),/橡皮大小|\d|px/i);
    };
    await expectWhole();
    await button(menu,'局部擦除').click();
    await wait(page,{eraserMode:2,eraserDiameter:24});
    await button(menu,'24 px').waitFor();
    assert.equal(await sizes.count(),5);
    assert.doesNotMatch(await menu.innerText(),/\d|px/i);
    for(const size of [40,56,72,80,24,56]){
      const item=button(menu,size+' px');
      await item.click();
      await wait(page,{eraserDiameter:size,generation:drawn.generation});
      const rect=await item.boundingBox();
      assert(rect.width>=43 && rect.height>=44,'target '+JSON.stringify(rect));
    }
    if(output)await menu.screenshot({path:path.join(output,name+'-partial.png')});
    for(const [label,mode] of [['整个对象',1],['局部擦除',2],['整个对象',1]]) {
      await button(menu,label).click();
      await wait(page,{eraserMode:mode,eraserDiameter:56});
      if(mode===1)await expectWhole();
      else {
        const last=button(menu,'56 px');
        await last.waitFor();
        assert.equal(await last.evaluate(b=>b.getAttribute('aria-selected')??b.getAttribute('aria-pressed')),'true');
      }
    }
    const clear=button(menu,'清空画板');
    await clear.waitFor();
    const box=await menu.boundingBox();
    assert(box.x>=0&&box.x+box.width<=viewport.width+1&&box.y>=0&&box.y+box.height<=viewport.height+1,JSON.stringify(box));
    if(output)await menu.screenshot({path:path.join(output,name+'-eraser.png')});
    await clear.click();
    const erased=await wait(page,{objects:1,inkStrokeCount:0,canUndo:true});
    assert.equal(BigInt(erased.generation),BigInt(drawn.generation)+1n);
    assert.equal(erased.eraserDiameter,56);
    if(output)await menu.screenshot({path:path.join(output,name+'-cleared.png')});
    await button(menu,'撤销清空').click();
    await wait(page,{objects:3,inkStrokeCount:2,canRedo:true});
    await page.evaluate(()=>window.inkSdk.redo());
    await wait(page,{objects:1,inkStrokeCount:0});
    await page.waitForFunction(()=>document.querySelector('#clear-ink,[data-testid="clear-ink"]')?.matches(':disabled,[aria-disabled="true"]'));
    // Whole-object erasure measures distance to the stroke bounds. Use a horizontal
    // stroke so the complete pass stays 28 px from the centerline at 100% zoom.
    await page.evaluate(()=>window.inkSdk.undo());
    await wait(page,{objects:3,inkStrokeCount:2});
    for (const size of [24,80]) {
      if (!(await menu.isVisible())) await tool.click();
      await button(menu,'局部擦除').click();
      await button(menu,size+' px').click();
      await wait(page,{eraserDiameter:size,eraserMode:2});
      await button(menu,'整个对象').click();
      await wait(page,{eraserDiameter:size,eraserMode:1});
      await expectWhole();
      if (phone) await (rn?button(page,'收起选笔，继续绘制'):page.locator('#narrow-brush-collapse')).click();
      await drag(97,308,150,308);
      await wait(page,{objects:size===24?3:2,inkStrokeCount:size===24?2:1,activeContacts:0});
    }
    const entry=rn?page.getByTestId('demo-parameters-entry'):page.locator('#share-tools');
    const debug=rn?page.getByTestId('demo-parameters'):page.locator('#properties');
    await button(entry,'参数').click();
    await button(debug,'局部擦除').waitFor();
    const visibleSizes=debug.getByRole('button',{name:/^\d+ px$/});
    assert.equal(await visibleSizes.count(),0);
    await button(debug,'局部擦除').click();
    await button(debug,'80 px').waitFor();
    assert.equal(await visibleSizes.count(),5);
    assert.deepEqual(await visibleSizes.allTextContents(),Array(5).fill(''));
    await button(debug,'40 px').click();
    await wait(page,{eraserDiameter:40});
    if(output)await debug.screenshot({path:path.join(output,name+'-debug-partial.png')});
    await button(debug,'整个对象').click();
    await wait(page,{eraserMode:1,eraserDiameter:40});
    await button(debug,'40 px').waitFor({state:'hidden'});
    assert.equal(await debug.getByText('橡皮大小',{exact:true}).filter({visible:true}).count(),0);
    assert.deepEqual(errors,[]);
    console.log(name+' PASS');
  } catch(e) {
    console.error(name,errors,e.message.slice(0,650));
    if(output)await page.screenshot({path:path.join(output,name+'-failed.png')});
    process.exitCode=1;
  } finally {await page.close()}
}
try {
  for (const phone of [false,true])await verify(false,phone,true);
  for (const rn of [false,true]) for(const phone of [false,true])await verify(rn,phone);
} finally {await browser.close()}

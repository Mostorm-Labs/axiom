// Verify the actual RN host and rendered WASM surface, including narrow touch UI.
import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';

const [url,output] = process.argv.slice(2);
const browser = await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
const button = (scope,name) => scope.getByRole('button',{name,exact:true});
async function verify(width,height,touch) {
  const page=await browser.newPage({viewport:{width,height},hasTouch:touch,isMobile:touch,ignoreHTTPSErrors:true});
  const errors=[];
  page.on('pageerror',error=>errors.push(error.message));
  page.setDefaultTimeout(6000);
  const capture=async name=>{
    if (output) await page.screenshot({path:output+'/rn-'+width+'-'+name+'.png',animations:'disabled'});
  };
  const click=locator=>touch?locator.tap():locator.click();
  const menu=async name=>{
    if (!await button(page,name).isVisible()) await click(button(page,'菜单'));
    await click(button(page,name));
  };
  const color=page.getByRole('textbox',{name:'底色',exact:true});
  const background=async()=>{
    await menu('背景');
    await color.waitFor();
  };
  const apply=async()=>{
    await click(button(page,'应用背景'));
    await color.waitFor({state:'hidden'});
  };
  const waitPaper=async hex=>{
    await page.waitForFunction(expected=>{
      const canvas=[...document.querySelectorAll('[data-testid="canvas-workspace"] canvas')]
        .find(node=>!node.closest('[inert]'));
      if (!canvas?.width) return false;
      const context=document.createElement('canvas').getContext('2d');
      context.drawImage(canvas,canvas.width/2,canvas.height/2,1,1,0,0,1,1);
      const pixel=context.getImageData(0,0,1,1).data;
      return pixel[3]===255 && [0,1,2].every(i=>Math.abs(pixel[i]-parseInt(expected.slice(1+2*i,3+2*i),16))<=1);
    },hex);
  };
  const theme=async (expected,toggle=false)=>{
    await menu('设置');
    const settings=page.getByTestId('demo-settings');
    await click(button(settings,'外观'));
    const control=settings.getByRole('switch',{name:'深色模式'});
    assert.equal(await control.getAttribute('aria-checked'), String(expected==='dark'));
    if (toggle) {
      await click(control);
      await settings.locator('[role=switch][aria-label="深色模式"][aria-checked="'+String(expected!=='dark')+'"]').waitFor();
    }
    await click(button(settings,'关闭设置'));
  };
  try {
    await page.goto(url);
    await waitPaper('#ffffff');
    await background();
    await click(button(page.getByTestId('paper-swatches'),'黑色'));
    assert.equal(await color.inputValue(),'#000000');
    await click(button(page,'取消更改'));
    await waitPaper('#ffffff');
    await background();
    await click(button(page.getByTestId('paper-swatches'),'深蓝'));
    await capture('draft');
    await apply();
    await waitPaper('#13274d');
    await theme('dark');
    await click(button(page,'撤销'));
    await waitPaper('#ffffff');
    await theme('light');
    await click(button(page,'重做'));
    await waitPaper('#13274d');
    await theme('dark',true);
    await waitPaper('#b2c6ec');
    await theme('light',true);
    await waitPaper('#13274d');
    const pen=button(page.getByTestId('demo-brush-tools'),'圆头笔');
    await click(pen);
    const palette=page.getByTestId('pen-colors');
    if (!await palette.isVisible()) await click(pen);
    await click(button(palette,'画笔颜色 · 白'));
    await page.keyboard.press('Escape');
    await page.mouse.move(width/4,height/2);
    await page.mouse.down();
    await page.mouse.move(3*width/4,height/2,{steps:12});
    await page.mouse.up();
    await waitPaper('#ffffff');
    await theme('dark',true);
    await waitPaper('#000000');
    await theme('light',true);
    await waitPaper('#ffffff');
    await click(button(page,'撤销'));
    await waitPaper('#13274d');
    for (const [hex,expected] of [['#ffff00','light'],['#0000ff','dark'],['#7f7f7f','dark'],['#808080','light']]) {
      await background();
      await color.fill(hex);
      await apply();
      await waitPaper(hex);
      await theme(expected);
    }
    await background();
    await click(button(page,'方格线'));
    await color.fill('#13274d');
    await page.getByRole('textbox',{name:'点线颜色'}).fill('#aabbcc');
    await apply();
    await theme('dark');
    await background();
    assert.equal(await color.inputValue(),'#13274d');
    assert.equal(await page.getByRole('textbox',{name:'点线颜色'}).inputValue(),'#aabbcc');
    await capture('dark');
    await click(button(page,'取消更改'));
    if (!touch) {
      await click(button(page,'菜单'));
      await click(button(page,'重命名画板（无名称）'));
      await page.getByRole('textbox',{name:'画板名称'}).fill('深蓝画板');
      await click(button(page,'保存名称'));
      await menu('新建画板');
      await click(button(page,'创建'));
      await button(page,'重命名画板（无名称）').waitFor();
      await background();
      await click(button(page.getByTestId('paper-swatches'),'白色'));
      await apply();
      await waitPaper('#ffffff');
      await theme('light');
      await click(button(page,'返回画板列表'));
      await click(button(page,'深蓝画板'));
      await theme('dark');
      await background();
      assert.equal(await color.inputValue(),'#13274d');
    }
    assert.deepEqual(errors,[]);
    console.log('RN Web',width,height,touch?'touch':'mouse','PASS');
  } catch(error) {
    await capture('failed');
    console.error(errors, await page.getByRole('button').evaluateAll(ns=>ns.map(n=>n.ariaLabel).slice(-24)));
    throw error;
  } finally {await page.close();}
}
try {
  await verify(1280,820,false);
  await verify(390,844,true);
} finally {await browser.close();}

// Run against the staged Web + React Native Web Demo, in fresh browser contexts.
import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';

const origin=process.argv[2];
if (!origin) throw Error('Pass a staged Demo URL');
const browser=await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
const initial=['圆头笔','马克笔','钢笔','蜡笔','粉笔','铅笔','水彩笔','激光笔'];

async function verify(rn,mobile){
  const page=await browser.newPage({viewport:mobile?{width:390,height:780}:{width:1280,height:760},
    isMobile:mobile,hasTouch:mobile,ignoreHTTPSErrors:true});
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  try {
    await page.goto(new URL(rn?'rn-web.html':'example.html',origin).href);
    const dock=rn?page.getByTestId('demo-brush-tools'):page.locator('#brush-tools');
    const tool=name=>dock.getByRole('button',{name,exact:true});
    const pens=dock.locator(rn?'[data-testid^="rack-"]':'.hd-pen-track button');
    const order=()=>pens.evaluateAll(nodes=>nodes.map(n=>n.getAttribute('aria-label')));
    await tool('圆头笔').waitFor();
    await page.waitForFunction(()=>!document.querySelector('#board-chrome[inert]'));
    assert.deepEqual(await order(),initial);
    const first=await pens.first().boundingBox();
    const fixed=await tool('橡皮擦').boundingBox();
    const x=i=>first.x+first.width*(i+.5), y=first.y+40;
    const session=await page.context().newCDPSession(page);
    const touch=(type,i)=>session.send('Input.dispatchTouchEvent',{
      type,touchPoints:i===undefined?[]:[{x:x(i),y}],
    });
    async function drag(a,b,{hold=true,cancel=false,edge=false}={}){
      if(mobile) await touch('touchStart',a);
      else {await page.mouse.move(x(a),y);await page.mouse.down()}
      if(hold) await page.waitForTimeout(420);
      if(mobile) await touch('touchMove',b);
      else await page.mouse.move(x(b),y,{steps:5});
      // Hold against the clipped right edge to traverse offscreen pens.
      await page.waitForTimeout(edge?950:90);
      if(mobile) await touch(cancel?'touchCancel':'touchEnd');
      else {if(cancel)await page.keyboard.press('Escape');await page.mouse.up()}
      await page.waitForTimeout(300);
    }
    await drag(0,2);
    const moved=[initial[1],initial[2],initial[0],...initial.slice(3)];
    assert.deepEqual(await order(),moved);
    assert.equal(await tool('圆头笔').getAttribute('aria-pressed'),'true');
    await page.reload();
    await tool('圆头笔').waitFor();
    assert.deepEqual(await order(),moved);
    await drag(1,3,{cancel:true});
    assert.deepEqual(await order(),moved);
    await drag(2,3.92,{edge:true});
    const end=[...initial.slice(1),initial[0]];
    assert.deepEqual(await order(),end);
    await drag(.8,3.88,{hold:false});
    assert.deepEqual(await order(),end);
    assert.equal((await tool('橡皮擦').boundingBox()).x,fixed.x);
    await tool('橡皮擦').click();
    await tool('橡皮擦设置').waitFor();
    await tool('橡皮擦设置').click();
    assert.deepEqual(await order(),end);
    assert.deepEqual(errors,[]);
    console.log(rn?'RN Web':'Web',mobile?'touch':'mouse','PASS');
  } finally {await page.close()}
}
try {
  for (const rn of [false,true]) for (const mobile of [false,true]) await verify(rn,mobile);
} finally {await browser.close()}

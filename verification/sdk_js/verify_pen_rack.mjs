// Run against the staged Web + React Native Web Demo, in fresh browser contexts.
import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';
import {DEMO_BRUSH_NIBS} from '../../demos/shared/demo-controls.mjs';

const origin=process.argv[2];
if (!origin) throw Error('Pass a staged Demo URL');
const browser=await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
const initial=['圆头笔','马克笔','钢笔','蜡笔','橡皮擦','粉笔','铅笔','水彩笔','激光笔'];

async function verify(rn,mobile,split=false){
  const page=await browser.newPage({viewport:mobile?{width:390,height:780}:{width:1280,height:760},
    isMobile:mobile,hasTouch:mobile,ignoreHTTPSErrors:true});
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  try {
    const url=new URL(rn?'rn-web.html':'example.html',origin);
    if(split)url.searchParams.set('layout','split');
    await page.goto(url.href);
    const dock=rn?page.getByTestId('demo-brush-tools'):page.locator('#brush-tools');
    const tool=name=>dock.getByRole('button',{name,exact:true});
    const pens=dock.locator(rn?'[data-testid^="rack-"]':'.hd-pen-track button');
    const order=()=>pens.evaluateAll(nodes=>nodes.map(n=>n.getAttribute('aria-label')));
    const penToggle=page.locator('#pen-toggle');
    const expectNib=async (id,label)=>{
      const nib=penToggle.locator('.nib-icon');
      await page.locator('#pen-toggle[data-icon="nib:'+id+'"]').waitFor({timeout:4000});
      assert.equal(await nib.count(),1);
      assert.equal(await nib.locator('path').last().getAttribute('d'),DEMO_BRUSH_NIBS[id][1]);
      assert.equal(await nib.locator('g[transform="rotate(-45 12 12)"]').count(),id==='eraser'?0:1);
      assert.equal(await penToggle.getAttribute('aria-description'),label);
      assert.equal(await penToggle.locator('svg').count(),1);
      assert.equal(await penToggle.locator('.chrome-chevron').count(),0);
    };
    const checkColors=async()=>{
      const group=rn?page.getByTestId('pen-colors'):page.locator('#shared-colors');
      await group.waitFor();
      const buttons=group.getByRole('button');
      const choices=await buttons.evaluateAll(nodes=>nodes.map(b=>[b.ariaLabel,b.getBoundingClientRect().top]));
      assert.deepEqual(choices.map(([name])=>name.replace('画笔颜色 · ','')),['黑','蓝','绿','黄','红','自定义画笔颜色']);
      assert.equal(new Set(choices.map(([,y])=>y)).size,1);
      return buttons;
    };
    const start=async()=>{
      await page.waitForFunction(()=>!document.querySelector('#board-chrome[inert]'));
      if(split){
        await penToggle.waitFor();
        assert.equal(await penToggle.getAttribute('aria-expanded'),'false');
        assert.equal(await penToggle.getAttribute('aria-pressed'),'false');
        assert(!await dock.isVisible());
        await penToggle.click();
        await dock.waitFor();
        assert.equal(await penToggle.getAttribute('aria-expanded'),'true');
        await expectNib('round','圆头笔');
      } else await tool('圆头笔').waitFor();
    };
    await start();
    assert.deepEqual(await order(),initial);
    if (!rn) {
      const primary=page.locator(split || !mobile ? '#drawing-tools' : '#narrow-primary');
      if(!split){
        assert.equal(await penToggle.count(),0);
        assert(await primary.locator('#brush-tools').isVisible());
        assert((await primary.boundingBox()).y>page.viewportSize().height*.75);
      }
      const labels=await primary.locator(':scope > button:visible, #narrow-cursors > button:visible').evaluateAll(buttons=>buttons.map(b=>b.getAttribute('aria-label')));
      assert.deepEqual(labels.slice(0,2),['平移','点选']);
      assert(!labels.includes('文字') && labels.includes('图形') && labels.includes('便签'));
      const more=page.locator(mobile&&!split?'#narrow-more':'#insert-toggle');
      const commands=page.locator('#insert-commands');
      await more.click();
      await commands.waitFor();
      assert.deepEqual(await commands.locator('button').allTextContents(),['Comment','Table','Section','Text','Insert']);
      const bounds=await page.locator('#insert-tools').boundingBox();
      const toolbar=await primary.boundingBox();
      assert(split ? bounds.y>=toolbar.y+toolbar.height : bounds.y+bounds.height<=toolbar.y);
      assert.equal(await more.getAttribute('aria-expanded'),'true');
      assert.equal(await more.evaluate(b=>getComputedStyle(b).backgroundColor),'rgb(94, 106, 210)');
      await page.locator('#insert-files').click();
      await page.locator('#image-import').waitFor();
      await page.keyboard.press('Escape');
      await commands.waitFor();
      await more.click();
      await commands.waitFor({state:'hidden'});
      assert.equal(await more.getAttribute('aria-expanded'),'false');
      await more.press('ArrowUp');
      await page.locator('#insert-files:focus').waitFor();
      await page.keyboard.press('ArrowUp');
      await commands.locator('[data-tool="tool:4"]:focus').waitFor();
      await page.keyboard.press('Escape');
      assert(await more.evaluate(control=>control===document.activeElement));
      await more.click();
      await commands.locator('[data-tool="tool:4"]').click();
      await commands.locator('[data-tool="tool:4"][aria-pressed=true]').waitFor({state:'attached'});
      await commands.waitFor({state:'hidden'});
      await page.locator('#sticky-tool').click();
      await page.locator('#sticky-tool[aria-pressed=true]').waitFor();
      if(!split) await tool('圆头笔').click();
      if(split) { await penToggle.click(); await dock.waitFor(); }
      assert.equal(await page.locator('#brush-settings-toggle').count(),0);
      if (!mobile && !split) {
        const bottom=async selector=>page.locator(selector).evaluate(el=>el.getBoundingClientRect().bottom);
        for (const bar of ['#navigation-tools','#page-navigation']) {
          assert(Math.abs(await bottom(bar)-await bottom('#drawing-tools'))<1);
        }
      }
    }
    if(split){
      const {width,height}=page.viewportSize();
      const primary=await page.locator('#drawing-tools').boundingBox();
      const shelf=await dock.boundingBox();
      assert(primary.y<height/6 && shelf.y>height*3/4);
      for(const bar of [primary,shelf])assert(Math.abs(bar.x+bar.width/2-width/2)<1);
      const nav=page.locator(mobile?'#compact-view':'#navigation-tools');
      const history=nav.locator('#history-tools');
      const before=await history.boundingBox();
      assert(before && before.x<shelf.x+shelf.width && before.y>height*.75);
      assert.equal(await page.locator('#drawing-tools > button:visible').count(),6);
      await tool('马克笔').click();
      await penToggle.click();
      await dock.waitFor({state:'hidden'});
      assert.deepEqual(await history.boundingBox(),before);
      assert.equal(await penToggle.getAttribute('aria-pressed'),'true');
      await expectNib('marker','马克笔');
      await penToggle.click();
      await dock.waitFor();
      assert.equal(await tool('马克笔').getAttribute('aria-pressed'),'true');
      for(const [trigger,panel] of [['#shape-tool','#tool-options-row'],['#insert-toggle','#insert-tools']]){
        await page.locator(trigger).click();
        const menu=page.locator(mobile && trigger==='#shape-tool'?'#narrow-sheet':panel);
        await menu.waitFor();
        const box=await menu.boundingBox();
        assert(box.y>primary.y+primary.height && box.y+box.height<shelf.y);
        assert(!await dock.isVisible());
        await page.keyboard.press('Escape');
        await penToggle.click();
        await dock.waitFor();
      }
      await tool('圆头笔').click();
    }
    const ink=label=>tool(label).evaluate(n=>n.style.getPropertyValue('--pen-ink').toLowerCase());
    let chosen;
    if (!rn) {
      await tool('圆头笔').click();
      const menu=page.locator('#brush-settings-panel[data-scope=pen]');
      await menu.waitFor();
      const box=await menu.boundingBox();
      assert(box.y+box.height<(await dock.boundingBox()).y);
      assert(await menu.locator('.brush-width-choices:visible').isVisible());
      await checkColors();
      const other=await ink('马克笔');
      const swatch=menu.locator('#shared-colors button:not(.quick-custom):not([aria-pressed=true])').nth(3);
      chosen=await swatch.evaluate(n=>n.style.getPropertyValue('--paint'));
      await swatch.click();
      await page.waitForTimeout(180);
      assert.equal(await ink('圆头笔'),chosen);
      await tool('马克笔').click();
      assert.equal(await ink('马克笔'),other);
      assert.equal(await ink('圆头笔'),chosen);
      await tool('圆头笔').click();
    } else {
      await tool('圆头笔').click();
      const colors=await checkColors();
      await colors.nth(1).click();
      await page.getByTestId('pen-colors').locator('[aria-pressed=true]').waitFor({timeout:3000});
      assert.equal(await colors.nth(1).getAttribute('aria-pressed'),'true');
      await tool('圆头笔').click();
    }
    const first=await pens.first().boundingBox();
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
    await start();
    if(!rn)assert.equal(await ink('圆头笔'),chosen);
    assert.deepEqual(await order(),moved);
    await drag(1,3,{cancel:true});
    assert.deepEqual(await order(),moved);
    await drag(2,3.92,{edge:true});
    const end=[...initial.slice(1),initial[0]];
    assert.deepEqual(await order(),end);
    await drag(.8,3.88,{hold:false});
    assert.deepEqual(await order(),end);
    const eraser=tool('橡皮擦');
    await eraser.press('Enter');
    await page.waitForTimeout(350);
    const eraserMenu=rn?page.getByTestId('eraser-parameters'):page.locator('#eraser-parameters');
    assert(!await eraserMenu.isVisible());
    await eraser.click();
    await eraserMenu.waitFor();
    await eraser.click();
    await eraserMenu.waitFor({state:'hidden'});
    await eraser.press('Alt+ArrowRight');
    const sorted=end.slice();
    sorted.splice(4,0,...sorted.splice(3,1));
    assert.deepEqual(await order(),sorted);
    await eraser.press('Alt+ArrowLeft');
    if(split){
      await expectNib('eraser','橡皮擦');
      await page.locator('#drawing-tools [data-tool="tool:1"]').click();
      await dock.waitFor({state:'hidden'});
      await penToggle.click();
      await dock.waitFor();
      // Exercise every preset after reordering. A moved pen keeps its own nib.
      const ids=['round','marker','fountain','crayon','eraser','chalk','pencil','watercolor','laser'];
      const inks=()=>pens.evaluateAll(nodes=>nodes.map(n=>n.style.getPropertyValue('--pen-ink').toLowerCase()));
      const originalInks=await inks();
      for (const label of end.filter(name=>name!=='橡皮擦')) {
        await tool(label).press('Enter');
        await expectNib(ids[initial.indexOf(label)],label);
        assert.deepEqual(await inks(),originalInks);
        await tool(label).press('Enter');
        const widths=page.locator('.brush-width-choices:visible');
        await widths.waitFor();
        assert.deepEqual(await widths.locator('path').evaluateAll(nodes=>nodes.map(n=>n.getAttribute('d'))),Array(5).fill('M6 11H34'));
        assert.equal(await widths.locator('[aria-pressed=true]').count(),1);
        assert(!(await page.locator('#brush-settings-panel').innerText()).includes(label));
        await page.keyboard.press('Escape');
      }
    }
    assert.deepEqual(await order(),end);
    if(!rn && !split && !mobile){
      await page.evaluate(()=>localStorage.setItem('axiom.demo.pen-order.v1',JSON.stringify(['1','0','2','5','4','3','6','7'])));
      await page.reload();
      await start();
      assert.deepEqual(await order(),[initial[1],initial[0],...initial.slice(2)]);
      // Press the visible left half of the fifth slot and drag it to the second.
      await drag(3.77,1);
      const saved=[initial[1],'橡皮擦',initial[0],initial[2],initial[3],...initial.slice(5)];
      assert.deepEqual(await order(),saved);
      await page.reload();
      await start();
      assert.deepEqual(await order(),saved);
    }
    assert.deepEqual(errors,[]);
    console.log(rn?'RN Web':split?'Web split':'Web',mobile?'touch':'mouse','PASS');
  } finally {await page.close()}
}
try {
  for (const mobile of [false,true]) await verify(false,mobile,true);
  for (const rn of [false,true]) for (const mobile of [false,true]) await verify(rn,mobile);
} finally {await browser.close()}

// Run against the staged HTTPS origin containing example.html and rn-web.html.
import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';
import {DEMO_BRUSHES, DEMO_BRUSH_NIBS, demoBrushCursor} from '../../demos/shared/demo-controls.mjs';

const origin = process.argv[2];
if (!origin) throw new Error('Pass the Web Demo origin');
const browser = await chromium.launch({
  executablePath: process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args: ['--no-proxy-server','--enable-unsafe-swiftshader'],
});
try {
  for (const rn of [false,true]) for (const mode of ['light','dark']) {
    const page = await browser.newPage({viewport:{width:1350,height:850},ignoreHTTPSErrors:true});
    page.setDefaultTimeout(8500);
    await page.addInitScript(theme=>{
      localStorage.setItem('axiom.demo.appearance',theme);
      localStorage.setItem('axiom.demo.theme',JSON.stringify(theme));
    },mode);
    const errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    const button = name=>page.getByRole('button',{name,exact:true});
    const brush = ({label,profileId})=>rn ? button(label).last() : page.locator('#ink-options [data-brush="'+profileId+'"]');
    const pointer = ()=>getComputedStyle(document.elementFromPoint(500,390)).cursor;
    const canvasCursor = ()=>page.evaluate(pointer);
    const waitForBrush = async id=>{
      const path=DEMO_BRUSH_NIBS[id][1];
      await page.waitForFunction(outline=>decodeURIComponent(getComputedStyle(
        document.elementFromPoint(500,390)).cursor).includes(outline),path);
      const cursor=await canvasCursor();
      const match=/^url\("data:image\/svg\+xml,([^"]+)"\) (\d+) (\d+), (crosshair|default)$/.exec(cursor);
      assert(match,id);
      const svg=decodeURIComponent(match[1]);
      const {hotX,hotY}=demoBrushCursor(id);
      assert.deepEqual(match.slice(2,4).map(Number),[hotX,hotY]);
      assert.equal(match[4],id==='eraser'?'default':'crosshair');
      assert(svg.includes('rotate(-135)'));
      assert(svg.includes('stroke="'+(mode==='light'?'#161922':'#ffffff')+'" stroke-width="1.25"'));
      if (id==='eraser') assert.doesNotMatch(svg,/null|undefined/);
      else assert(svg.includes(DEMO_BRUSH_NIBS[id][0]));
      const alpha=await page.evaluate(async({svg,hotX,hotY})=>{
        const image=new Image();
        image.src='data:image/svg+xml,'+encodeURIComponent(svg);
        await image.decode();
        const ctx=document.createElement('canvas').getContext('2d');
        ctx.drawImage(image,0,0);
        return ctx.getImageData(hotX,hotY,1,1).data[3];
      },{svg,hotX,hotY});
      assert(alpha>0,id+' hotspot must land on the nib');
      return cursor;
    };
    await page.goto(new URL(rn?'/rn-web.html':'/example.html',origin).href);
    const openTray = async () => {
      if (!await button('切换橡皮擦').isVisible()) await button('画笔').click();
      await button('切换橡皮擦').waitFor();
    };
    await button('画笔').waitFor();
    assert.equal(await button('切换橡皮擦').isVisible(),false);
    await page.waitForFunction(()=>document.elementFromPoint(500,390)?.tagName==='CANVAS' &&
      getComputedStyle(document.elementFromPoint(500,390)).cursor.includes('crosshair'));
    for(const pen of DEMO_BRUSHES){
      await openTray();
      const tool=brush(pen);
      await tool.click();
      assert.doesNotMatch(await tool.evaluate(el=>getComputedStyle(el).cursor),/data:image/);
      await page.mouse.move(500,390);
      const cursor=await waitForBrush(pen.id);
      await page.mouse.down();
      await page.mouse.move(574,405,{steps:6});
      assert.equal(await canvasCursor(),cursor);
      await page.mouse.up();
    }
    await openTray();
    await brush(DEMO_BRUSHES[0]).click();
    const initial=await waitForBrush('round');
    await button('画笔颜色').click();
    await page.getByRole('button',{name:/^(画笔颜色 · )?(朱红|红)$/}).first().click();
    await page.waitForFunction(old=>getComputedStyle(document.elementFromPoint(500,390)).cursor!==old,initial);
    const colored=await waitForBrush('round');
    assert.notEqual(colored,initial);
    await openTray();
    await button('切换橡皮擦').click();
    const eraser=await waitForBrush('eraser');
    for (const label of ['局部擦除','整个对象']) {
      await button(label).click();
      assert.equal(await waitForBrush('eraser'),eraser);
    }
    await page.mouse.move(500,390);
    await page.mouse.down();
    await page.mouse.move(574,405,{steps:6});
    assert.equal(await canvasCursor(),eraser);
    await page.mouse.up();
    for(const name of ['点选','平移']){
      await button(name).click();
      await page.mouse.move(500,390);
      assert.notEqual(await canvasCursor(),eraser);
      assert.doesNotMatch(await canvasCursor(),/crosshair/);
    }
    await openTray();
    await brush(DEMO_BRUSHES[0]).click();
    assert.equal(await waitForBrush('round'),colored);
    assert.deepEqual(errors,[]);
    console.log(rn?'RN Web':'Web',mode,'PASS: eight nibs, both eraser modes, hotspot pixels, drawing, color and tool switches');
    await page.close();
  }
} finally {await browser.close()}

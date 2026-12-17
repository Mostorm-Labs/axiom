// Public SDK reads confirm real point and marquee gestures in both Web shells.
import assert from 'node:assert/strict';
import {chromium} from '../node_modules/playwright/index.mjs';
import fs from 'node:fs/promises';
import path from 'node:path';

const [origin, output] = process.argv.slice(2);
if (!origin) throw Error('Pass the staged Demo origin and optional screenshot directory');
if (output) await fs.mkdir(output,{recursive:true});
const browser=await chromium.launch({
  executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader'],
});
async function verify(rn,phone,brushes=false){
  const name=(rn?'rn':'web')+(brushes?'-brushes':phone?'-compact':'-desktop');
  const page=await browser.newPage({viewport:phone?{width:390,height:844}:{width:1280,height:900},
    isMobile:phone,hasTouch:phone,ignoreHTTPSErrors:true});
  page.setDefaultTimeout(8000);
  const errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  const url=new URL(rn?'/rn-web.html':'/example.html',origin).href;
  const read=()=>page.evaluate(()=>window.demo.readState());
  async function wait(check){
    const end=Date.now()+6000;
    let state;
    do{
      state=await read();
      if(!state.activeContacts && check(state))return state;
      await page.waitForTimeout(40);
    }while(Date.now()<end);
    assert.fail(check+' '+JSON.stringify({tool:state.tool,mode:state.selectionMode,objects:state.objects,selected:state.selected}));
  }
  const button=label=>page.getByRole('button',{name:label,exact:true});
  async function drag(x,y,u,v,capture){
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(u,v,{steps:14});
    if(output&&capture)await page.screenshot({path:path.join(output,name+'-drag.png')});
    await page.mouse.up();
  }
  async function hoverAt(x,y){
    await page.mouse.move(x,y);
    return page.evaluate(([x,y])=>getComputedStyle(document.elementFromPoint(x,y)).cursor,[x,y]);
  }
  async function checkCursors([l,t,r,b]){
    const urls=new Set();
    for(const [x,y,sx,sy] of [[l,t,-1,-1],[r,t,1,-1],[l,b,-1,1],[r,b,1,1]]){
      const size=await hoverAt(x,y);
      assert.equal(size,sx===sy?'nwse-resize':'nesw-resize','resize at '+[x,y]+' was '+size);
      const turn=await hoverAt(x+sx*16,y+sy*16);
      assert.match(turn,/url\(.*svg.*16 16, default/,'rotation at '+[x,y]+' was '+turn);
      urls.add(turn);
      assert.doesNotMatch(await hoverAt(x+sx*31,y+sy*31),/16 16, default|resize/);
    }
    assert.equal(urls.size,4);
    assert.doesNotMatch(await hoverAt((l+r)/2,t-32),/16 16, default|resize/);
    assert.doesNotMatch(await hoverAt((l+r)/2,(t+b)/2),/16 16, default|resize/);
  }
  try{
    if(rn){
      const sdk=new URL('/axiom.mjs',origin).href;
      await page.route(sdk,route=>route.fulfill({contentType:'text/javascript',body:`
        import {createController as create} from './point-original.mjs';
        export * from './point-original.mjs';
        export async function createController(options){return window.demo=await create(options)}`}));
      await page.route(new URL('/point-original.mjs',origin).href,async route=>
        route.fulfill({response:await route.fetch({url:sdk})}));
    }else{
      await page.route(url,async route=>{
        const response=await route.fetch();
        const html=(await response.text()).replace('sdk = await openDemoRuntime(','sdk = window.demo = await openDemoRuntime(');
        await route.fulfill({response,body:html});
      });
    }
    await page.goto(url);
    if(!rn)await page.locator('#tools[aria-busy="false"]').waitFor();
    await page.waitForFunction(()=>!!window.demo);
    await wait(s=>s.surface.available);
    if(rn) {
      const pen=phone?page.getByRole('button',{name:/^选择画笔/}):button('画笔');
      await pen.waitFor();
      await page.waitForFunction(()=>!!document.querySelector('[aria-label="画笔"]:not([aria-disabled="true"]),[aria-label^="选择画笔"]:not([aria-disabled="true"])'));
    }
    if(brushes){
      // Draw foreground pigment across empty canvas, a shape and ordinary ink.
      await button('图形').click();
      await wait(s=>s.creationMode && s.shape===0);
      await drag(460,350,580,690);
      const shape=(await wait(s=>s.objects===1 && s.selected.length===1)).primary;
      const drawBrush=async(label,y,count)=>{
        if(!await button('切换橡皮擦').isVisible())await button('画笔').click();
        await button(label).last().click();
        await wait(s=>s.tool===0 && !s.creationMode);
        await drag(150,y,555,y);
        await wait(s=>s.objects===count && !s.pending?.intents.length);
      };
      const pens=['Pen','Marker','钢笔','铅笔','粉笔','蜡笔','水彩笔'];
      for(const [i,label] of pens.entries())await drawBrush(label,150+i*80,i+2);
      await drawBrush('粉笔',150,9); // A second layer over the round pen.
      await button('点选').click();
      const start=await wait(s=>s.tool===1 && s.selectionMode===0);
      const ordinary=[];
      for(const y of [150,230,310]){
        await page.mouse.click(800,670);
        await wait(s=>!s.selected.length);
        await page.mouse.click(340,y);
        ordinary.push((await wait(s=>s.selected.length===1)).primary);
      }
      assert.equal(new Set(ordinary).size,3);
      for(const y of [390,470,550,630]){
        await page.mouse.click(340,y);
        await wait(s=>!s.selected.length);
        await page.mouse.click(520,y);
        await wait(s=>s.primary===shape && s.selected.length===1);
      }
      // The texture-only area clears the prior selection. A mixed marquee
      // includes exactly the three ordinary strokes plus the rectangle.
      await drag(90,356,425,710);
      await wait(s=>!s.selected.length);
      await drag(90,95,605,730);
      const mixed=await wait(s=>s.selected.length===4);
      assert.deepEqual(new Set(mixed.selected),new Set([...ordinary,shape]));
      assert.equal(mixed.generation,start.generation);
      await page.mouse.click(800,670);
      await wait(s=>!s.selected.length);
      // Object erasure still removes all four textured strokes.
      await button('画笔').click();
      await button('切换橡皮擦').click();
      await wait(s=>s.tool===2 && s.eraserMode===1);
      await drag(300,365,300,665);
      await wait(s=>s.objects===5);
      assert.deepEqual(errors,[]);
      console.log(name,'PASS');
      return;
    }
    const shapes=async()=>{
      if(phone)await button('更多工具').click();
      await button('图形').click();
      await button('矩形').waitFor();
    };
    for(const x of [75,220]){
      await shapes();
      await wait(s=>s.creationMode && s.shape===0);
      await drag(x,245,x+82,325);
      await wait(s=>s.objects===(x===75?1:2));
    }
    const before=await read();
    await page.evaluate(()=>window.demo.selectTool('hand'));
    if(phone)await button('更多工具').click();
    const point=button('点选');
    await point.waitFor();
    assert.equal(await point.count(),1);
    assert.equal(await point.getAttribute('aria-expanded'),null);
    await point.click();
    await wait(s=>s.tool===1 && s.selectionMode===0);
    assert.equal(await page.locator('#selection-parameters, #narrow-select, [data-selection]').count(),0);
    assert.equal(await page.getByRole('button',{name:/^(套索|框选|选择方式)$/}).count(),0);
    await page.mouse.click(45,450);
    await wait(s=>!s.selected.length);
    await page.mouse.click(112,285);
    const one=await wait(s=>s.selected.length===1);
    if(!phone)await checkCursors([72,242,160,328]);
    await drag(39,115,340,392,true);
    const both=await wait(s=>s.selected.length===2);
    assert(both.selected.includes(one.primary));
    assert.equal(both.generation,before.generation);
    assert.equal(both.selectionMode,0);
    assert.equal(both.tool,1);
    await button('组合').waitFor();
    await page.waitForTimeout(120);
    if(output)await page.screenshot({path:path.join(output,name+'-selected.png')});
    await page.mouse.click(39,476);
    await wait(s=>!s.selected.length);
    await drag(331,375,41,199);
    await wait(s=>s.selected.length===2);
    const box=()=>page.evaluate(async()=>{
      const {camera:c}=await window.demo.readState();
      return (await window.demo.readSelection()).bounds.map((p,i)=>p*c.scale+(i%2?c.y:c.x));
    });
    function closeTo(actual,expected,tolerance=1.25){
      actual.forEach((v,i)=>assert(Math.abs(v-expected[i])<tolerance,
        JSON.stringify({actual,expected})));
    }
    const changed=async (from,count=2)=>wait(s=>s.generation!==from.generation &&
      s.selected.length===count&&!s.pending?.intents.length);
    async function rotateAndUndo(state,count){
      const b=await box();
      await checkCursors(b);
      const x=b[2]+16,y=b[3]+16,cx=(b[0]+b[2])/2,cy=(b[1]+b[3])/2;
      // A quarter turn around the selection center exchanges width and height.
      await drag(x,y,cx-(y-cy),cy+x-cx);
      const rotated=await changed(state,count);
      await button(count===2?'组合':'取消组合').waitFor();
      await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
      const result=await box();
      closeTo([result[2]-result[0],result[3]-result[1]],[b[3]-b[1],b[2]-b[0]],3);
      await checkCursors(result);
      if(output)await page.screenshot({path:path.join(output,name+'-rotated-'+count+'.png')});
      await page.evaluate(()=>window.demo.undo());
      const restored=await changed(rotated,count);
      closeTo(await box(),b);
      return restored;
    }
    async function checkGroupExit(){
      const inspect=()=>page.evaluate(()=>window.demo.readSelection());
      const group=await inspect(), [l,t,r,b]=await box();
      const contact=(x,y)=>phone?page.touchscreen.tap(x,y):page.mouse.click(x,y);
      const exit=button('退出组合');
      const member=[l+(r-l)*0.15,(t+b)/2];
      if(phone){
        await button('更多工具').tap();
        await page.getByRole('button',{name:/^编辑(选区|对象)/}).tap();
      }
      await button('More actions').click();
      await button('Enter group').click();
      await wait(s=>s.selected.length===0);
      const confirm=async(count,tag)=>{
        await exit.waitFor();
        await page.evaluate(()=>new Promise(resolve=>requestAnimationFrame(()=>requestAnimationFrame(resolve))));
        const selection=await inspect();
        assert.equal(selection.count,count);
        assert.equal(selection.groupScope,group.primary);
        if(!count)assert.equal(selection.bounds,null);
        closeTo(selection.groupScopeBounds,group.bounds);
        assert.equal(await exit.count(),1);
        const rect=await exit.boundingBox();
        const view=(await read()).camera;
        const screenTop=selection.groupScopeBounds[1]*view.scale+view.y;
        assert(rect.y>0 && rect.y+rect.height<screenTop,tag+' '+JSON.stringify({rect,screenTop}));
        if(output)await page.screenshot({path:path.join(output,name+'-scope-'+tag+'.png')});
        return rect;
      };
      const entered=await confirm(0,'entered');
      await contact(...member);
      await wait(s=>s.selected.length===1);
      const picked=await confirm(1,'member');
      assert(Math.abs(entered.y-picked.y)<3);
      // Keep clear of the member’s right connector port at mid-height.
      await contact((l+r)/2,b-(b-t)*0.14);
      await wait(s=>s.selected.length===0);
      const empty=await confirm(0,'empty');
      assert(Math.abs(entered.y-empty.y)<3);
      const camera=(await read()).camera;
      await page.evaluate(()=>window.demo.panBy(0,-80));
      const panned=await wait(s=>s.camera.y!==camera.y);
      const moved=await confirm(0,'pan');
      closeTo([moved.y-entered.y],[panned.camera.y-camera.y],2);
      await page.evaluate(()=>window.demo.panBy(0,80));
      await wait(s=>s.camera.y===camera.y);
      await confirm(0,'restored');
      if(phone)await exit.tap();else await exit.click();
      await exit.waitFor({state:'hidden'});
      assert.equal((await inspect()).groupScope,null);
      assert.equal((await inspect()).groupScopeBounds,null);
      assert.equal((await inspect()).generation,group.generation);
      await contact(...member);
      await button('取消组合').waitFor();
      assert.equal((await inspect()).primary,group.primary);
    }
    if(!phone){
      const group=button('组合');
      await group.waitFor();
      assert.equal(await group.count(),1);
      const initial=await box();
      assert((await group.boundingBox()).y<initial[1]);
      let state=await rotateAndUndo(before,2);
      const moved=initial.map((v,i)=>v+(i%2?64:35));
      await drag(188,285,223,349);
      state=await changed(state);
      closeTo(await box(),moved);
      for(const [ix,iy] of [[2,3],[0,1],[2,1],[0,3]]){
        const b=await box();
        const s=ix===2?1.25:0.8;
        const x=b[2-ix],y=b[4-iy];
        const expected=b.map((v,i)=>s*v+(1-s)*(i%2?y:x));
        await drag(b[ix],b[iy],expected[ix],expected[iy]);
        state=await changed(state);
        closeTo(await box(),expected,2);
      }
      const last=await box();
      await page.evaluate(()=>window.demo.undo());
      state=await changed(state);
      assert(last[0]-(await box())[0]>25);
      await page.evaluate(()=>window.demo.redo());
      state=await changed(state);
      closeTo(await box(),last);
      await group.click();
      state=await changed(state,1);
      await button('取消组合').waitFor();
      assert.equal(await page.evaluate(async()=>(await window.demo.readSelection()).kind),9);
      state=await rotateAndUndo(state,1);
      const grouped=await box();
      const cx=(grouped[2]+grouped[0])/2,cy=(grouped[3]+grouped[1])/2;
      await drag(cx,cy,cx+20,cy+35);
      state=await changed(state,1);
      closeTo(await box(),grouped.map((v,i)=>v+(i%2?35:20)));
      const afterMove=await box();
      await drag(afterMove[2],afterMove[3],afterMove[2]+51,afterMove[3]+36);
      state=await changed(state,1);
      const big=await box();
      closeTo(big.slice(0,2),afterMove.slice(0,2));
      const sx=(big[2]-big[0])/(afterMove[2]-afterMove[0]);
      const sy=(big[3]-big[1])/(afterMove[3]-afterMove[1]);
      assert(sx>1.1 && Math.abs(sx-sy)<0.02);
      await checkGroupExit();
      await button('取消组合').click();
      await changed(state);
      await button('组合').waitFor();
    }
    await page.mouse.click(47,447);
    await wait(s=>s.selected.length===0);
    if(phone){
      const session=await page.context().newCDPSession(page);
      const touch=(type,x,y)=>session.send('Input.dispatchTouchEvent',{
        type,touchPoints:type==='touchEnd'||type==='touchCancel'?[]:[{x,y}],
      });
      await page.touchscreen.tap(112,285);
      await wait(s=>s.selected.length===1);
      await touch('touchStart',39,115);
      for(let i=1;i<=12;i++)await touch('touchMove',39+25*i,115+23*i);
      await touch('touchEnd');
      await wait(s=>s.selected.length===2 && s.generation===before.generation);
      const original=await box();
      await touch('touchStart',original[2],original[3]);
      await touch('touchMove',original[2]+45,original[3]+16);
      await touch('touchCancel');
      await wait(s=>s.selected.length===2&&!s.pending?.intents.length);
      closeTo(await box(),original);
      const touchDrag=async(x,y,dx,dy)=>{
        await touch('touchStart',x,y);
        for(let i=1;i<=12;i++)await touch('touchMove',x+dx*i/12,y+dy*i/12);
        await touch('touchEnd');
      };
      const b=await box();
      await touchDrag(188,285,12,54);
      const moved=await changed(before);
      closeTo(await box(),b.map((p,i)=>p+(i%2?54:12)));
      await touchDrag(b[2]+12,b[3]+54,45,16);
      await changed(moved);
      closeTo(await box(),[b[0]+12,b[1]+54,b[2]+57,b[3]+70],2);
      await button('组合').tap();
      await button('取消组合').waitFor();
      await wait(s=>s.selected.length===1);
      await checkGroupExit();
      await button('取消组合').tap();
      await wait(s=>s.selected.length===2);
      await button('组合').waitFor();
      await page.touchscreen.tap(47,447);
      await wait(s=>s.selected.length===0);
      await session.detach();
    }
    if(!phone){
      // Different object kinds should share the same box and world transform.
      await page.evaluate(()=>window.demo.selectShape('sticky'));
      await wait(s=>s.creationMode);
      await page.mouse.click(623,400);
      await page.waitForFunction(async()=> (await window.demo.text.read()).phase!==0);
      await page.evaluate(()=>window.demo.text.finish());
      await wait(s=>s.selected.length===1&&!s.pending?.intents.length);
      const sticky=await box();
      await page.evaluate(()=>window.demo.selectTool('ink'));
      const start=await wait(s=>s.tool===0);
      await page.mouse.move(856,331);
      await page.mouse.down();
      for(let i=0;i<=42;i++){
        const t=i*Math.PI/16;
        await page.mouse.move(856+4*i+52*Math.sin(t),406-75*Math.cos(t));
      }
      await page.mouse.up();
      await wait(s=>s.objects>start.objects&&!s.pending?.intents.length);
      await button('点选').click();
      await wait(s=>s.tool===1);
      await drag(sticky[0]-25,214,1140,695);
      let pair=await wait(s=>s.selected.length===2);
      await button('组合').waitFor();
      const b=await box();
      closeTo([b[0],b[3]],[sticky[0],sticky[3]]);
      assert(b[2]>1000);
      const expected=b.map((v,i)=>v+(i%2?30:-50));
      await drag(832,405,782,435);
      pair=await changed(pair);
      closeTo(await box(),expected);
      const scaled=expected.map((v,i)=>0.8*v+0.2*expected[i%2]);
      await drag(expected[2],expected[3],scaled[2],scaled[3]);
      pair=await changed(pair);
      closeTo(await box(),scaled,3);
      await button('组合').waitFor();
      if(output)await page.screenshot({path:path.join(output,name+'-mixed.png')});
      await button('组合').click();
      await changed(pair,1);
      await button('取消组合').waitFor();
      // A locked group keeps its outline, but advertises neither operation.
      const target=await box();
      await page.evaluate(()=>window.demo.lockSelection(true));
      await button('解锁').waitFor();
      assert.doesNotMatch(await hoverAt(target[0],target[1]),/16 16, default|resize/);
      assert.doesNotMatch(await hoverAt(target[2]+16,target[3]+16),/16 16, default|resize/);
      await page.evaluate(()=>window.demo.unlockSelection());
      await button('取消组合').waitFor();
      await checkCursors(target);
      await page.mouse.click(47,447);
      await wait(s=>s.selected.length===0);
    }
    // A submenu can change the next shape, but never consumes the first canvas drag.
    await shapes();
    await button('三角形').click();
    await wait(s=>s.creationMode && s.shape===2);
    if(phone){
      if(!rn)await page.locator('#narrow-close').click();
      await button('更多工具').click();
    }
    await button('平移').click();
    const count=(await wait(s=>s.tool===3 && !s.creationMode)).objects;
    await shapes();
    await wait(s=>s.creationMode && s.shape===2);
    if (!phone) {
      const primary=rn?page.getByTestId('demo-dock'):page.locator('#drawing-tools');
      const history=rn?page.getByTestId('demo-history'):page.locator('#history-tools');
      const menu=rn?page.getByTestId('demo-dock-panel'):page.locator('#tool-options-row');
      const [bar,actions,picker]=await Promise.all([primary,history,menu].map(node=>node.boundingBox()));
      assert(bar.x+bar.width<actions.x && bar.y>750 && picker.y+picker.height<bar.y);
      assert(Math.abs(bar.x+bar.width/2-picker.x-picker.width/2)<2,JSON.stringify({bar,picker}));
      assert.equal(await primary.getByRole('button').count(),10);
      assert.equal(await history.getByRole('button').count(),2);
      assert.match(await hoverAt(114,222),/12 12, crosshair$/);
    }
    await button('图形颜色').click();
    await button('图形颜色 · 红').click();
    await drag(86,135,210,202);
    await wait(s=>s.objects===count+1 && !s.creationMode);
    const fill=await page.evaluate(async()=> (await window.demo.appearance.read()).values.fill);
    assert(fill[0]>.8 && fill[1]<.3 && fill[2]<.3);
    if (!phone) {
      await button('More actions').click();
      const commands=rn?page.getByTestId('object-actions'):page.locator('#object-actions');
      const rows=await commands.getByRole('button').evaluateAll(items=>items.map(el=>[el.getAttribute('aria-label'),el.getBoundingClientRect().y]));
      const labels=['Copy','Duplicate','Cut','Bring to front','Send to back','Lock','Wrap in section','Delete'];
      assert.deepEqual(rows.filter(([key])=>labels.includes(key)).map(([key])=>key),labels);
      assert(rows.every(([,y],i)=>!i||y>rows[i-1][1]));
      await button('Wrap in section').click();
      await wait(s=>s.objects===count+2);
      await button('撤销').click();
      await wait(s=>s.objects===count+1);
    }
    await button('矩形').waitFor({state:'hidden'});
    const pen=phone?page.getByRole('button',{name:/^选择画笔/}):button('画笔');
    await pen.click();
    await wait(s=>s.tool===0 && !s.creationMode);
    await drag(72,112,207,151);
    await wait(s=>s.objects===count+2);
    assert.equal(await button('切换橡皮擦').isVisible(),false);
    if(phone)await button('更多工具').click();
    await button('点选').click();
    await wait(s=>s.tool===1);
    await page.getByRole('button',{name:'参数',exact:true}).first().click();
    const props=rn?page.getByTestId('demo-parameters'):page.locator('#properties');
    await props.waitFor();
    assert.equal(await props.getByRole('button',{name:/^(套索|框选|点选|选择方式)$/}).count(),0);
    assert.deepEqual(errors,[]);
    console.log(name,'PASS');
  }catch(e){
    console.error(name,errors,e.stack.slice(0,720));
    if(output)await page.screenshot({path:path.join(output,name+'-failed.png')});
    process.exitCode=1;
  }finally{await page.close()}
}
try {
  for(const rn of [false,true]){
    for(const phone of [false,true])await verify(rn,phone);
    await verify(rn,false,true);
  }
} finally {await browser.close()}

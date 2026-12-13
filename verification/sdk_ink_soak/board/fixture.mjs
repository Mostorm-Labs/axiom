// Generate the seed through public Web input and clipboard APIs, never a private codec.
import {chromium} from '../../node_modules/playwright/index.mjs';
import {writeFile} from 'node:fs/promises';

const [, , url, destination] = process.argv;
const browser = await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader']});
try {
  const page = await browser.newPage({ignoreHTTPSErrors:true, viewport:{width:960,height:740}});
  page.on('pageerror', e => console.error(e.message));
  await page.route('**/__fixture', route => route.fulfill({contentType:'text/html', body:'<body style="margin:0"><div style="position:fixed;inset:0"></div>'}));
  await page.goto(new URL('/__fixture',url).href);
  const build = await page.evaluate(async()=>{
    const {createController}=await import('./axiom.mjs');
    window.c=await createController({mount:document.querySelector('div'),permission:'localSingleUser'});
    return c.readBuildInfo();
  });
  const clip = async () => page.evaluate(async()=>{
    const {bytes,objectCount}=await c.copySelection();
    return {bytes:Array.from(bytes),objectCount};
  });
  const draw=async (x,y,xx,yy)=>{
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(xx,yy,{steps:6});
    await page.mouse.up();
    await page.waitForTimeout(85);
  };
  await page.evaluate(()=>c.selectShape('rectangle'));
  await draw(95,100,124,124);
  const single=await clip();
  if(single.objectCount!==1)throw Error('shape selection');
  await page.evaluate(async()=>{
    window.seed=(await c.copySelection()).bytes;
    for(let i=1;i<25;i++)await c.pasteObjects(seed,{offset:[(i%5)*40,Math.floor(i/5)*36]});
    await c.selectTool('select');await c.setSelectionMode('rectangle');
  });
  await draw(30,32,415,385);
  const batch=await clip();
  if(batch.objectCount!==25)throw Error('batch selection '+batch.objectCount);
  await page.evaluate(()=>c.group());
  const grouped=await clip();
  if(grouped.objectCount!==26)throw Error('group selection '+grouped.objectCount);
  await page.evaluate(async()=>{
    await c.selectTool('ink');
    const p=(await c.brushPresets()).filter(p=>p.profileId==='round-handdrawn').sort((a,b)=>b.revision-a.revision)[0];
    await c.selectBrush(p.profileId,p.revision);await c.setInk({size:4});
  });
  await page.waitForTimeout(200);
  await draw(135,388,324,471);
  await page.waitForTimeout(300);
  await page.evaluate(async()=>{await c.selectTool('select');await c.setSelectionMode('rectangle');});
  await page.mouse.click(710,510); await page.waitForTimeout(160);await draw(65,310,460,670);
  const ink=await clip();
  if(ink.objectCount!==1)throw Error('ink selection');
  await page.evaluate(()=>c.close());
  await writeFile(destination, JSON.stringify({sdk:build.sdkVersion,revision:build.sourceRevision,
    single:single.bytes,batch:batch.bytes,grouped:grouped.bytes,ink:ink.bytes}));
  console.log(build.sdkVersion,build.sourceRevision, single.bytes.length, batch.bytes.length, ink.bytes.length);
} finally {
  await browser.close();
}

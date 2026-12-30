// Exercise the public Web SDK through real browser pointer events from CDP.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const root = path.resolve(process.argv[2]);
const server = http.createServer(async (req, res) => {
  res.setHeader('Cross-Origin-Opener-Policy', 'same-origin');
  res.setHeader('Cross-Origin-Embedder-Policy', 'require-corp');
  if (req.url === '/') {
    res.setHeader('Content-Type', 'text/html');
    res.end('<meta name="viewport" content="width=device-width,initial-scale=1"><style>body{margin:0}#board{position:fixed;inset:0}</style><div id="board"></div>');
    return;
  }
  try {
    const file = path.resolve(root, '.' + new URL(req.url, 'http://localhost').pathname);
    if (!file.startsWith(root + path.sep)) throw Error('invalid path');
    res.setHeader('Content-Type', file.endsWith('.mjs') ? 'text/javascript' : file.endsWith('.wasm') ? 'application/wasm' : 'application/octet-stream');
    res.end(await fs.readFile(file));
  } catch { res.writeHead(404).end(); }
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
let browser;
try {
  browser = await chromium.launch({executablePath:process.argv[3], headless:true, args:['--enable-unsafe-swiftshader']});
  const page = await browser.newPage({viewport:{width:390,height:844}, isMobile:true, hasTouch:true});
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Emulation.setTouchEmulationEnabled', {enabled:true, maxTouchPoints:5});
  await page.goto('http://127.0.0.1:' + server.address().port);
  await page.evaluate(async () => { window.createRuntime = (await import('./axiom.mjs')).createRuntime; });
  const pt = (id,x,y) => ({id,x,y,radiusX:1,radiusY:1,force:.5});
  const send = async (type, ...touchPoints) => {
    await cdp.send('Input.dispatchTouchEvent', {type,touchPoints});
    await page.waitForTimeout(50);
  };
  const camera = () => page.evaluate(() => sdk.readState().camera);
  const near = (actual, expected, label) => assert.ok(Math.abs(actual-expected)<0.03, `${label}: ${actual} != ${expected}`);
  const sameCamera = (a,b,label) => { for (const k of ['x','y','scale']) near(a[k],b[k],label+' '+k); };
  const open = async (permission,tool) => page.evaluate(async ({permission,tool}) => {
    if (window.sdk) {
      const latest = sdk.data.status().latest;
      if (latest) sdk.data.release(latest);
      await sdk.close();
    }
    window.ops = [];
    window.sdk = await createRuntime({mount:document.querySelector('#board'), documentId:'1'.repeat(32), permission:'localSingleUser', onOperation:b=>ops.push([...b])});
    sdk.data.attach();
    window.shape = (await sdk.createShape({kind:'rectangle',bounds:{x:10,y:10,width:30,height:30}})).objectId;
    await sdk.multi.setPermission(permission);
    await sdk.selectTool(tool);
  }, {permission,tool}).then(() => page.waitForFunction(() => sdk.readState().lastCommit.presentedGeneration === sdk.readState().generation));
  const stable = () => page.evaluate(() => { const s=sdk.readState(); return {shape:sdk.readShape(shape),generation:s.generation,objects:s.objects,canUndo:s.canUndo,canRedo:s.canRedo,lastCommit:s.lastCommit,data:sdk.data.status(),ops:ops.length}; });
  for (const permission of ['contextUnavailable','localSingleUser']) {
    for (const tool of ['hand','select']) {
      for (const simultaneous of [true,false]) {
        await open(permission,tool);
        const before = await stable();
        if (simultaneous) await send('touchStart',pt(1,150,400),pt(2,240,400));
        else { await send('touchStart',pt(1,150,400)); await page.waitForTimeout(80); await send('touchStart',pt(1,150,400),pt(2,240,400)); }
        for (let i=1;i<=12;i++) {
          await send('touchMove',pt(1,150-70*i/12,400),pt(2,240+70*i/12,400));
        }
        const zoomed = await camera();
        near(zoomed.scale,230/90,`${permission} ${tool} pinch`);
        // A translated centroid should move the camera by exactly that translation.
        await send('touchMove',pt(1,100,430),pt(2,330,430));
        const moved = await camera();
        near(moved.x-zoomed.x,20,`${permission} ${tool} centroid x`);
        near(moved.y-zoomed.y,30,`${permission} ${tool} centroid y`);
        await send('touchEnd');
        assert.equal(await page.evaluate(() => visualViewport.scale),1);
        assert.deepEqual(await stable(),before,`${permission} ${tool} document/history/operations`);
      }
    }
    // Hand can immediately switch from a moving single finger to a pinch and
    // back, including after a cancelled gesture, without changing the camera at transitions.
    await open(permission,'hand');
    const before=await stable();
    await send('touchStart',pt(1,150,400));
    await send('touchMove',pt(1,170,410));
    let current=await camera(); near(current.x,20,'single finger x'); near(current.y,10,'single finger y');
    await page.waitForTimeout(300);
    await send('touchStart',pt(1,170,410),pt(2,260,410));
    sameCamera(await camera(),current,'second down');
    await send('touchMove',pt(1,150,410),pt(2,280,410));
    current=await camera(); near(current.scale,130/90,'single to pinch');
    // CDP touchEnd identifies the contact being released.
    await send('touchEnd',pt(2,280,410));
    sameCamera(await camera(),current,'second up');
    await send('touchMove',pt(1,162,417));
    let next=await camera(); near(next.x-current.x,12,'remaining finger x'); near(next.y-current.y,7,'remaining finger y');
    await send('touchStart',pt(1,162,417),pt(2,252,417));
    sameCamera(await camera(),next,'new second down');
    await send('touchCancel');
    sameCamera(await camera(),next,'cancel');
    await send('touchStart',pt(3,180,400));
    sameCamera(await camera(),next,'down after cancel');
    await send('touchMove',pt(3,187,405));
    current=await camera(); near(current.x-next.x,7,'drag after cancel x'); near(current.y-next.y,5,'drag after cancel y');
    await send('touchStart',pt(3,187,405),pt(4,277,405));
    sameCamera(await camera(),current,'second down after cancel');
    await send('touchEnd',pt(3,187,405));
    sameCamera(await camera(),current,'first up');
    await send('touchMove',pt(4,282,414));
    next=await camera(); near(next.x-current.x,5,'other remaining finger x'); near(next.y-current.y,9,'other remaining finger y');
    await send('touchEnd');
    assert.deepEqual(await stable(),before,`${permission} hand transition document/history/operations`);
    // The existing edit remains the next undoable operation, even for the
    // session that navigated while permission was unavailable.
    await page.evaluate(async () => { await sdk.multi.setPermission('localSingleUser'); await sdk.undo(); });
    assert.equal(await page.evaluate(() => sdk.readState().objects),0,'undo existing shape');
    await page.evaluate(() => sdk.redo());
    assert.equal(await page.evaluate(() => sdk.readState().objects),1,'redo existing shape');
  }
  await page.evaluate(async () => { const latest = sdk.data.status().latest; if (latest) sdk.data.release(latest); await sdk.close(); });
  console.log('Hand touch navigation and select control passed for both permissions');
} finally {
  await browser?.close();
  server.close();
}

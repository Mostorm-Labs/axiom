// Run against the installed Web SDK, using only its package root and DOM input.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import {chromium} from '../node_modules/playwright/index.mjs';

const root = path.resolve(process.argv[2]);
const server = http.createServer(async (req, res) => {
  res.setHeader('Cross-Origin-Opener-Policy','same-origin');
  res.setHeader('Cross-Origin-Embedder-Policy','require-corp');
  if (req.url === '/') {
    res.setHeader('Content-Type','text/html');
    res.end('<style>body{margin:0}#board{position:fixed;inset:0}</style><div id="board"></div>');
    return;
  }
  try {
    const file = path.resolve(root, '.' + new URL(req.url,'http://localhost').pathname);
    if (!file.startsWith(root + path.sep)) throw Error('path');
    res.setHeader('Content-Type', file.endsWith('.mjs') ? 'text/javascript' :
      file.endsWith('.wasm') ? 'application/wasm' : 'application/octet-stream');
    res.end(await fs.readFile(file));
  } catch { res.writeHead(404).end(); }
});
await new Promise(resolve => server.listen(0,'127.0.0.1',resolve));
let browser;
try {
  browser = await chromium.launch({executablePath:process.argv[3],headless:true});
  const page = await browser.newPage({viewport:{width:800,height:600},deviceScaleFactor:2});
  page.on('pageerror', console.error);
  await page.goto('http://127.0.0.1:' + server.address().port);
  await page.evaluate(async () => {
    const {createRuntime} = await import('./axiom.mjs');
    window.sdk = await createRuntime({mount:document.querySelector('#board'),
      documentId:'1'.repeat(32),permission:'localSingleUser'});
    await sdk.setPanConstraint({horizontal:false,vertical:true});
    await sdk.panBy(45,30);
  });
  const camera = () => page.evaluate(() => sdk.readState().camera);
  const drag = async (x,y,u,v) => {
    await page.mouse.move(x,y);
    await page.mouse.down();
    await page.mouse.move(u,v,{steps:10});
    await page.mouse.up();
    await page.waitForTimeout(150);
  };
  assert.deepEqual(await camera(),{x:0,y:-30,scale:1});
  await page.mouse.move(200,200);
  await page.mouse.wheel(40,30);
  await page.waitForFunction(() => sdk.readState().camera.y !== -30);
  assert.equal((await camera()).x,0);
  const before = await camera();
  await page.evaluate(() => sdk.selectTool('hand'));
  await drag(200,200,250,260);
  assert.equal((await camera()).x,0);
  assert.notEqual((await camera()).y,before.y);
  await page.evaluate(async () => {
    await sdk.zoomAt(100,150,2);
    await sdk.setCanvasBounds({width:300,height:200});
  });
  assert.deepEqual(await camera(),{x:100,y:100,scale:2});
  await page.setViewportSize({width:1000,height:700});
  await page.waitForFunction(() => sdk.readState().camera.x === 200);
  assert.deepEqual(await camera(),{x:200,y:150,scale:2});
  await page.evaluate(async () => {
    await sdk.setPanConstraint({horizontal:false,vertical:false});
    await sdk.selectTool('ink');
  });
  const count = () => page.evaluate(() => sdk.readState().objects);
  await drag(35,50,165,50);
  assert.equal(await count(),1);
  await page.evaluate(() => sdk.selectTool('objectEraser'));
  await drag(100,30,100,90);
  await page.waitForFunction(() => sdk.readState().objects === 0);
  await page.evaluate(() => sdk.selectShape('rectangle'));
  await drag(310,210,520,360);
  const bounds = () => page.evaluate(() => sdk.readSelection().bounds);
  const start = await bounds();
  await page.evaluate(() => sdk.selectTool('select'));
  await drag(415,285,495,325);
  const moved = await bounds();
  assert.ok(moved[0] > start[0] && moved[1] > start[1]);
  await page.evaluate(() => sdk.fitContent());
  const fitted = await camera();
  assert.equal(fitted.x,(1000 - 300*fitted.scale)/2);
  assert.equal(fitted.y,(700 - 200*fitted.scale)/2);
  await page.evaluate(() => sdk.close());
  console.log('Web navigation and editing passed');
} finally {
  await browser?.close();
  server.close();
}

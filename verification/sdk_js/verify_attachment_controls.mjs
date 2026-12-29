// Real browser: pass an installed SDK and an output directory.
import {stageWebConsumer} from './web_consumer_files.mjs';
import {chromium} from '../node_modules/playwright/index.mjs';
import fs from 'node:fs/promises';
import path from 'node:path';
import http from 'node:http';
import assert from 'node:assert/strict';

const sdk=path.resolve(process.argv[2]),out=path.resolve(process.argv[3]);
await fs.mkdir(out,{recursive:true});
const root=path.join(out,'demo');await stageWebConsumer(sdk,root);
await fs.writeFile(path.join(root,'ports.html'),`<!doctype html><style>body{margin:0}#board{position:fixed;inset:0}</style><div id="board"></div><script type="module">import{createRuntime}from './axiom.mjs';window.sdk=await createRuntime({mount:document.getElementById('board'),documentId:'ba740000000000000000000000000001',permission:'localSingleUser'});</script>`);
const server=http.createServer(async(req,res)=>{try{const file=path.resolve(root,'.'+new URL(req.url,'http://local').pathname);if(!file.startsWith(root+path.sep))throw Error('path');res.setHeader('Content-Type',file.endsWith('.wasm')?'application/wasm':file.endsWith('.mjs')?'text/javascript':file.endsWith('.html')?'text/html':'application/octet-stream');res.end(await fs.readFile(file));}catch{res.writeHead(404);res.end();}});
let browser;const results=[];
try {
 await new Promise(r=>server.listen(0,'127.0.0.1',r));
 browser=await chromium.launch({executablePath:process.env.CHROME||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',headless:true,args:['--enable-unsafe-swiftshader','--use-angle=swiftshader']});
 for(const dpr of [1,2]) {
  const context=await browser.newContext({viewport:{width:1400,height:1000},deviceScaleFactor:dpr});const page=await context.newPage();
  const errors=[];page.on('pageerror',e=>errors.push(String(e)));
  for(const scale of [.1,.25,1,2,3]) {
   for(let side=0;side<4;side++) {
    await page.goto(`http://127.0.0.1:${server.address().port}/ports.html`);await page.waitForFunction(()=>window.sdk);
    if(dpr===2)await page.evaluate(()=>sdk.setBackground({mode:'grid',color:[.07,.14,.11,1],patternColor:[.3,.3,.45,1]}));
    await page.evaluate(()=>sdk.selectShape('rectangle'));await page.mouse.click(580,420);
    await page.waitForFunction(()=>sdk.readState().objects===1);
    await page.evaluate(s=>sdk.zoomAt(700,500,s),scale);
    const data=await page.evaluate(()=>({camera:sdk.readState().camera,selection:sdk.readSelection()}));
    const [l,t,r,b]=data.selection.bounds,c=data.camera;
    const points=[[(l+r)/2,t], [r,(t+b)/2],[(l+r)/2,b],[l,(t+b)/2]].map(([x,y],i)=>[x*c.scale+c.x+[0,28,0,-28][i],y*c.scale+c.y+[-28,0,28,0][i]]);
    await page.mouse.move(20,20);await page.waitForTimeout(1000);
    if(side===0) {
      const png=await page.screenshot({path:path.join(out,`ports-${dpr}x-${scale}.png`)});
      const measurements=await page.evaluate(async({bytes,points,dpr})=>{const bmp=await createImageBitmap(new Blob([new Uint8Array(bytes)],{type:'image/png'}));const canvas=document.createElement('canvas');canvas.width=bmp.width;canvas.height=bmp.height;const ctx=canvas.getContext('2d');ctx.drawImage(bmp,0,0);bmp.close();return points.map(([x,y])=>{const left=Math.round((x-15)*dpr),top=Math.round((y-15)*dpr),size=30*dpr,data=ctx.getImageData(left,top,size,size).data;let minX=size,maxX=-1,minY=size,maxY=-1;for(let j=0;j<size;j++)for(let i=0;i<size;i++){const k=(j*size+i)*4;const [r,g,b]=data.slice(k,k+3);if(b>200&&b-r>35&&b-g>35&&r<210&&g<210){minX=Math.min(minX,i);maxX=Math.max(maxX,i);minY=Math.min(minY,j);maxY=Math.max(maxY,j);}}return [(maxX-minX+1)/dpr,(maxY-minY+1)/dpr];});},{bytes:[...png],points,dpr});
      for(const [w,h] of measurements){assert(w>=22&&w<=26&&h>=22&&h<=26,JSON.stringify({scale,dpr,measurements,points}));}
      const samples=async()=>{const bytes=await page.screenshot();return page.evaluate(async({bytes,points,dpr})=>{const bmp=await createImageBitmap(new Blob([new Uint8Array(bytes)],{type:'image/png'}));const canvas=document.createElement('canvas');canvas.width=bmp.width;canvas.height=bmp.height;const ctx=canvas.getContext('2d');ctx.drawImage(bmp,0,0);bmp.close();return points.map(([x,y])=>[...ctx.getImageData(Math.round(x*dpr),Math.round(y*dpr),1,1).data,...ctx.getImageData(Math.round((x+7)*dpr),Math.round(y*dpr),1,1).data]);},{bytes:[...bytes],points,dpr});};
      const purple=p=>p[2]>200&&p[2]-p[0]>35&&p[2]-p[1]>35,white=p=>p[0]>235&&p[1]>235&&p[2]>235;
      const normal=await samples();for(const p of normal){assert(purple(p.slice(0,3)),JSON.stringify({normal,scale,dpr}));assert(white(p.slice(4,7)),JSON.stringify({normal,scale,dpr}));}
      let hoverDiameter;
      for(let n=0;n<4;n++) {await page.mouse.move(...points[n]);await page.waitForTimeout(180);const hover=await samples();for(let i=0;i<4;i++){assert(i===n?white(hover[i].slice(0,3))&&purple(hover[i].slice(4,7)):purple(hover[i].slice(0,3))&&white(hover[i].slice(4,7)),JSON.stringify({hover,scale,dpr,n,i}));}
        if(n===0){const hoverPng=await page.screenshot(scale===1?{path:path.join(out,`hover-${dpr}x.png`)}:{});hoverDiameter=await page.evaluate(async({bytes,point,dpr})=>{const bmp=await createImageBitmap(new Blob([new Uint8Array(bytes)],{type:'image/png'}));const canvas=document.createElement('canvas');canvas.width=bmp.width;canvas.height=bmp.height;const ctx=canvas.getContext('2d');ctx.drawImage(bmp,0,0);bmp.close();const size=30*dpr,data=ctx.getImageData(Math.round((point[0]-15)*dpr),Math.round((point[1]-15)*dpr),size,size).data;let x0=size,x1=-1,y0=size,y1=-1;for(let y=0;y<size;y++)for(let x=0;x<size;x++){const k=(y*size+x)*4,[r,g,b]=data.slice(k,k+3);if(b>200&&b-r>35&&b-g>35&&r<210&&g<210){x0=Math.min(x0,x);x1=Math.max(x1,x);y0=Math.min(y0,y);y1=Math.max(y1,y);}}return [(x1-x0+1)/dpr,(y1-y0+1)/dpr];},{bytes:[...hoverPng],point:points[n],dpr});assert(hoverDiameter.every(v=>v>=22&&v<=26),JSON.stringify({hoverDiameter,scale,dpr}));}
      }
      await page.mouse.move(20,20);await page.waitForTimeout(180);const left=await samples();for(const p of left)assert(purple(p.slice(0,3))&&white(p.slice(4,7)),JSON.stringify({left,scale,dpr}));
      results.push({scale,dpr,points,measurements,hoverDiameter});
    }
    const [x,y]=points[side];await page.mouse.click(x,y);await page.waitForFunction(()=>sdk.readState().objects===3);
    await page.evaluate(()=>sdk.undo());await page.waitForFunction(()=>sdk.readState().objects===1);
    await page.evaluate(()=>sdk.redo());await page.waitForFunction(()=>sdk.readState().objects===3);
    if(dpr===1&&scale===1&&side===1) {
      await page.evaluate(()=>sdk.selectTool('select'));await page.mouse.click(700,500);await page.mouse.move(20,20);
      await page.waitForTimeout(150);await page.screenshot({path:path.join(out,'connected-port.png')});
    }
    await page.goto(`http://127.0.0.1:${server.address().port}/ports.html`);await page.waitForFunction(()=>window.sdk);
    if(dpr===2)await page.evaluate(()=>sdk.setBackground({mode:'grid',color:[.07,.14,.11,1],patternColor:[.3,.3,.45,1]}));
    await page.evaluate(()=>sdk.selectShape('rectangle'));await page.mouse.click(580,420);await page.waitForFunction(()=>sdk.readState().objects===1);
    await page.evaluate(s=>sdk.zoomAt(700,500,s),scale);await page.waitForTimeout(1000);
    await page.mouse.move(x,y);await page.mouse.down();await page.mouse.move(x+[0,180,0,-180][side],y+[-180,0,180,0][side],{steps:6});await page.mouse.up();
    await page.waitForFunction(()=>sdk.readState().objects===3);
    await page.evaluate(()=>sdk.undo());await page.waitForFunction(()=>sdk.readState().objects===1);
   }
  }
  await page.goto(`http://127.0.0.1:${server.address().port}/ports.html`);await page.waitForFunction(()=>window.sdk);
  await page.evaluate(()=>sdk.selectShape('rectangle'));await page.mouse.click(580,420);await page.waitForFunction(()=>sdk.readState().objects===1);
  const initial=await page.evaluate(()=>sdk.readShape(sdk.readSelection().primary));
  await page.mouse.move(700,500);await page.mouse.down();await page.mouse.move(740,530,{steps:6});await page.mouse.up();
  await page.waitForFunction(({id,x})=>{try{return sdk.readShape(id).transform[4]!==x;}catch{return false;}},{id:initial.id,x:initial.transform[4]});
  const moved=await page.evaluate(id=>sdk.readShape(id),initial.id);assert.notEqual(moved.transform[4],initial.transform[4]);
  const selected=await page.evaluate(()=>({selection:sdk.readSelection(),camera:sdk.readState().camera}));
  const previousWidth=selected.selection.bounds[2]-selected.selection.bounds[0];
  const [,,right,bottom]=selected.selection.bounds;const x=right*selected.camera.scale+selected.camera.x+3,y=bottom*selected.camera.scale+selected.camera.y+3;
  await page.mouse.move(x,y);await page.mouse.down();await page.mouse.move(x+40,y+30,{steps:6});await page.mouse.up();
  await page.waitForFunction(w=>{const b=sdk.readSelection().bounds;return b&&b[2]-b[0]>w+1;},previousWidth);
  const resized=await page.evaluate(id=>sdk.readShape(id),initial.id);
  await page.evaluate(()=>sdk.undo());await page.waitForFunction(({id,old})=>{try{const s=sdk.readShape(id);return JSON.stringify(s.transform)===JSON.stringify(old.transform)&&s.width===old.width;}catch{return false;}},{id:initial.id,old:moved});
  await page.evaluate(()=>sdk.redo());await page.waitForFunction(({id,value})=>{try{const s=sdk.readShape(id);return JSON.stringify(s.transform)===JSON.stringify(value.transform)&&s.width===value.width;}catch{return false;}},{id:initial.id,value:resized});
  assert.deepEqual(errors,[]);await context.close();
 }
 await fs.writeFile(path.join(out,'result.json'),JSON.stringify({status:'PASS',results},null,2));console.log('PASS attachment controls: four sides, five zoom levels, DPR 1 and 2, click and undo/redo');
}finally{if(browser)await browser.close();await new Promise(r=>server.close(r));}

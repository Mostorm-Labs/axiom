// Serve the matched SDK using demos/web/serve.py. Only this Playwright page intercepts the probe entry.
import {chromium} from '../../node_modules/playwright/index.mjs';
import fs from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {createRequire} from 'node:module';

const [url, fixture, spec, output] = process.argv.slice(2);
const here = path.dirname(fileURLToPath(import.meta.url));
const demo=path.resolve(here,'../../../demos/react-native');
const host=path.join(demo,'hosts/web');
const {build}=createRequire(path.join(host,'package.json'))('esbuild');
const result=await build({
  stdin:{resolveDir:here,loader:'jsx',contents:`
    import React from 'react';
    import {createRoot} from 'react-dom/client';
    import {AxiomDemo} from '../../../demos/react-native/example';
    import {createDemoController} from '../../../demos/react-native/hosts/web/platform';
    import {captureBoardFile} from '../../../demos/shared/demo-board-file.mjs';
    import {makeRunner} from './runner';
    async function open(options) {
      const c=await createDemoController(options);
      window.captureFailure=async content=>{
        if(content){
          const {generation}=await c.readState();
          const image=await c.exportImage({format:'png',scale:.2,generation});
          return URL.createObjectURL(new Blob([image.bytes],{type:image.mimeType}));
        }
        const {profile}=await c.diagnostics.readCacheProfile();
        return URL.createObjectURL(await captureBoardFile(c,profile));
      };
      return c;
    }
    const App=makeRunner(AxiomDemo,open,'web',{config:async()=>window.spec,
      record:async line=>window.record(line),
      metrics:async()=>({heapKB:Math.round((performance.memory?.usedJSHeapSize||0)/1024)})});
    createRoot(document.getElementById('root')).render(<App/>);`},
  loader:{'.js':'jsx'},write:false,bundle:true,format:'esm',target:'es2022',
  nodePaths:[path.join(host,'node_modules')],alias:{'react-native':'react-native-web'},
  define:{'process.env.NODE_ENV':'"production"'},
  plugins:[{name:'host',setup(builder){
    builder.onResolve({filter:/^\.\/src\/demo-platform$/},()=>({path:path.join(host,'platform.tsx')}));
    builder.onResolve({filter:/^\.\/fixtures\.json$/},()=>({path:path.resolve(fixture)}));
  }}],
});
const browser=await chromium.launch({executablePath:process.env.CHROME_EXECUTABLE||'/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
  args:['--no-proxy-server','--enable-unsafe-swiftshader','--enable-precise-memory-info']});
try {
  const page=await browser.newPage({ignoreHTTPSErrors:true,viewport:{width:1250,height:840}});
  async function saveArtifact(filename,content) {
    const href=await page.evaluate(flag=>window.captureFailure(flag),content);
    try {
      const [file]=await Promise.all([page.waitForEvent('download',{timeout:10000}),
        page.evaluate(({href,filename})=>{
          const link=document.createElement('a');
          link.href=href;
          link.download=filename;
          link.click();
        },{href,filename})]);
      await file.saveAs(path.join(path.dirname(output),filename));
    } finally {
      await page.evaluate(url=>URL.revokeObjectURL(url),href);
    }
  }
  let done=false,failed=false,last=Date.now();
  page.on('pageerror',e=>{console.error(e);failed=true;});
  page.on('console',m=>{if(m.type()==='error' && !m.text().startsWith('[axiom] present ')) console.error(m.text().slice(0,280));});
  await page.exposeFunction('record',async line=>{
    const row=JSON.parse(line);
    await fs.appendFile(output,line+'\n');
    if(row.kind!=='sample')last=Date.now();
    if(['phase','error','finish'].includes(row.kind)) console.log(line);
    if(row.kind==='finish') done=true;
    if(row.kind==='error') {
      // The runner awaits this record before it closes the failed controller.
      await page.screenshot({path:path.join(path.dirname(output),'failure.png'),timeout:5000})
        .catch(e=>console.error('Failure screenshot unavailable:',e.message));
      await saveArtifact('failure.axiom-debug',false).catch(e=>console.error('Failure board unavailable:',e.message));
      await saveArtifact('failure-content.png',true).catch(e=>console.error('Failure export unavailable:',e.message));
      failed=true;
    }
  });
  await page.addInitScript(value=>{window.spec=value;},spec);
  await page.route('**/rn-web.js',route=>route.fulfill({body:result.outputFiles[0].text,contentType:'application/javascript'}));
  await page.goto(new URL('rn-web.html',url).href);
  let captured=false;
  while(!done&&!failed && Date.now()-last<60000) {
    await page.waitForTimeout(250);
    if (!captured && (await page.locator('canvas').count())>0) {
      captured=true;
      await page.screenshot({path:output+'.startup.png'});
    }
  }
  await page.screenshot({path:output+'.png'});
  if(!done || failed) throw Error('Web probe failed or stalled');
}finally{await browser.close();}

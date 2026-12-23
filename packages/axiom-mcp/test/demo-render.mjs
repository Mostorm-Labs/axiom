// Render the MCP-produced file in an isolated headless Web/WASM Runtime.
import fs from 'node:fs/promises';
import path from 'node:path';
import http from 'node:http';
import {launchChrome} from './chrome-probe.mjs';
const dir=path.resolve(process.argv[2]), sdk=path.resolve(process.argv[3]), name=process.argv[4]||'login';
const root=path.join(dir,'render');await fs.mkdir(root,{recursive:true});
await fs.cp(sdk,path.join(root,'sdk'),{recursive:true});
await fs.copyFile(path.join(dir,`${name}.axiom.json`),path.join(root,'scene.json'));
await fs.writeFile(path.join(root,'index.html'),`<!doctype html><html><head><meta charset="utf-8"><style>html,body{margin:0;background:white}#mount{width:1200px;height:700px}</style></head><body><div id="mount"></div><script type="module">
import {createRuntime} from './sdk/axiom.mjs';
try {const scene=await (await fetch('./scene.json')).json();const sdk=await createRuntime({mount:document.getElementById('mount'),documentId:'19700000000000000000000000000002',permission:'localSingleUser'});await sdk.fonts.load('noto-sans-latin');const result=await sdk.importSceneJson(scene,{basis:await sdk.readSceneBasis()});if(result.status!=='applied')throw Error(JSON.stringify(result));await sdk.fitContent();const exported=await sdk.exportSceneJson();const image=await sdk.exportImage({format:'png',bounds:[25,20,1025,545],padding:12,background:[1,1,1,1]});let bytes='';for(const b of image.bytes)bytes+=String.fromCharCode(b);window.probe={ok:true,build:sdk.readBuildInfo(),count:exported.scene.objects.length,imported:result.results.length,png:btoa(bytes),width:image.width,height:image.height};}catch(e){window.probe={ok:false,error:String(e.stack||e)}}
</script></body></html>`);
const server=http.createServer(async(req,res)=>{try{const url=new URL(req.url,'http://localhost');const p=path.resolve(root,'.'+(url.pathname==='/'?'/index.html':url.pathname));if(!p.startsWith(root+path.sep))throw Error('path');const data=await fs.readFile(p);const type=p.endsWith('.wasm')?'application/wasm':p.endsWith('.mjs')?'text/javascript':p.endsWith('.html')?'text/html':p.endsWith('.json')?'application/json':'application/octet-stream';res.writeHead(200,{'content-type':type});res.end(data);}catch{res.writeHead(404);res.end();}});
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
const profile=await fs.mkdtemp(path.join(root,'profile-'));
const {browser,port}=await launchChrome('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',profile);
let socket;
try {
 const page=await fetch(`http://127.0.0.1:${port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json());socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((resolve,reject)=>{socket.addEventListener('open',resolve,{once:true});socket.addEventListener('error',reject,{once:true});});
 let id=0;const pending=new Map();socket.addEventListener('message',event=>{const m=JSON.parse(event.data);if(m.id&&pending.has(m.id)){const p=pending.get(m.id);pending.delete(m.id);m.error?p.reject(Error(JSON.stringify(m.error))):p.resolve(m.result);}});
 const send=(method,params={})=>new Promise((resolve,reject)=>{const n=++id;pending.set(n,{resolve,reject});socket.send(JSON.stringify({id:n,method,params}));});
 await send('Runtime.enable');await send('Page.enable');await send('Emulation.setDeviceMetricsOverride',{width:1200,height:700,deviceScaleFactor:1,mobile:false});await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`});
 let value;for(let i=0;i<300;i++){const r=await send('Runtime.evaluate',{expression:'window.probe || null',returnByValue:true});value=r.result.value;if(value)break;await new Promise(resolve=>setTimeout(resolve,100));}
 if(!value?.ok)throw Error(JSON.stringify(value||'Runtime timeout'));
 await fs.writeFile(path.join(dir,`${name}.png`),Buffer.from(value.png,'base64'));delete value.png;
 const capture=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(dir,`${name}-canvas.png`),Buffer.from(capture.data,'base64'));
 await fs.writeFile(path.join(dir,`${name}-render-evidence.json`),JSON.stringify(value,null,2)+'\n');console.log(JSON.stringify(value));
} finally {socket?.close();browser.kill();await new Promise(resolve=>server.close(resolve));}

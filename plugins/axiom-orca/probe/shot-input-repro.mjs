// Headless Chrome + simulated Orca document host, exercising the actual editor
// module and matching Web SDK. It is not a real Orca document-session test.
import {stripTypeScriptTypes} from 'node:module'
import fs from 'node:fs/promises'
import path from 'node:path'
import http from 'node:http'
import {launchChrome} from '../../../tools/release/chrome_probe.mjs'

const root = path.resolve(process.argv[2] || 'out/shot-input-repro')
const sdk = path.resolve(process.argv[3] || 'out/orca-web/sdk/web')
const fixture = path.resolve(process.argv[4] || 'out/integration-196/login.axiom.json')
await fs.mkdir(root)
await fs.cp(sdk, path.join(root,'sdk'), {recursive:true})
for (const name of ['main','sync']) {
  let source = await fs.readFile(new URL('../editor/'+name+'.ts', import.meta.url),'utf8')
  // Hold stage open so the pre-ready test is deterministic. This changes only
  // the generated probe copy, not the editor or the SDK being tested.
  if (name === 'main' && (process.env.SHOT_EARLY === '1' || process.env.SHOT_SLOW === '1')) {
    const marker = '    const imported = await next.runtime.importSceneJson'
    if (!source.includes(marker)) throw Error('stage import marker changed')
    source = source.replace(marker, '    await new Promise(r => setTimeout(r, 1500))\n' + marker)
    if (process.env.SHOT_EARLY === '1') {
      const stage = 'async function stage(scene: Scene): Promise<Board> {'
      if (!source.includes(stage)) throw Error('stage function marker changed')
      source = source.replace(stage, stage + '\n  (globalThis as any).__probeStages = ((globalThis as any).__probeStages || 0) + 1')
      const mounted = "  board = next; next.element.style.visibility = 'visible'; next.enabled = true"
      if (!source.includes(mounted)) throw Error('initial board marker changed')
      source = source.replace(mounted, mounted + '\n  ;(globalThis as any).__probeFirstBoard = next.element')
    }
  }
  await fs.writeFile(path.join(root,name+'.mjs'), stripTypeScriptTypes(source).replace("'./sync'", "'./sync.mjs'"))
}
await fs.copyFile(fixture,path.join(root,'login.json'))
await fs.writeFile(path.join(root,'index.html'), `<!doctype html><meta charset="utf-8"><script type="module">
const initial=localStorage.getItem('axiom-test-disk') ?? await (await fetch('./login.json')).text();
const listeners=new Map();
window.host={disk:initial,buffer:initial,edits:0,replaceCallbacks:[],pending:null};
window.orca={on:(name,fn)=>{listeners.set(name,fn);return {dispose(){}}},document:{
 onDidChange:()=>({dispose(){}}),
 async session(options){const decode=t=>options.decode({kind:'text',text:t});const encode=v=>options.encode(v).text;
 let value=decode(host.buffer),readOnly=false;const callbacks=host.replaceCallbacks;
 const doc={get value(){return value},get readOnly(){return readOnly},change(v){value=v;host.pending=v;clearTimeout(host.timer);host.timer=setTimeout(()=>doc.flush(),250)},
 async flush(){if(host.pending!==null){const text=encode(host.pending);host.pending=null;host.buffer=text;host.edits++}},
 onReplace(fn){callbacks.push(fn);return{dispose(){}}},dispose(){}};
 host.external=text=>{const outside=decode(text);value=host.buffer!==host.disk||host.pending!==null?options.merge(decode(host.disk),outside,value):outside;host.disk=text;localStorage.setItem('axiom-test-disk',text);host.buffer=text;host.pending=null;callbacks.forEach(fn=>fn(value))};
 host.save=async()=>{await listeners.get('editor.flush')();host.disk=host.buffer;localStorage.setItem('axiom-test-disk',host.disk)};return doc;
 }}};
await import('./main.mjs');</script>`)
const server=http.createServer(async(req,res)=>{try{const url=new URL(req.url,'http://127.0.0.1');const file=path.resolve(root,'.'+(url.pathname==='/'?'/index.html':url.pathname));if(!file.startsWith(root+path.sep))throw Error('path');const body=await fs.readFile(file);const type=file.endsWith('.wasm')?'application/wasm':file.endsWith('.mjs')?'text/javascript':file.endsWith('.html')?'text/html':'application/json';res.writeHead(200,{'Content-Type':type});res.end(body)}catch{res.writeHead(404);res.end()}})
await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve))
const {browser,port}=await launchChrome('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',path.join(root,'profile'))
let socket
try {
  const page=await fetch(`http://127.0.0.1:${port}/json/new?about:blank`,{method:'PUT'}).then(r=>r.json())
  socket=new WebSocket(page.webSocketDebuggerUrl);await new Promise((r,j)=>{socket.addEventListener('open',r,{once:true});socket.addEventListener('error',j,{once:true})})
  let serial=0;const pending=new Map(),errors=[]
  socket.addEventListener('message',e=>{const msg=JSON.parse(e.data);if(msg.id){const p=pending.get(msg.id);if(p){pending.delete(msg.id);msg.error?p.reject(Error(JSON.stringify(msg.error))):p.resolve(msg.result)}}else if(msg.method==='Runtime.exceptionThrown')errors.push(msg.params.exceptionDetails.exception?.description ?? msg.params.exceptionDetails.text)})
  const send=(method,params={})=>new Promise((resolve,reject)=>{const id=++serial;pending.set(id,{resolve,reject});socket.send(JSON.stringify({id,method,params}))})
  const evaluate=async expression=>{const result=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true});if(result.exceptionDetails)throw Error(result.exceptionDetails.text);return result.result.value}
  const wait=async (expression,label)=>{for(let i=0;i<120;i++){if(await evaluate(expression))return;await new Promise(r=>setTimeout(r,100))}throw Error('timeout: '+label+'; status='+await evaluate("document.querySelector('#status')?.textContent")+'; errors='+JSON.stringify(errors))}
  // This independent probe owns its Chrome page. Bind readiness and the
  // following input to its current CDP frame/loader; never use an earlier
  // screenshot after navigation or pretend this is an Orca shot guarantee.
  const currentFrame=async()=>{const frame=(await send('Page.getFrameTree')).frameTree.frame;return [frame.id,frame.loaderId]}
  const waitForPaint=async expected=>{
    for(let i=0;i<120;i++){
      if(JSON.stringify(await currentFrame())!==JSON.stringify(expected))throw Error('frame navigated while waiting for paint')
      const ready=await evaluate("document.querySelector('#status')?.textContent?.startsWith('Scene ready') && document.querySelector('#veil')?.style.display==='none'")
      if(ready){
        const {data}=await send('Page.captureScreenshot',{format:'png'})
        // The fixture's first rectangle has a pale blue interior here. Sampling
        // the screenshot checks the presented image, not merely the DOM.
        const blue=await evaluate(`(async()=>{const im=new Image();im.src='data:image/png;base64,${data}';await im.decode();const c=document.createElement('canvas');c.width=1;c.height=1;const x=Math.round(45*im.width/innerWidth),y=Math.round(380*im.height/innerHeight);const ctx=c.getContext('2d');ctx.drawImage(im,x,y,1,1,0,0,1,1);const p=ctx.getImageData(0,0,1,1).data;return p[0]<245 && p[1]<250 && p[2]>p[0]})()`)
        if(blue && JSON.stringify(await currentFrame())===JSON.stringify(expected))return
      }
      await new Promise(r=>setTimeout(r,100))
    }
    throw Error('timed out waiting for the same frame to paint the fixture')
  }
  await send('Runtime.enable');await send('Page.enable');await send('Emulation.setDeviceMetricsOverride',{width:800,height:775,deviceScaleFactor:Number(process.env.SHOT_DPR || 1),mobile:false})
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`})
  const frame=await currentFrame()
  if(process.env.SHOT_RELOAD === '1') {
    const result=waitForPaint(frame).then(()=>null,error=>String(error))
    await send('Page.reload')
    const reason=await result
    if(!reason?.includes('frame navigated')) throw Error('frame reload did not invalidate readiness: '+reason)
    console.log(JSON.stringify({status:'PASS',mode:'headless Chrome, simulated Orca host',scenario:'reload invalidates readiness',reason}))
  } else {
  const early=process.env.SHOT_EARLY==='1'
  if (early) {
    await wait("typeof window.host?.save==='function' && window.__probeStages===1 && document.querySelector('#status')?.textContent?.startsWith('Opening')",'opening and subscribed')
    // Model a different JSON serialization of the same document arriving
    // while the first Runtime is still importing it.
    await evaluate('host.external(JSON.stringify(JSON.parse(host.disk)))')
  }
  else await waitForPaint(frame)
  const base=await evaluate('JSON.parse(host.buffer)')
  const x=Number(process.env.SHOT_X || 65),y=Number(process.env.SHOT_Y || 400)
  const info=await evaluate(`(()=>{let c=document.querySelector('canvas'),r=c?.getBoundingClientRect(),e=document.elementFromPoint(${x},${y});return {dpr:devicePixelRatio,canvas:c?{x:r.x,y:r.y,w:r.width,h:r.height,backingWidth:c.width,backingHeight:c.height}:null,target:{tag:e?.tagName,id:e?.id,classes:e?.className},status:document.querySelector('#status').textContent,veil:document.querySelector('#veil').style.display}})()`)
  await evaluate(`window.events=[];for (const t of ['pointerdown','pointermove','pointerup','click','keydown']) document.addEventListener(t,e=>window.events.push({t,x:e.clientX,y:e.clientY,target:e.target.tagName,id:e.target.id,key:e.key}),true)`)
  if(JSON.stringify(await currentFrame())!==JSON.stringify(frame))throw Error('frame navigated before input')
  const mouse=async(type,x,y,buttons)=>send('Input.dispatchMouseEvent',{type,x,y,button:type==='mouseMoved'?'none':'left',buttons,clickCount:1})
  await mouse('mouseMoved',x,y,0);await mouse('mousePressed',x,y,1);await mouse('mouseReleased',x,y,0)
  await mouse('mousePressed',x,y,1);await mouse('mouseMoved',x+45,y+20,1);await mouse('mouseReleased',x+45,y+20,0)
  await wait("document.querySelector('#veil')?.style.display==='none' && /^(Scene ready|Edited locally)/.test(document.querySelector('#status')?.textContent || '')",'scene settled after input')
  if (early && !await evaluate('document.querySelector(".board") === window.__probeFirstBoard')) throw Error('equivalent startup notification replaced the live Runtime')
  if (!early) await wait('host.edits > 0','edited scene written to simulated buffer')
  await evaluate('host.save()');
  const after=await evaluate('JSON.parse(host.disk)')
  const changed=after.objects.filter(o=>JSON.stringify(o.transform)!==JSON.stringify(base.objects.find(b=>b.id===o.id).transform)).map(o=>({id:o.id,kind:o.kind,before:base.objects.find(b=>b.id===o.id).transform,after:o.transform}))
  const expected=process.env.SHOT_EXPECT || (early ? 'none' : 'text')
  if (early && (info.status !== 'Opening document…' || info.target.id !== 'veil')) throw Error('opening input did not target the busy veil')
  if (expected === 'none' ? changed.length !== 0 : changed.length !== 1 || changed[0].kind !== expected)
    throw Error(`expected ${expected}, got ${JSON.stringify(changed)}`)
  for (const connector of base.objects.filter(o=>o.kind==='connector')) {
    const saved=after.objects.find(o=>o.id===connector.id)
    if (JSON.stringify([saved.start,saved.end])!==JSON.stringify([connector.start,connector.end])) throw Error('connector binding changed')
  }
  if (errors.length) throw Error('browser errors: '+JSON.stringify(errors))
  if(process.env.SHOT_VERIFY_REVERT==='1') {
    // A real outside reversion to the originally loaded source must still
    // replace a locally edited board, even though it equals its loaded source.
    if(expected!=='shape') throw Error('revert scenario requires a moved shape')
    await evaluate('window.beforeOutsideBoard=document.querySelector(".board")')
    await evaluate(`host.external(${JSON.stringify(JSON.stringify(base))})`)
    await wait('document.querySelector(".board") !== window.beforeOutsideBoard && document.querySelector("#veil").style.display === "none"','outside reversion')
  }
  console.log(JSON.stringify({status:'PASS',mode:'headless Chrome, simulated Orca host',scenario:early?'opening':'ready',frame,info,changed,edits:await evaluate('host.edits'),events:await evaluate('window.events')}))
  const image=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(root,'shot-sequence.png'),Buffer.from(image.data,'base64'))
  }
} finally {socket?.close();browser.kill();server.closeAllConnections();server.close()}

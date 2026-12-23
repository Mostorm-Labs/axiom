// Headless Chrome + simulated Orca document host, exercising the actual editor
// module and matching Web SDK. It is not a real Orca document-session test.
import {stripTypeScriptTypes} from 'node:module'
import fs from 'node:fs/promises'
import path from 'node:path'
import http from 'node:http'
import {launchChrome} from '../../../tools/release/chrome_probe.mjs'

const root = path.resolve(process.argv[2] || 'out/editor-browser-test')
const sdk = path.resolve(process.argv[3] || 'out/orca-web/sdk/web')
const fixture = path.resolve(process.argv[4] || 'out/integration-196/login.axiom.json')
await fs.mkdir(root, {recursive:true})
await fs.cp(sdk, path.join(root,'sdk'), {recursive:true})
for (const name of ['main','sync']) {
  const source = await fs.readFile(new URL('../editor/'+name+'.ts', import.meta.url),'utf8')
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
  await send('Runtime.enable');await send('Page.enable');await send('Emulation.setDeviceMetricsOverride',{width:800,height:775,deviceScaleFactor:1,mobile:false})
  await send('Page.navigate',{url:`http://127.0.0.1:${server.address().port}/`})
  await wait("document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'initial scene')
  await new Promise(r=>setTimeout(r,1500)) // Runtime commits and presentation are separate.
  await evaluate("document.getElementById('undo').click()")
  await wait("document.querySelector('#status')?.textContent?.startsWith('Nothing to undo')",'import history fence')
  if(await evaluate('host.edits')!==0)throw Error('undo removed an imported object')
  const initialImage=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(root,'initial.png'),Buffer.from(initialImage.data,'base64'))
  const canvas=await evaluate("(()=>{const r=document.querySelector('canvas').getBoundingClientRect();return {x:r.x,y:r.y,w:r.width,h:r.height}})()")
  const x=canvas.x+65,y=canvas.y+canvas.h/2-20
  const mouse=async(type,px,py,buttons)=>{await send('Input.dispatchMouseEvent',{type,x:px,y:py,button:type==='mouseMoved'?'none':'left',buttons,clickCount:1});await new Promise(r=>setTimeout(r,70))}
  await mouse('mouseMoved',x,y,0);await mouse('mousePressed',x,y,1);await mouse('mouseReleased',x,y,0)
  await mouse('mousePressed',x,y,1);for(let i=1;i<=5;i++)await mouse('mouseMoved',x+9*i,y+4*i,1);await mouse('mouseReleased',x+45,y+20,0)
  const afterDrag=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(root,'after-drag.png'),Buffer.from(afterDrag.data,'base64'))
  await wait('host.edits > 0','canvas writeback')
  const first=await evaluate('JSON.parse(host.buffer)')
  const initial=JSON.parse(await fs.readFile(fixture,'utf8'))
  const shape=initial.objects.find(o=>o.kind==='shape'), moved=first.objects.find(o=>o.id===shape.id)
  if(moved.transform[4]===shape.transform[4] && moved.transform[5]===shape.transform[5])throw Error('drag did not move the first node')
  // A new disk version with different JSON whitespace can decode to the same
  // scene. It must not reset the live Runtime or its undo history.
  await evaluate('host.save()')
  const sameScene=await evaluate('JSON.stringify(JSON.parse(host.disk))')
  await evaluate(`host.external(${JSON.stringify(sameScene)})`)
  await wait("document.querySelector('#veil').style.display==='none'",'equivalent external notification')
  await evaluate("document.getElementById('undo').click()")
  await wait(`(()=>{const o=JSON.parse(host.buffer).objects.find(o=>o.id===${JSON.stringify(shape.id)});return o.transform[4]===${shape.transform[4]}&&o.transform[5]===${shape.transform[5]}})()`,'undo')
  await evaluate("document.getElementById('redo').click()")
  await wait(`(()=>{const o=JSON.parse(host.buffer).objects.find(o=>o.id===${JSON.stringify(shape.id)});return o.transform[4]===${moved.transform[4]}&&o.transform[5]===${moved.transform[5]}})()`,'redo')
  // Restore the pre-drag simulated disk baseline for the existing independent
  // concurrent-change scenario below; the Runtime retains the moved object.
  await evaluate(`host.disk=${JSON.stringify(JSON.stringify(initial))}`)
  const external=structuredClone(initial), label=external.objects.filter(o=>o.kind==='text')[2]
  label.content='Access granted'
  await evaluate(`host.external(${JSON.stringify(JSON.stringify(external))})`)
  await wait(`(()=>{const s=JSON.parse(host.buffer),o=s.objects.find(o=>o.id===${JSON.stringify(shape.id)}),t=s.objects.find(o=>o.id===${JSON.stringify(label.id)});return o.transform[4]===${moved.transform[4]}&&o.transform[5]===${moved.transform[5]}&&t.content==='Access granted'})()`,'external merge')
  const merged=await evaluate('JSON.parse(host.buffer)')
  if(merged.objects.find(o=>o.id===label.id).fontId!==label.fontId)throw Error('font changed')
  for(const connector of initial.objects.filter(o=>o.kind==='connector')) {
    const actual=merged.objects.find(o=>o.id===connector.id)
    if(JSON.stringify([actual.start,actual.end])!==JSON.stringify([connector.start,connector.end]))throw Error('binding changed')
  }
  const editsBeforeSave=await evaluate('host.edits')
  await evaluate('host.save()')
  const saved=await evaluate('host.disk')
  await send('Page.reload')
  await wait("performance.getEntriesByType('navigation')[0]?.type==='reload' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'saved document reopened')
  if(await evaluate('host.disk')!==saved)throw Error('saved text changed on reopen')
  await new Promise(r=>setTimeout(r,1500))
  if(await evaluate('host.edits')!==0)throw Error('reopen wrote back without a user edit')
  const textObject=initial.objects.filter(o=>o.kind==='text')[1]
  const tx=canvas.x+355,ty=canvas.y+canvas.h/2-15
  for(const count of [1,2]) {
    await send('Input.dispatchMouseEvent',{type:'mousePressed',x:tx,y:ty,button:'left',buttons:1,clickCount:count})
    await send('Input.dispatchMouseEvent',{type:'mouseReleased',x:tx,y:ty,button:'left',buttons:0,clickCount:count})
    await new Promise(r=>setTimeout(r,100))
  }
  await wait("document.activeElement?.id?.endsWith('-ime')",'text editor focus')
  await send('Input.insertText',{text:' verified'})
  await wait("host.buffer!==host.disk",'active text marks host buffer dirty')
  await evaluate('host.save()')
  const textEdited=await evaluate(`JSON.parse(host.disk).objects.find(o=>o.id===${JSON.stringify(textObject.id)})`)
  if(!textEdited.content.includes('verified') || textEdited.fontId!==textObject.fontId)throw Error('interactive text or font not saved')
  let savedText=await evaluate('host.disk')
  await send('Page.reload')
  await wait("performance.getEntriesByType('navigation')[0]?.type==='reload' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'edited text reopened')
  if(await evaluate('host.disk')!==savedText)throw Error('text edit did not survive reopening')
  await new Promise(r=>setTimeout(r,1500))
  const screenshot=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(root,'editor-browser.png'),Buffer.from(screenshot.data,'base64'))
  const cleanExternal=JSON.parse(savedText);cleanExternal.objects.find(o=>o.id===label.id).content='External refresh'
  savedText=JSON.stringify(cleanExternal)
  await evaluate(`host.external(${JSON.stringify(savedText)})`)
  await wait("document.querySelector('#veil').style.display==='none' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'clean external replacement')
  await new Promise(r=>setTimeout(r,1500))
  if(await evaluate('host.edits')!==0)throw Error('clean external replacement wrote back')
  const refreshed=await send('Page.captureScreenshot',{format:'png'});await fs.writeFile(path.join(root,'external.png'),Buffer.from(refreshed.data,'base64'))
  for(const count of [1,2]) {
    await send('Input.dispatchMouseEvent',{type:'mousePressed',x:tx,y:ty,button:'left',buttons:1,clickCount:count})
    await send('Input.dispatchMouseEvent',{type:'mouseReleased',x:tx,y:ty,button:'left',buttons:0,clickCount:count})
    await new Promise(r=>setTimeout(r,100))
  }
  await wait("document.activeElement?.id?.endsWith('-ime')",'conflict text editor focus')
  for(const character of ' local') await send('Input.insertText',{text:character})
  await wait('host.buffer!==host.disk','active unsaved text marks host buffer dirty')
  const competing=JSON.parse(savedText);competing.objects.find(o=>o.id===textObject.id).content='Outside edit'
  const competingText=JSON.stringify(competing)
  await evaluate(`host.external(${JSON.stringify(competingText)})`)
  await wait("document.querySelector('#conflict').style.display==='block'",'conflict protection')
  if(!await evaluate("host.save().then(()=>false,()=>true)"))throw Error('conflict did not block save')
  if(await evaluate('host.disk')!==competingText)throw Error('conflict overwrote outside')
  if(!await evaluate("document.querySelector('#conflict textarea').value.includes('local')"))throw Error('local draft missing from conflict')
  await evaluate("host.external('{invalid')")
  if(!await evaluate("host.save().then(()=>false,()=>true)"))throw Error('invalid content did not block save')
  if(await evaluate('host.disk')!=='{invalid')throw Error('invalid outside content overwritten')
  await evaluate(`localStorage.setItem('axiom-test-disk',${JSON.stringify(savedText)})`)
  await send('Page.reload')
  await wait("performance.getEntriesByType('navigation')[0]?.type==='reload' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'reopen before unsupported edit')
  await new Promise(r=>setTimeout(r,1500))
  // A shape label is outside #194's supported simple-shape representation.
  for(const count of [1,2]) {
    await send('Input.dispatchMouseEvent',{type:'mousePressed',x:235,y:430,button:'left',buttons:1,clickCount:count})
    await send('Input.dispatchMouseEvent',{type:'mouseReleased',x:235,y:430,button:'left',buttons:0,clickCount:count})
    await new Promise(r=>setTimeout(r,100))
  }
  await wait("document.activeElement?.id?.endsWith('-ime')",'shape text focus')
  await send('Input.insertText',{text:'unsupported shape label'})
  await mouse('mousePressed',15,120,1);await mouse('mouseReleased',15,120,0)
  await wait("document.querySelector('#status')?.textContent?.startsWith('Cannot safely update')",'unsupported edit protection')
  await wait("host.buffer.endsWith('\\n \\n')",'held draft marks host buffer dirty')
  if(!await evaluate("host.save().then(()=>false,()=>true)"))throw Error('unsupported edit did not block save')
  if(await evaluate('host.disk')!==savedText)throw Error('unsupported edit changed disk')
  await evaluate("document.getElementById('undo').click()")
  await wait("document.querySelector('#conflict').style.display==='none'",'undo unsupported edit')
  const emptyTemplate=await fs.readFile(new URL('../templates/empty.axiom.json',import.meta.url),'utf8')
  await evaluate(`localStorage.setItem('axiom-test-disk',${JSON.stringify(emptyTemplate)})`)
  await send('Page.reload')
  await wait("performance.getEntriesByType('navigation')[0]?.type==='reload' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'new blank template')
  if(await evaluate('host.edits')!==0)throw Error('blank template wrote back on open')
  await evaluate("document.getElementById('text').click()")
  await new Promise(r=>setTimeout(r,150))
  await mouse('mousePressed',200,220,1);await mouse('mouseReleased',200,220,0)
  await wait("document.activeElement?.id?.endsWith('-ime')",'new template text focus')
  await send('Input.insertText',{text:'New scene'})
  await evaluate('host.save()')
  const newText=await evaluate("JSON.parse(host.disk).objects.find(o=>o.kind==='text')")
  if(newText?.content!=='New scene')throw Error('new template text was not saved')
  await send('Page.reload')
  await wait("performance.getEntriesByType('navigation')[0]?.type==='reload' && document.querySelector('#status')?.textContent?.startsWith('Scene ready')",'new template text reopened')
  if(await evaluate("JSON.parse(host.disk).objects.find(o=>o.kind==='text')?.content")!=='New scene')throw Error('new template text did not reopen')
  if(errors.length)throw Error('browser errors: '+JSON.stringify(errors))
  console.log(JSON.stringify({status:'PASS',mode:'headless Chrome, simulated Orca host',editsBeforeSave,screenshot:path.join(root,'editor-browser.png')}))
} finally {socket?.close();browser.kill();server.closeAllConnections();server.close()}

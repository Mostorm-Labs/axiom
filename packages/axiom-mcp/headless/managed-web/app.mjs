// This page has no host secret or filesystem authority. Its only connection
// is bound by the W5 host to this page's explicitly approved WebSocket.
import {createController} from '/sdk/axiom.mjs';
import {captureCheckpoint,restoreCheckpoint} from '/checkpoint.mjs';
import {openProjectBundle} from '/project-bundle.mjs';

const $=id=>document.getElementById(id), mount=$('mount'), status=$('status');
const decode=s=>Uint8Array.from(atob(s),c=>c.charCodeAt(0));
const randomId=()=>Array.from(crypto.getRandomValues(new Uint8Array(16)),b=>b.toString(16).padStart(2,'0')).join('');
const buildStamp=({sdkVersion,apiVersion,sourceRevision,dirty})=>({sdkVersion,apiVersion,sourceRevision,dirty});
let controller,managed,permissions=[],revision,mode,approved=false,closed=false,busy=false,next=0,tail=Promise.resolve(),previewUrl,lastError;
const waiting=new Map(),socket=new WebSocket(`ws://${location.host}/session`);
function display(text,error=false){status.textContent=text;status.dataset.error=String(error);}
const explain=message=>message==='RESOURCE_UNAVAILABLE'?'资源或字体不可用；工程尚未保存。':message==='MANAGED_SOURCE_CHANGED'?'受管文件已被外部更新，未覆盖；请由宿主核对。':message;
function buttons(){
  const writable=permissions.includes('write');
  $('open').disabled=closed || !approved || busy || !!controller;
  for(const name of ['add-shape','move-image','edit-sticky','save'])$(name).disabled=closed || busy || !controller || mode!=='edit' || !writable;
  for(const name of ['preview','return'])$(name).disabled=closed || busy || !controller;
  // This source-profile page edits only through the fenced controls below;
  // it does not admit independent pointer/IME routes during handoff.
  mount.inert=true;
}
function request(action,extra={}) {
  if(closed || socket.readyState!==WebSocket.OPEN)return Promise.reject(Error('CONNECTION_CLOSED'));
  const id=++next;return new Promise((resolve,reject)=>{
    const timer=setTimeout(()=>{waiting.delete(id);socket.close();reject(Error('请求超时，结果未知；请由宿主核对，勿重试。'));},120000);
    waiting.set(id,{resolve,reject,timer});socket.send(JSON.stringify({id,action,...extra}));
  });
}
function run(label,fn) {
  if(busy || closed)return;busy=true;lastError=undefined;buttons();display(label);
  tail=tail.then(fn).catch(error=>{display(explain(error?.message||'操作失败'),true);}).finally(()=>{busy=false;buttons();});
}
async function update() {
  const state=await controller.readState(),catalog=await controller.resources.list();
  $('object-count').textContent=String(state.objects);
  $('resources').textContent=catalog.entries.map(({resourceId,kind,sha256})=>`${kind}:${resourceId}:${sha256}`).join('，');
}
async function verifyRenderable() {
  // The SDK bounds full-content exports by pixel dimensions. Reduce the
  // diagnostic scale for large projects without dropping off-screen content.
  for(let scale=1;scale>=1/1048576;scale/=16) {
    try {await controller.exportImage({format:'png',scale});return;}
    catch(error) {if(error?.code!=='EXPORT_TOO_LARGE')throw error;}
  }
  throw Error('工程范围过大，无法确认完整渲染；尚未保存。');
}
async function closeRuntime() {if(!controller)return;const old=controller;controller=undefined;try{await old.multi.setPermission('contextUnavailable');}catch{}await old.close();}
function shutdown() {
  if(closed)return;closed=true;approved=false;buttons();
  for(const p of waiting.values()){clearTimeout(p.timer);p.reject(Error('连接已断开；如保存已提交，请由宿主核对结果，勿重试。'));}waiting.clear();
  tail=tail.then(closeRuntime).catch(()=>{});display(lastError?explain(lastError):'连接已断开；需要重新配对。已提交的保存结果应由宿主核对。',true);
}
socket.onopen=()=>{void request('pair').catch(error=>display(error.message,true));};
socket.onclose=shutdown;socket.onerror=()=>{if(socket.readyState!==WebSocket.CLOSED)socket.close();};
socket.onmessage=event=>{
  let msg;try{msg=JSON.parse(event.data);}catch{socket.close();return;}
  if(msg.event==='pairing') {$('pairing-code').textContent=msg.code;display('等待可信宿主批准。');return;}
  if(msg.event==='approved') {approved=true;permissions=msg.permissions;managed=msg.managed;display('已批准，请打开工程。');buttons();return;}
  const pending=waiting.get(msg.id);if(!pending)return;waiting.delete(msg.id);clearTimeout(pending.timer);
  if(msg.error){lastError=msg.error;pending.reject(Error(msg.error));}else pending.resolve(msg.result);
};
$('open').onclick=()=>run('正在校验匹配 SDK…',async()=>{
  const probe=await createController({mount,documentId:randomId(),permission:'contextUnavailable'});
  let build;try{build=buildStamp(await probe.readBuildInfo());}finally{await probe.close();}
  const opened=await request('open',{expected:managed,build});
  const host={open:async(options,snapshot)=>createController({mount,documentId:options.documentId,permission:options.permission,restore:{bytes:snapshot,metadata:options.restore}})};
  try {
    if(opened.mode==='edit') {controller=await restoreCheckpoint(host,opened.checkpoint,{documentId:managed.documentId,permission:'localSingleUser'});revision=opened.revision;mode='edit';}
    else if(opened.mode==='view') {controller=(await openProjectBundle(host,decode(opened.project))).controller;await controller.multi.setPermission('contextUnavailable');mode='view';}
    else throw Error('INVALID_RESPONSE');
    const fonts=await controller.fonts.load();if(fonts.failed.length)throw Error('工程字体不可用；请由宿主核对资源。');
    await update();display(mode==='edit'?'已打开，可编辑。':opened.recovery?'已打开，只读（待恢复核对）。':'已打开，只读。');
  } catch(error) {await closeRuntime().catch(()=>{});socket.close();throw error;}
});
$('add-shape').onclick=()=>run('正在添加矩形…',async()=>{
  const basis=await controller.readSceneBasis();await controller.createShape({objectId:randomId(),generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:60,height:40}});await update();display('已编辑，尚未保存。');
});
$('move-image').onclick=()=>run('正在移动图片…',async()=>{
  const index=await controller.queryObjects({kinds:['image']}),image=index.objects.find(x=>x.kind==='image');
  if(!image)throw Error('没有可见图片。');await controller.transformObjects({objectIds:[image.objectId],generation:index.generation,matrix:[1,0,0,1,12,0]});await update();display('已编辑，尚未保存。');
});
$('edit-sticky').onclick=()=>run('正在更新便签…',async()=>{
  const font=await controller.fonts.load('excalifont-noto');
  const defaults=await controller.text.readCreationDefaults();
  await controller.text.setCreationDefaults({...defaults,font:font.fontId});
  const index=await controller.queryObjects({kinds:['sticky']}),sticky=index.objects.find(x=>x.kind==='sticky');
  if(!sticky)throw Error('没有可见便签。');const value=$('sticky-text').value;
  let editing=false;
  try {await controller.text.edit(sticky.objectId);editing=true;await controller.text.selectAll();await controller.text.replace(value);await controller.text.finish();editing=false;}
  catch(error) {if(editing)await controller.text.escape().catch(()=>{});throw error;}
  const recovered=await controller.fonts.load();if(recovered.failed.length)throw Error('便签字体不可用；工程尚未保存。');
  await update();await verifyRenderable();display('已编辑，尚未保存。');
});
$('preview').onclick=()=>run('正在生成预览…',async()=>{
  const raw=$('preview-bounds').value.trim();let bounds;
  if(raw) {const parts=raw.split(',').map(x=>x.trim());bounds=parts.map(Number);if(parts.length!==4 || parts.some(x=>!x) || bounds.some(x=>!Number.isFinite(x) || Math.abs(x)>1e7) || bounds[2]<=bounds[0] || bounds[3]<=bounds[1])throw Error('预览范围无效。');}
  const image=await controller.exportImage({format:'png',...(bounds?{bounds}:{})});if(previewUrl)URL.revokeObjectURL(previewUrl);
  previewUrl=URL.createObjectURL(new Blob([image.bytes],{type:'image/png'}));$('preview-image').src=previewUrl;$('preview-image').hidden=false;display('预览已生成。');
});
async function finish(save) {
  const current=controller;
  if(mode==='view') {await closeRuntime();await request('closeView');mode=undefined;display('已交还只读视图。');return;}
  mount.inert=true;
  const state=await current.readState();
  if(state.activeContacts || state.text?.phase || state.pending?.intents?.length)throw Error('请先结束当前编辑。');
  // Do not hand off a checkpoint whose required image or font resources
  // cannot produce a complete SDK render; the source stays untouched.
  await verifyRenderable();
  await current.multi.setPermission('contextUnavailable');
  const checkpoint=await captureCheckpoint(current,managed.documentId,revision);
  await current.close();controller=undefined;mode=undefined;
  const result=await request(save?'save':'return',{expected:managed,checkpoint});managed=result.managed;
  display(result.status==='saved'?'已保存并交还。':'已交还；工程文件尚未保存。');
}
$('save').onclick=()=>run('正在交还并保存…',()=>finish(true));
$('return').onclick=()=>run('正在交还…',()=>finish(false));
buttons();

import {createRuntime} from './axiom.mjs';
const $=id=>document.getElementById(id),host=$('board'),rows=new Map();
const unknown='未知（Runtime 未提供）',frontier=[8,1,16,1,24,1];
let runtime,documentId,stored,operation=Promise.resolve(),diagnostic=null,lastDiagnostic='',sampleShape=null;
const out=record=>{try{window.acceptance?.append({...record,round:Number($('round').value),group:$('group').value,at:new Date().toISOString()});}catch{}};
const run=fn=>{operation=operation.then(fn).catch(error=>{$('status').textContent=String(error);out({kind:'error',error:String(error)});});return operation;};
const display=()=>{
 const byId=new Map((diagnostic?.contacts??[]).map(v=>[v.pointer,v]));
 const counters=diagnostic?`当前书写数：${diagnostic.writers}；擦除数：${diagnostic.erasers}`:`当前书写数：${unknown}；擦除数：${unknown}`;
 $('contacts').textContent=(rows.size?[...rows.values()].map(r=>{const d=byId.get(String(r.id));return `ID ${r.id} (${r.type}) 组 ${r.group}\n原始 ${r.rawWidth} × ${r.rawHeight} CSS px\nSDK 输入 ${r.width??'未知'} × ${r.height??'未知'} CSS px / 有效 ${r.valid??'未知'}\nRuntime 归一化 ${d?.width??'未知'} × ${d?.height??'未知'} / 有效 ${d?d.geometryAvailable?'是':'否':'未知'}\n分类 ${d?(d.classification??'待稳定'):unknown}；动作 ${d?.action??unknown}`;}).join('\n\n'):'无触点')+'\n\n'+counters;
};
setInterval(()=>{if(!runtime?.__touchAcceptance)return;try{diagnostic=runtime.__touchAcceptance();const value=JSON.stringify(diagnostic);if(value!==lastDiagnostic){lastDiagnostic=value;out({kind:'runtime-state',...diagnostic,contacts:diagnostic.contacts.map(c=>({...c,contactGroup:rows.get(Number(c.pointer))?.group??null,contactRound:rows.get(Number(c.pointer))?.round??null}))});}display();}catch(error){diagnostic=null;out({kind:'diagnostic-error',error:String(error)});}},80);
window.__AXIOM_ACCEPTANCE_INPUT__=fact=>{const row=rows.get(fact.pointer);if(row){row.width=fact.width;row.height=fact.height;row.valid=fact.geometryAvailable?'是':'否';}out({kind:'sdk-input',pointer:fact.pointer,contactGroup:row?.group??null,contactRound:row?.round??null,phase:fact.phase,width:fact.width,height:fact.height,geometryAvailable:fact.geometryAvailable,unit:'CSS px',classification:null,action:null,writers:null,erasers:null});display();};
for(const type of ['pointerdown','pointermove','pointerup','pointercancel'])host.addEventListener(type,event=>{
 if(!event.isTrusted)return;
 let row=rows.get(event.pointerId);if(type==='pointerdown'||!row){row={id:event.pointerId,type:event.pointerType,group:$('group').value,round:Number($('round').value)};rows.set(event.pointerId,row);}
 Object.assign(row,{rawWidth:event.width,rawHeight:event.height});out({kind:'platform-input',type,pointer:event.pointerId,contactGroup:row.group,contactRound:row.round,pointerType:event.pointerType,rawWidth:event.width,rawHeight:event.height,unit:'CSS px',dpr:devicePixelRatio,isTrusted:true});
 display();if(type==='pointerup'||type==='pointercancel')setTimeout(()=>{if(rows.get(event.pointerId)===row)rows.delete(event.pointerId);display();},1000);
},{capture:true});
const patch=()=>({penFingerMode:$('pen').value,palmMode:$('palm').value,stylusThreshold:{width:Number($('sw').value),height:Number($('sh').value)},palmThreshold:{width:Number($('pw').value),height:Number($('ph').value)},palmEraser:{size:Number($('size').value),minMoveDistance:Number($('move').value)}});
const fields=p=>{ $('pen').value=p.penFingerMode;$('palm').value=p.palmMode;$('sw').value=p.stylusThreshold.width;$('sh').value=p.stylusThreshold.height;$('pw').value=p.palmThreshold.width;$('ph').value=p.palmThreshold.height;$('size').value=p.palmEraser.size;$('move').value=p.palmEraser.minMoveDistance;};
async function apply(){const result=await runtime.setTouchPolicy(patch());fields(result);$('status').textContent='参数已应用到新触点';out({kind:'policy',policy:result});}
async function open(restore){
 runtime=await createRuntime({mount:host,documentId,permission:'localSingleUser',...(restore?{restore}:{}),onError:e=>out({kind:'sdk-error',code:e.code})});
 const info=runtime.readBuildInfo();const version=info.sourceRevision.slice(0,9);$('app-title').textContent=`Axiom 触控验收 · Electron + Web/WASM · 版本 ${version}`;document.title=`Axiom 触控验收 · ${version}`;$('build').textContent=`SDK ${info.sdkVersion}；源码 ${info.sourceRevision}；构建 ${info.platform}；dirty=${info.dirty}`;out({kind:'build',info});
}
async function seed(){
 if(runtime)await runtime.close();rows.clear();display();documentId=crypto.randomUUID().replaceAll('-','');await open();
 const rect=host.getBoundingClientRect(),w=rect.width,h=rect.height,sx=Math.max(65,Math.min(w-220,w*.70));sampleShape={x:sx+45,y:85};
 for(const [i,color] of [[0,[.08,.12,.18,1]],[1,[.08,.25,.75,1]],[2,[.15,.48,.28,1]]]){
  const y=Math.max(70,Math.min(h*.45,140+i*38));await runtime.submitStroke({brush:{size:14,color,pressureSource:1},samples:[{x:50,y,tMs:0},{x:Math.max(160,Math.min(w*.66,sx-20)),y,tMs:32}]});
 }
 const shape=await runtime.createShape({kind:'rectangle',bounds:{x:sx,y:50,width:90,height:70},style:{fill:[.9,.94,1,1],stroke:[.16,.29,.56,1],strokeWidth:2}});
 await runtime.text.edit(shape.objectId);await runtime.text.replace('Shape label');await runtime.text.finish();
 await runtime.createShape({kind:'ellipse',bounds:{x:sx+110,y:50,width:90,height:70},style:{fill:[.88,.96,.9,1],stroke:[.15,.45,.25,1],strokeWidth:2}});
 await runtime.createSticky({size:100,x:sx,y:150});
 await runtime.text.replace('Note text');await runtime.text.finish();
 await runtime.createTextObject({x:sx+110,y:150,width:100,content:'Text sample'});
 await runtime.selectTool('ink');fields(runtime.getTouchPolicy());$('status').textContent='样例就绪：上方为旧笔迹、图形与便签，下方留给新书写';out({kind:'seed',generation:runtime.readState().generation});window.acceptance?.ready({build:runtime.readBuildInfo(),objects:runtime.readState().objects});
}
async function save(){const state=runtime.readState();if(state.activeContacts||state.pending?.intents.length)throw Error('请先抬起所有触点，等待写入完成');const snap=await runtime.captureSnapshot({generation:state.generation,documentRevision:'1',recoveryFrontier:frontier});stored={documentId,metadata:{documentRevision:'1',recoveryFrontier:frontier,checkpointDigest:snap.checkpointDigest,resourceBinding:'1'},bytes:Array.from(snap.bytes)};if(window.acceptance)await window.acceptance.save(stored);$('status').textContent='已保存本地快照';out({kind:'saved',generation:state.generation,objects:state.objects});}
$('preset').onclick=()=>run(async()=>{$('pen').value='separated';$('palm').value='smartEraser';await apply();});$('apply').onclick=()=>run(apply);
$('defaults').onclick=()=>run(async()=>{fields(await runtime.resetTouchPolicy());$('status').textContent='已恢复统一 + 关闭';out({kind:'reset-policy'});});$('seed').onclick=()=>run(seed);
$('finish-text').onclick=()=>run(()=>runtime.text.finish());$('undo').onclick=()=>run(()=>runtime.undo());$('redo').onclick=()=>run(()=>runtime.redo());$('save').onclick=()=>run(save);
$('reopen').onclick=()=>run(async()=>{await save();const policy=runtime.getTouchPolicy(),before=runtime.readState().objects;await runtime.close();documentId=stored.documentId;await open({metadata:stored.metadata,bytes:new Uint8Array(stored.bytes)});await runtime.setTouchPolicy(policy);const after=runtime.readState().objects;if(before!==after)throw Error('重开对象数不一致');$('status').textContent=`已重开，保留 ${after} 个对象`;out({kind:'reopened',before,after});});
$('pen').onchange=$('palm').onchange=()=>run(apply);
// Development-only hidden Electron smoke. Events are synthetic and never count
// as field touch or native IME evidence. It exercises this host's real canvas,
// Runtime, focus carrier, composition adapter, history and ink tool.
window.__axiomTextSmoke=async()=>{
 const checks=[],wait=()=>new Promise(resolve=>setTimeout(resolve,25));
 const until=async(fn,label)=>{for(let i=0;i<400;i++){if(fn())return;await wait()}throw Error('timeout '+label)};
 try{
  await runtime.setTouchPolicy({penFingerMode:'separated',palmMode:'off'});const ink=runtime.readState().tool,c=runtime.canvas;
  const settle=()=>until(()=>{const s=runtime.readState();return !s.activeContacts&&!s.pending?.intents.length&&s.lastCommit.presentedGeneration===s.generation},'settle');
  const emit=(type,id,x,y,kind='touch',size=8)=>{const b=c.getBoundingClientRect();c.dispatchEvent(new PointerEvent(type,{pointerId:id,pointerType:kind,width:size,height:size,pressure:.5,clientX:b.left+x,clientY:b.top+y,buttons:type==='pointerup'?0:1,bubbles:true,cancelable:true}))};
  c.setPointerCapture=()=>{};c.hasPointerCapture=()=>false;c.focus({preventScroll:true});
  for(const id of [901,902]){emit('pointerdown',id,sampleShape.x,sampleShape.y);emit('pointerup',id,sampleShape.x,sampleShape.y);await settle()}
  await until(()=>runtime.text.read().phase===1,'enter selected text');const carrier=host.querySelector('textarea[aria-label="Canvas text input"]');
  await until(()=>document.activeElement===carrier&&runtime.text.read().geometry.available,'caret and focus');checks.push('selected shape editor, caret and input focus');
  for(const [type,data] of [['compositionstart',''],['compositionupdate','验收'],['compositionend','验收']])carrier.dispatchEvent(new CompositionEvent(type,{data,bubbles:true}));
  await until(()=>String.fromCharCode(...runtime.text.read().projection).includes('验收'),'Chinese composition');checks.push('Chinese composition committed');
  carrier.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',ctrlKey:true,bubbles:true,cancelable:true}));
  await until(()=>runtime.text.read().phase===0,'finish');await settle();if(runtime.readState().tool!==ink)throw Error('ink tool changed');
  await runtime.undo();await runtime.redo();await settle();checks.push('finish preserves ink and text undo/redo');
  emit('pointerdown',903,sampleShape.x,sampleShape.y);emit('pointerup',903,sampleShape.x,sampleShape.y);await until(()=>runtime.text.read().phase===1,'reopen selected label');
  if(!String.fromCharCode(...runtime.text.read().projection).includes('验收'))throw Error('redo did not restore text');
  await runtime.text.finish();const before=runtime.readState().generation;emit('pointerdown',904,40,host.clientHeight-50,'pen',2);emit('pointermove',904,150,host.clientHeight-50,'pen',2);emit('pointerup',904,150,host.clientHeight-50,'pen',2);await settle();
  if(BigInt(runtime.readState().generation)!==BigInt(before)+1n)throw Error('pen did not commit');checks.push('reopen text and write with pen');return {ok:true,checks};
 }catch(error){return {ok:false,error:String(error),checks}}
};
run(seed);

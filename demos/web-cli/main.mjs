import {createController, createWebCommandClient} from './sdk/axiom.mjs';
import {createCli, completions, HELP} from './cli.mjs';

const $ = id => document.getElementById(id);
const output = $('output'), input = $('input'), run = $('run');
const log = value => { output.textContent += `${typeof value === 'string' ? value : JSON.stringify(value,null,2)}\n`; output.scrollTop=output.scrollHeight; };
const exampleShape = {id:'10000000000000000000000000000001',kind:'shape',shape:'rectangle',transform:[1,0,0,1,60,60],width:130,height:90,style:{fill:[0.25,0.65,0.9,1],stroke:[0.05,0.1,0.2,1],fillEnabled:true,strokeEnabled:true,strokeWidth:2,opacity:1}};
const example = `# Grant Board A read and write above, then run.\nselect A\nread\npatch ${JSON.stringify([{action:'add',after:exampleShape}])}\nread\npreview`;
const download = (name,blob) => {const url=URL.createObjectURL(blob);const a=document.createElement('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);};
let cli, history=[], historyIndex=0, previewUrl;
try {
  const client=createWebCommandClient(), boards=new Map();
  for (const [name,lower,id] of [['A','a','11111111111111111111111111111111'],['B','b','22222222222222222222222222222222']]) {
    const controller=await createController({mount:$(`board-${lower}`),documentId:id,permission:'localSingleUser'});
    const target={sessionId:'web-cli-playground',canvasId:name,connectionId:crypto.randomUUID()};
    client.register({target,controller,authorize:permission => $(lower+'-read').checked && (permission==='read' || $(lower+'-write').checked)});
    boards.set(name,{target,controller});
  }
  cli=createCli({client,boards,onPreview:png=>{if(previewUrl)URL.revokeObjectURL(previewUrl);previewUrl=URL.createObjectURL(new Blob([png.bytes],{type:png.mimeType}));$('preview').src=previewUrl;$('preview').parentElement.open=true;},onExport:(type,value)=>download(type==='png'?'axiom-board.png':'axiom-scene.json',type==='png'?new Blob([value.bytes],{type:value.mimeType}):new Blob([JSON.stringify(value,null,2)],{type:'application/json'}))});
  for(const id of ['a-read','a-write','b-read','b-write']) $(id).addEventListener('change',()=>cli.invalidate());
  $('status').textContent='Ready · grants are off'; run.disabled=false;
  log('Grant access above. Type help or load the example.');
  // A test can drive the same visible controls; no private SDK objects are exposed.
} catch(error) { $('status').textContent='SDK failed to start'; log(error.stack||String(error)); }

$('help').onclick=()=>log(HELP);
$('example').onclick=()=>{input.value=example;input.focus();};
$('clear').onclick=()=>{output.textContent='';};
run.onclick=async()=>{
  const text=input.value;if(!text.trim())return;
  history.push(text);historyIndex=history.length;run.disabled=true;
  try {const result=await cli.batch(text,event=>log(event));$('selection').textContent=cli.selected?`Selected: ${cli.selected}`:'No board selected';if(result.status==='stopped')log('Stopped. Read the selected board and reconcile before another write.');}
  finally {run.disabled=false;}
};
input.addEventListener('keydown',event=>{
  if(event.key==='Tab' && !input.value.includes('\n')) {const matches=completions(input.value.trim());if(matches.length===1){event.preventDefault();input.value=matches[0]+' ';}else if(matches.length>1){event.preventDefault();log(matches.join('  '));}}
  if((event.key==='ArrowUp'||event.key==='ArrowDown') && !input.value.includes('\n')) {event.preventDefault();historyIndex=Math.max(0,Math.min(history.length,historyIndex+(event.key==='ArrowUp'?-1:1)));input.value=history[historyIndex]||'';}
  if((event.ctrlKey||event.metaKey)&&event.key==='Enter'){event.preventDefault();run.click();}
});

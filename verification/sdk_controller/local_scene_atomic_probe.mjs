// Opt-in regression for a local private Scene JSON file. Never prints its content.
import {readFile} from 'node:fs/promises';
import {spawn} from 'node:child_process';
import {createInterface} from 'node:readline';
import {createTransportController} from '../../sdk/api/internal/transport.mjs';

const host=process.argv[2], path=process.env.AXIOM_LOCAL_SCENE;
if(!host || !path)throw Error('Set AXIOM_LOCAL_SCENE and provide the native transport host');
const scene=JSON.parse(await readFile(path,'utf8'));
const shapes={version:1,objects:scene.objects.filter(o=>o.kind==='shape')};
const check=(value,label)=>{if(!value)throw Error(label);};
const project=o=>{
  const v=structuredClone(o);
  if(v.kind==='shape'){
    const s=v.style;s.fill=s.fillEnabled?s.fill.map(Math.fround):null;s.stroke=s.strokeEnabled?s.stroke.map(Math.fround):null;
    s.strokeWidth=s.strokeEnabled?Math.fround(s.strokeWidth):null;s.opacity=Math.fround(s.opacity);
  }
  return v;
};
const equal=(a,b)=>{
  if(a===b)return true;
  if(Array.isArray(a)&&Array.isArray(b))return a.length===b.length&&a.every((v,i)=>equal(v,b[i]));
  if(a&&b&&typeof a==='object'&&typeof b==='object')return Object.keys(a).length===Object.keys(b).length&&Object.keys(a).every(k=>Object.hasOwn(b,k)&&equal(a[k],b[k]));
  return false;
};
const matches=async (sdk,expected=shapes)=>{
  const value=(await sdk.exportSceneJson()).scene.objects;
  return value.length===expected.objects.length && value.every((o,i)=>equal(project(o),project(expected.objects[i])));
};
function session() {
  const child=spawn(host,[],{stdio:['pipe','pipe','ignore']});
  const waiting=[];createInterface({input:child.stdout}).on('line',line=>waiting.shift()?.(JSON.parse(line)));
  const raw=(command,args={},bytes)=>new Promise(resolve=>{
    waiting.push(r=>{if(r.bytes)r.bytes=new Uint8Array(r.bytes);resolve(r);});
    child.stdin.write(JSON.stringify({request:{command,...args},bytes:bytes?Array.from(bytes):[]})+'\n');
  });
  const sdk=createTransportController({owner:'local-probe',version:'local',request:raw,subscribe(){return()=>{};},close:()=>raw('close')});
  return {sdk,raw,stop:async()=>{child.stdin.end();await new Promise(r=>child.once('exit',r));}};
}
const documentId='19300000000000000000000000000005';
const a=session(), b=session(), c=session(), d=session();
try {
  check((await d.raw('open',{documentId,builtinFonts:false})).ok,'legacy open');
  await d.sdk.multi.setPermission('localSingleUser');await d.sdk.data.attach({capacity:4096});
  const legacy=await d.sdk.importSceneJson(scene,{basis:await d.sdk.readSceneBasis()});
  check(legacy.status==='applied' && legacy.results.length===scene.objects.length &&
    (await d.sdk.data.status()).pending===scene.objects.length && await matches(d.sdk,scene),'legacy full scene import');
  check((await a.raw('open',{documentId,builtinFonts:false})).ok,'open');
  await a.sdk.multi.setPermission('localSingleUser');await a.sdk.data.attach({capacity:4});
  const initial=await a.sdk.readState(), basis=await a.sdk.readSceneBasis();
  const initialPort=await a.sdk.data.status();
  const untouched=async()=>{
    const state=await a.sdk.readState();
    return ['generation','objects','canUndo','canRedo','selectionRevision','selected'].every(k=>equal(state[k],initial[k])) &&
      equal(await a.sdk.data.status(),initialPort) && (await a.sdk.readSceneIndex()).objects.length===0;
  };
  let rejected=false;
  try {await a.sdk.importSceneJsonAtomic(scene,{basis});}catch(e){rejected=e.code==='UNSUPPORTED_ATOMIC';}
  check(rejected && await untouched(),'mixed batch rejection');
  for(const index of [0,Math.floor(shapes.objects.length/2),shapes.objects.length-1]) {
    const invalid=structuredClone(shapes);invalid.objects[index].width=-1;rejected=false;
    try {await a.sdk.importSceneJsonAtomic(invalid,{basis});}catch(e){rejected=e.code==='INVALID_OBJECT';}
    check(rejected && await untouched(),'invalid batch preflight');
  }
  const duplicate=structuredClone(shapes);duplicate.objects.at(-1).id=duplicate.objects[0].id;rejected=false;
  try {await a.sdk.importSceneJsonAtomic(duplicate,{basis});}catch(e){rejected=e.code==='DUPLICATE_ID';}
  check(rejected && await untouched(),'duplicate batch preflight');
  const result=await a.sdk.importSceneJsonAtomic(shapes,{basis});
  check(result.status==='applied' && (await a.sdk.data.status()).pending===1 && await matches(a.sdk),'atomic shape import');
  const packet=await a.sdk.data.readNext();check(packet?.bytes?.length>0,'operation packet');
  check((await b.raw('open',{documentId,builtinFonts:false})).ok,'open replay');
  await b.sdk.applyReplayOperation(packet.bytes);check(await matches(b.sdk),'operation replay');
  const snapshot=await a.sdk.captureSnapshot({generation:result.generation,documentRevision:'1',recoveryFrontier:[8,1,16,1,24,1]});
  check((await c.raw('open',{documentId,builtinFonts:false,restore:{documentRevision:'1',recoveryFrontier:[8,1,16,1,24,1],checkpointDigest:snapshot.checkpointDigest,resourceBinding:'1'}},snapshot.bytes)).ok,'snapshot reopen');
  check(await matches(c.sdk),'snapshot content');
  await a.sdk.undo();check((await a.sdk.readSceneIndex()).objects.length===0,'single undo');
  await a.sdk.redo();check(await matches(a.sdk),'single redo');
  console.log(JSON.stringify({status:'PASS',mixedCount:scene.objects.length,shapeCount:shapes.objects.length,checks:['legacy-full-ordered-content','mixed-reject-zero-write','invalid-first-middle-last-and-duplicate','single-operation','ordered-content','operation-replay','snapshot-reopen','single-undo-redo']}));
} finally {await Promise.all([a.stop(),b.stop(),c.stop(),d.stop()]);}

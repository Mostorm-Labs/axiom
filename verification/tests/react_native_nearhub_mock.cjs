// Mocked bridge: validates the public controller protocol, not a real RN runtime.
const fs=require('node:fs'),path=require('node:path'),ts=require('typescript');
const source=fs.readFileSync(path.join(__dirname,'../../sdk/react-native/src/controller.ts'),'utf8');
const js=ts.transpileModule(source,{compilerOptions:{module:ts.ModuleKind.CommonJS,target:ts.ScriptTarget.ES2022}}).outputText;
class AxiomError extends Error { constructor(code,message){super(message||code);this.code=code;} }
let actionLog=[],chunks=[],converted=0,complete=false;
const native={createSession:async()=> '1'.repeat(32),request:async()=>'{"ok":true,"value":{}}',close:async()=>{},
 async importLegacyJson(session,action,bytes){
  actionLog.push([action,bytes.length]);
  if(action===1){converted=0;complete=false;}
  if(action===6)chunks=[];
  if(action===7)chunks.push(Uint8Array.from(bytes));
  if(action===8){const all=Buffer.concat(chunks.map(x=>Buffer.from(x)));converted+=JSON.parse(all.toString()).rows.length;}
  if(action===3)complete=true;
  return JSON.stringify(action===4&&complete?{ok:true,phase:'completed',report:{converted,skipped:[],degradations:[]}}:
    {ok:true,phase:'scanning',readyForInput:true,processed:converted,total:null});
 }};
const mockRequire=id=>{
 if(id==='react-native')return {Platform:{OS:'android'}};
 if(id==='./specs/NativeAxiom')return {default:native};
 if(id.endsWith('/api/axiom.mjs'))return {AxiomError,SDK_VERSION:'2.3.0.0'};
 if(id.endsWith('/internal/transport.mjs'))return {createTransportController:o=>({close:o.close})};
 if(id.endsWith('/internal/values.mjs'))return {copyDiagnosticsOptions:x=>x,copyValue:x=>x};
 if(id.endsWith('/internal/managed-fonts.mjs'))return {fontAssetSource:()=>({})};
 throw Error('unexpected dependency '+id);
};
const mod={exports:{}};new Function('require','module','exports',js)(mockRequire,mod,mod.exports);
(async()=>{const c=await mod.exports.createNativeController({documentId:'1'.repeat(32),permission:'localSingleUser'});
 const rows=Array.from({length:1000},(_,i)=>({status:0,data:{id:String(i),padding:'汉'.repeat(400)}}));
 const bytes=new TextEncoder().encode(JSON.stringify({version:1,rows})),report=await c.importLegacyJson(bytes);
 if(report.converted!==1000||!actionLog.some(x=>x[0]===6)||!actionLog.some(x=>x[0]===8)||
    actionLog.filter(x=>x[0]===7).some(x=>x[1]>65536))throw Error('bad chunk protocol');
 const iter=await c.beginLegacyImport();const small=new TextEncoder().encode(JSON.stringify({version:1,rows:[{status:0,data:{id:'a'}}]}));
 await iter.append(small);await iter.append(small);const progress=await iter.progress();
 if(progress.processed!==2)throw Error('progress did not reflect both batches');
 const second=await iter.finish();if(second.converted!==2)throw Error('batch finish mismatch');
 const cancel=await c.beginLegacyImport();await cancel.cancel();
 if(!actionLog.some(x=>x[0]===5))throw Error('cancel not forwarded');
 const aborted=new AbortController();aborted.abort();let wasCancelled=false;
 try {await c.importLegacyJson(small,{signal:aborted.signal});}catch(e){wasCancelled=e.code==='CANCELLED';}
 if(!wasCancelled)throw Error('pre-cancel not rejected');
 await c.close();console.log(JSON.stringify({rows:report.converted,sourceBytes:bytes.length,fragments:actionLog.filter(x=>x[0]===7).length,maxFragment:Math.max(...actionLog.filter(x=>x[0]===7).map(x=>x[1])),mockNative:true}));
})().catch(e=>{console.error(e);process.exitCode=1});

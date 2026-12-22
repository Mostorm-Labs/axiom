'use strict';
const protobuf=require('protobufjs');
require('protobufjs/ext/descriptor');
const fs=require('node:fs');
const path=require('node:path');
const {spawnSync}=require('node:child_process');
const {performance}=require('node:perf_hooks');
const assert=require('node:assert/strict');
const [descriptor,dir,nativeVerify]=process.argv.slice(2);
if(!nativeVerify) throw new Error('usage: node compare.cjs <descriptor.pb> <fixtures-dir> <native-fixture-executable>');
const root=protobuf.Root.fromDescriptor(fs.readFileSync(descriptor));
const Operation=root.lookupType('auditoryworks.axiom.v1.Operation');
const specs=[['size_single',1000],['size_batch',100],['stroke_128',100],['stroke_2048',10],['stroke_16384',2]];
function edit(op,stroke) {
  if(!stroke) op.payload.setObjectSize.items[0].width+=1;
  else {const c=op.payload.addStroke.object.content.compactStroke; const copy=Buffer.from(c.positionsLe);copy.writeDoubleLE(copy.readDoubleLE(0)+1,0);c.positionsLe=copy;}
}
let sink=0;
console.log('sample,bytes,edited_bytes,mode,iterations,median_us_batch_mean,p95_us_batch_mean,ops_per_sec,MiB_per_sec');
for(const [name,iterations] of specs) {
 const original=fs.readFileSync(path.join(dir,name+'.bin')), stroke=name.startsWith('stroke');
 const typed=Operation.decode(original);
 const round=Buffer.from(Operation.encode(typed).finish());
 assert.deepEqual(round,original,`${name} original roundtrip`);
 const changed=Operation.decode(original);edit(changed,stroke);
 const edited=Buffer.from(Operation.encode(changed).finish()), reread=Operation.decode(edited);
 if(stroke) assert.equal(Buffer.from(reread.payload.addStroke.object.content.compactStroke.positionsLe).readDoubleLE(0),1);
 else assert.equal(reread.payload.setObjectSize.items[0].width,22);
 const editedPath=path.join(dir,name+'.edited.bin');fs.writeFileSync(editedPath,edited);
 const verify=spawnSync(nativeVerify,['verify',editedPath],{encoding:'utf8'});
 if(verify.status!==0) throw new Error(name+' Axiom verification failed: '+verify.status+' '+verify.stdout+' '+verify.stderr);
 console.error(name+' Axiom '+verify.stdout.trim());
 for(const mode of ['encode','decode','edit_encode']) {
  const loop=n=>{for(let i=0;i<n;++i) {if(mode==='encode'){const out=Operation.encode(typed).finish();sink+=out.length+out[0];}else{const value=Operation.decode(original);if(mode==='decode')sink+=value.schemaVersion;else{edit(value,stroke);const out=Operation.encode(value).finish();sink+=out.length+out[0];}}}};
  const warmUntil=performance.now()+200; do {loop(Math.max(5,Math.floor(iterations/10)));} while(performance.now()<warmUntil); const times=[];
  for(let j=0;j<31;++j){const start=performance.now();loop(iterations);times.push((performance.now()-start)*1000/iterations);}
  times.sort((a,b)=>a-b);const median=times[15];
  console.log([name,original.length,edited.length,mode,iterations,median.toFixed(3),times[29].toFixed(3),(1e6/median).toFixed(1),(original.length*1e6/median/1048576).toFixed(3)].join(','));
 }
}
console.error('sink='+sink);

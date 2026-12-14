// One deterministic workload for the native RN Demo and the browser WASM Demo.
import fixtures from './fixtures.json';
export const sleep = ms => new Promise(resolve => setTimeout(resolve,ms));
const now = () => performance.now();
const requireThat = (yes, why) => {if (!yes) throw Error(why);};
export async function waitUntil(what, predicate, budget=10000) {
  const until=now()+budget;
  do {
    if (await predicate()) return;
    await sleep(25);
  } while (now()<until);
  throw Error('timeout: '+what);
}
function cameraChanged(a,b) {
  return ['scale','x','y'].some(k=>Math.abs(a[k]-b[k])>.00001);
}

export async function exercise({config,platform,bridge,open,close,check,progress}) {
  const [run,duration,objects,profile,layout='grouped'] = config.split(':');
  const seconds=Number(duration), target=Number(objects);
  const diagnostics=profile==='default'?{}:{diagnostics:{cacheProfile:profile}};
  let started=now(), sampled=-Infinity, phase='startup', step='open';
  let c, count=0, index=0, frameId, lastFrame=0, frameIntervals=[], stopPreview, previewFault;

  const elapsed=()=>Math.floor(now()-started);
  let tail=Promise.resolve();
  function emit(kind, fields={}, terminal=false) {
    const line=JSON.stringify({kind,t:elapsed(),phase,...fields});
    tail=tail.then(()=>bridge.record(line,terminal));
    return tail;
  }
  function frame(ts) {
    if(lastFrame && ts>lastFrame) frameIntervals.push(Math.round((ts-lastFrame)*10)/10);
    lastFrame=ts;
    frameId=requestAnimationFrame(frame);
  }
  async function sample(force=false) {
    if(!force && elapsed()-sampled<5000) return;
    sampled=elapsed();
    const usage=await bridge.metrics();
    const intervals=frameIntervals;
    frameIntervals=[];
    const total=intervals.reduce((v,x)=>v+x,0);
    intervals.sort((a,b)=>a-b);
    const cache=await c.diagnostics.readCacheUsage();
    await emit('sample',{...usage,objects:count,cache,
      rafHz:total?Math.round(intervals.length*10000/total)/10:null,
      rafP95:intervals[Math.ceil(.95*intervals.length)-1]??null});
    progress('Axiom · '+platform+' · '+phase+' · '+count+' objects · '+Math.floor(elapsed()/1000)+' s');
  }
  async function phaseStart(name) {
    phase=step=name;
    await emit('phase',{objects:count});
  }
  async function verify(expected, presented=true) {
    let state;
    await waitUntil(step+' presentation',async()=>{
      check();
      if(previewFault) throw previewFault;
      state=await c.readState();
      requireThat(state.objects===expected,step+' objects '+state.objects+' vs '+expected);
      requireThat(state.activeContacts===0 && state.surface.available,'contact or surface lost');
      return !presented || state.generation===state.lastCommit.presentedGeneration;
    },20000);
    count=state.objects;
    return state;
  }
  async function op(name,task,delta=0) {
    check();
    step=name;
    const begin=now();
    const result=await task();
    const commitMs=Math.ceil(now()-begin);
    const state=await verify(count+delta);
    await emit('op',{index:++index,action:name,objects:count,delta,generation:state.generation,
      commitMs,presentMs:Math.ceil(now()-begin)});
    await sample();
    return result;
  }
  async function observe(epoch) {
    const host=c.androidInkPreview??c.windowsInkPreview;
    if(!host) {
      requireThat(platform!=='android','missing preview host');
      return;
    }
    const states=[];
    stopPreview=host.subscribe(event=>{
      const {status,reason,recoveryCount,settings}=event;
      if (JSON.stringify(event)===JSON.stringify(states[states.length-1])) previewFault=Error('duplicate preview event');
      if (!Number.isInteger(recoveryCount) || recoveryCount < (states[states.length-1]?.recoveryCount??0))
        previewFault=Error('invalid recovery counter');
      states.push(event);
      emit('preview',{epoch,status,reason,recoveryCount,enabled:settings?.enabled});
    });
    const initial=await host.read();
    await waitUntil('initial preview',()=>states.length>0);
    requireThat(initial.settings.enabled && initial.settings.brushMode==='round','unexpected preview defaults');
    if(platform==='android') requireThat(initial.settings.refreshStrategy==='surface','unsafe strategy');
    if (initial.status==='unsupported')
      requireThat(initial.reason==='deviceUnsupported' && initial.recoveryCount===0,'device fallback');
    for(const enabled of [false,true]){
      const before=states.length;
      const value=await host.configure({enabled});
      await waitUntil('preview change',()=>states.length>before && states[states.length-1]?.settings?.enabled===enabled);
      requireThat(value.recoveryCount===initial.recoveryCount,'ordinary toggle counted as recovery');
      if(initial.status==='unsupported') requireThat(value.status==='unsupported' && value.reason==='deviceUnsupported','fallback toggle');
    }
    if (epoch===1) {
      stopPreview();stopPreview();
      const prior=states.length;
      await host.configure({enabled:false});
      await c.dispatchEvents();
      await host.configure({enabled:true});
      requireThat(states.length===prior,'callback after unsubscribe');
    }
  }
  async function navigate() {
    step='navigate';
    const a=await c.readState();
    const begin=now();
    await c.panBy(33,-22);
    // zoomAt takes an absolute scale. Keep the fitted document in view,
    // including after a milestone has changed the starting zoom.
    await c.zoomAt(110,110,a.camera.scale*1.12);
    await sleep(30);
    const b=await verify(count);
    requireThat(cameraChanged(a.camera,b.camera) && b.camera.scale>a.camera.scale,'camera did not change');
    await c.zoomAt(110,110,a.camera.scale);
    const current=(await c.readState()).camera;
    await c.panBy(current.x-a.camera.x,current.y-a.camera.y);
    const after=await verify(count);
    requireThat(a.generation===b.generation && a.generation===after.generation &&
      a.canUndo===after.canUndo && a.canRedo===after.canRedo,'navigation changed content or history');
    requireThat(after.camera.scale===a.camera.scale && Math.abs(after.camera.x-a.camera.x)<.001 &&
      Math.abs(after.camera.y-a.camera.y)<.001,
      'camera drift '+JSON.stringify([a.camera,after.camera]));
    await emit('navigation',{objects:count,ms:Math.round(now()-begin),generation:after.generation,
      camera:a.camera,zoomedScale:b.camera.scale,restored:after.camera});
    await sample();
  }
  async function paintBackground(mode) {
    const before=await c.readBackground();
    await op('background',()=>c.setBackground({...before,mode}));
    requireThat((await c.readBackground()).mode===mode,'background mismatch');
  }
  const paste=(key,offset)=>c.pasteObjects(new Uint8Array(fixtures[key]),{offset});

  try {
    requireThat(/^[a-f0-9]{16}$/.test(run) && seconds>=10 && seconds<=86400 &&
      Number.isInteger(target) && target>=100 && target<=10000,'invalid run options');
    c=await open(diagnostics);
    const build=await c.readBuildInfo();
    requireThat(build.sdkVersion===fixtures.sdk && build.sourceRevision===fixtures.revision,'fixture / SDK mismatch');
    started=now(); frameId=requestAnimationFrame(frame);
    await emit('start',{run,seconds,target,layout,platform,navigation:'roundTrip',sdk:build.sdkVersion,revision:build.sourceRevision,
      dirty:build.dirty,profile:(await c.diagnostics.readCacheProfile()).profile});
    await verify(0,false);
    await sample(true);
    await observe(1);
    await phaseStart('edit');
    await op('rectangle',()=>paste('single',[0,0]),1);
    const initial=await c.readSelection();
    requireThat(initial.count===1,'rectangle selection');
    await op('style',()=>c.appearance.patch({roughness:1.2,enabled:true,cornerRadius:8,
      strokeWidth:3,fillKind:'solid',fill:[.6,.82,.97,1]}));
    requireThat(Math.abs((await c.appearance.read()).values.roughness-1.2)<.001,'appearance readback');
    await op('resize',()=>c.resizeSelection(85,70));
    await op('move',()=>c.transformSelection([1,0,0,1,20,15]));
    await op('duplicate',()=>c.duplicateSelection({offset:[120,0]}),1);
    requireThat((await c.readSelection()).primary!==initial.primary,'duplicate ID');
    await op('delete',()=>c.deleteSelection(),-1);
    await op('undo',()=>c.undo(),1);
    await op('redo',()=>c.redo(),-1);
    await op('ink',()=>paste('ink',[70,-240]),1);
    const connector=await op('connector',()=>c.createConnector({start:{point:[30,210]},
      end:{point:[210,310]},routing:1,endArrow:true}),1);
    await op('curve',()=>c.setConnectorRouting({objectId:connector.objectId,routing:3,bend:.24}));
    const table=await op('table',()=>c.table.create({x:280,y:120,rows:2,columns:2}),1);
    await op('row',()=>c.table.insertRow({objectId:table.objectId,index:1}));
    await op('sticky',()=>c.createSticky({size:100,x:510,y:100}),1);
    for(const mode of ['grid','dots','notebook','parchment','plain','grid']) await paintBackground(mode);
    await navigate();
    async function checkContent(rows=3) {
      const shape=await c.readConnector(connector.objectId);
      const cells=await c.table.read(table.objectId);
      requireThat(shape.available && shape.routing===3 && cells.available && cells.rows.length===rows &&
        (await c.readBackground()).mode==='grid','connector, table or background changed');
    }
    await checkContent();
    await phaseStart('restore');
    const prior=await verify(count);
    const metadata={generation:prior.generation,documentRevision:'1',recoveryFrontier:[8,1,16,1,24,1]};
    const checkpoint=await c.captureSnapshot(metadata);
    requireThat(checkpoint.bytes.length>0,'empty checkpoint');
    const png=async()=>c.exportImage({format:'png',bounds:[0,0,680,480],scale:.5});
    const samePNG=(a,b)=>a.bytes.length>8 && a.bytes[0]===137 && b.bytes.length===a.bytes.length &&
      a.bytes.every((v,i)=>b.bytes[i]===v);
    const before=await png();
    c=await open({...diagnostics,documentId:prior.documentId,restore:{bytes:checkpoint.bytes,
      metadata:{...metadata,checkpointDigest:checkpoint.checkpointDigest,resourceBinding:'55'}}});
    const restored=await verify(count);
    requireThat(restored.documentId===prior.documentId && !restored.canUndo,'restore identity/history');
    await observe(2);
    await checkContent();
    const after=await png();
    requireThat(samePNG(before,after),'PNG changed on restore');
    await emit('restored',{objects:count,snapshotBytes:checkpoint.bytes.length,pngBytes:before.bytes.length});
    await op('postRestore',()=>paste('single',[150,0]),1);
    await op('undo',()=>c.undo(),-1);
    await op('redo',()=>c.redo(),1);
    await phaseStart('growth');
    let batch=0;
    for (const goal of [...new Set([100,1000,5000,10000,target])].filter(x=>x<=target).sort((a,b)=>a-b)) {
      while(count<goal) {
        // A flat paste appends every shape at root, and is deliberately a separate
        // run. A grouped batch contains a group root plus 25 drawable children.
        const grouped=layout==='grouped' && goal>1000;
        const size=grouped?26:25;
        const many=goal-count>=size;
        const offset=[(batch%22)*220,410+Math.floor(batch/22)*205];
        await op(grouped && many?'groupBatch':'add',()=>paste(many?(grouped?'grouped':'batch'):'single',offset),many?size:1);
        ++batch;
        if(batch%8===0) await sleep(15);
      }
      await c.fitContent();
      await navigate();
      await checkContent();
      await emit('milestone',{objects:count});
    }
    await phaseStart('steady');
    let cycle=0;
    while(elapsed()<seconds*1000) {
      await navigate();
      if(cycle%5===0) {
        await op('ink',()=>paste('ink',[cycle%17*15,0]),1);
        await op('undo',()=>c.undo(),-1);
        await op('redo',()=>c.redo(),1);
        await op('undo',()=>c.undo(),-1);
      }
      if(cycle%10===0) {
        await paintBackground(['dots','parchment','notebook','plain','grid'][Math.floor(cycle/10)%5]);
        await c.fitContent();
      }
      if (cycle%12===0) await sample();
      await sleep(240);
      cycle++;
    }
    requireThat(cycle>0,'growth consumed the run; increase duration or reduce object target');
    if((await c.readBackground()).mode!=='grid') await paintBackground('grid');
    await checkContent();
    await verify(target);
    await sample(true);
    stopPreview?.();
    if(layout==='flat') {
      // Run after the timed window so snapshot encoding and replay don't skew steady P95.
      await phaseStart('flatCheck');
      const source=await verify(target);
      const meta={...metadata,generation:source.generation,documentRevision:'2'};
      const base=await c.captureSnapshot(meta);
      const original=await png();
      await c.data.attach({capacity:16});
      const packets=[];
      async function publish(name,task,delta=0) {
        await op(name,task,delta);
        const packet=await c.data.readNext();
        requireThat(packet?.bytes.length && packet.documentId===source.documentId &&
          packet.afterGeneration===(await c.readState()).generation,name+' missing commit');
        packets.push({operationId:packet.operationId,bytes:packet.bytes});
        await c.data.release(packet);
        requireThat((await c.data.status()).pending===0,name+' unexpected extra commit');
      }
      await publish('add',()=>paste('batch',[0,0]),25);
      await publish('undo',()=>c.undo(),-25);
      await publish('redo',()=>c.redo(),25);
      await publish('undo',()=>c.undo(),-25);
      await publish('sticky',()=>c.createSticky({size:90,x:500,y:300}),1);
      await publish('undo',()=>c.undo(),-1);
      await publish('row',()=>c.table.insertRow({objectId:table.objectId,index:1}));
      await checkContent(4);
      await publish('undo',()=>c.undo());
      await checkContent();
      await publish('redo',()=>c.redo());
      await checkContent(4);
      const edited=await png();
      requireThat(!samePNG(original,edited),'row edit not visible');
      step='flat restore';
      c=await open({...diagnostics,documentId:source.documentId,restore:{bytes:base.bytes,
        metadata:{...meta,checkpointDigest:base.checkpointDigest,resourceBinding:'55'}}});
      const peer=await verify(target);
      requireThat(peer.documentId===source.documentId && !peer.canUndo && !peer.canRedo &&
        samePNG(original,await png()),'flat restore identity, history or pixels');
      await checkContent();
      step='flat sync';
      await c.data.attach();
      const results=await c.applyRemoteOperations([...packets,packets[0]]);
      const commits=results.filter(row=>row.ok && row.commit).length;
      const duplicates=results.filter(row=>row.ok && !row.commit).length;
      const echoes=(await c.data.status()).pending;
      const synced=await verify(target);
      requireThat(results.length===packets.length+1 && commits===packets.length &&
        duplicates===1 && !results[packets.length].commit && echoes===0 &&
        !synced.canUndo && !synced.canRedo,'remote replay, retry or local echo');
      await checkContent(4);
      requireThat(samePNG(edited,await png()),'remote pixels diverged');
      await emit('flatVerified',{objects:target,snapshotBytes:base.bytes.length,
        pngBytes:edited.bytes.length,commits,duplicates,echoes});
      await sample(true);
    }
    cancelAnimationFrame(frameId);
    await close();
    await emit('finish',{objects:count,operations:index,cycles:cycle},true);
    progress('Axiom · completed · '+target+' objects');
  } catch(e) {
    cancelAnimationFrame(frameId);
    stopPreview?.();
    progress('Axiom · '+platform+' · '+step+' failed · '+count+' objects');
    await emit('error',{step,index,objects:count,message:step+' / '+String(e?.code??e)+ ' / '+String(e?.message??'')},true);
    throw e;
  }
}

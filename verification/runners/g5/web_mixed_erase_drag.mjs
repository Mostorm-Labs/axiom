// An opaque 800x480 fresh SDK board at 1.5 DPR. Only the test driver owns
// this empty document. Require real backdrop pixels before each pointer Up.
export async function checkMixedDrag(sdk, readWebGLTarget) {
  const frame = () => new Promise(requestAnimationFrame);
  const wait = async request => {
    const result = await request;
    const limit = performance.now() + 60000;
    do {
      await frame();
      const s = sdk.readState();
      if (!s.activeContacts && !s.pending.intents.length &&
          s.generation === s.lastCommit.presentedGeneration) return result;
    } while (performance.now() < limit);
    throw Error('Missing presentation');
  };
  const check = (valid, message) => { if (!valid) throw Error(message); };
  const canvas = sdk.canvas;
  const preview = document.querySelector('canvas[id$="-preview"]');
  const read = rect => {
    const result = readWebGLTarget(canvas, {role: 'canonical', rect});
    check(result.bytes, JSON.stringify(result.metadata));
    return result.bytes;
  };
  const digest = async bytes => Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256', bytes)),
    n => n.toString(16).padStart(2, '0')).join('');
  await wait(sdk.setBackground({mode: 'dots', color: [.93,.96,1,1], patternColor: [.31,.55,.77,.7]}));
  const shape = (kind,x,width,fill) => wait(sdk.createShape({kind, bounds:{x,y:40,width,height:330},
    style: {fillEnabled:true, fill, stroke:[.1,.2,.3,1], strokeWidth:4}}));
  await shape('rectangle',50,165,[.1,.5,.7,.6]);
  await shape('ellipse',200,255,[.8,.3,.1,.5]);
  await shape('triangle',320,260,[.3,.7,.2,.45]);
  const note = await wait(sdk.createSticky({size: 170, x: 360, y: 60}));
  await wait(sdk.selectTool('ink'));
  await wait(sdk.updateStickyText({objectId:note.objectId, content:'Mixed note', generation:sdk.readState().generation}));
  const table = await wait(sdk.table.create({rows:3,columns:2,x:525,y:100}));
  await wait(sdk.selectTool('ink'));
  const axes = sdk.table.read(table.objectId);
  await wait(sdk.updateTableCell({objectId:table.objectId,rowId:axes.rows[0].id,columnId:axes.columns[0].id,
    content:'Opaque cell',generation:sdk.readState().generation}));
  await wait(sdk.createTextObject({x:65,y:72,width:160,content:'Plain text'}));
  const rich = await wait(sdk.createTextObject({x:240,y:230,width:175,content:'Rich text'}));
  await sdk.text.edit(rich.objectId);
  await sdk.text.select(0,4);
  await sdk.text.format({fontSize:24,bold:true,color:[.8,.1,.1,1]});
  await wait(sdk.text.finish());
  await wait(sdk.selectTool('ink'));
  await wait(sdk.createConnector({start:{point:[40,180]},end:{point:[735,180]},routing:1,endArrow:true}));
  const square = new OffscreenCanvas(16,16), brush = square.getContext('2d');
  brush.fillStyle = '#34886a'; brush.fillRect(0,0,16,16);
  const png = new Uint8Array(await (await square.convertToBlob({type:'image/png'})).arrayBuffer());
  await wait(sdk.importImage(png,'image/png'));
  await wait(sdk.selectTool('ink'));
  const before = sdk.readState().objects;
  const backdrop = read();
  check(before >= 10 && canvas.width === 1200 && canvas.height === 720, 'Missing mixed scene');
  const brushes = [['round-handdrawn',7],['highlighter-compact-v1',1],['fountain-pen-v1',10],
    ['crayon-wax-v1',8],['chalk-compact-v1',6],['pencil-compact-v1',4],['watercolor-lite-v1',4]];
  const columns=[110,300,430,590], rows=[80,120,180,240,310];
  let clock=0;
  canvas.setPointerCapture=canvas.releasePointerCapture=()=>{};
  const point=(type,x,y)=>{
    const event = new PointerEvent('pointer'+type, {pointerId:31,pointerType:'pen',isPrimary:true,
      button:type==='move'?-1:0, buttons:type==='up'?0:1, clientX:x,clientY:y,pressure:.6,bubbles:true,cancelable:true});
    Object.defineProperty(event,'timeStamp',{value:clock+=8});
    canvas.dispatchEvent(event);
  };
  for(let i=0;i<1260;i++) {
    const limit=performance.now()+30000;
    while(sdk.readState().pending.intents.length){
      if(performance.now()>limit)throw Error('seed pending');
      await new Promise(r=>setTimeout(r,2));
    }
    const k=i%7;
    await sdk.selectBrush(...brushes[k]);
    await sdk.setInk({size:12,opacity:.5,color:k%2?[.1,.2,.8,1]:[.7,.1,.4,1]});
    for(let j=0;j<=8;j++)point(j===0?'down':j===8?'up':'move',40+88*j,rows[i%rows.length]);
    if(i%4===3)await frame();
  }
  await wait();
  await wait(sdk.selectTool('partialEraser'));
  await wait(sdk.setEraser({mode:2,diameter:24}));
  const base = sdk.readState();
  check(base.objects===before+1260,'Lost ink');
  const original=read();
  const index=(x,y)=>4*(y*1.5*canvas.width+x*1.5);
  const probes=columns.flatMap(x=>rows.map(y=>({x,y,i:index(x,y)})));
  for(const {x,y,i} of probes)check(original.slice(i,i+4).some((v,j)=>v!==backdrop[i+j]),'Empty probe '+x+','+y);
  const open=new Set(), lags=[], contacts=[];
  const checkOpen = () => {
    check(getComputedStyle(preview).visibility!=='visible','Unexpected upper layer');
    const bytes=read();
    for(const p of probes)if(open.has(p))
      check(bytes.slice(p.i,p.i+4).every((v,j)=>v===backdrop[p.i+j]),'Restored cut '+p.x+','+p.y);
    return bytes;
  };
  for(const [j,x] of columns.entries()) {
    const trajectory=j===2?[...rows,...rows.slice(0,-1).reverse()]:rows;
    const begin=performance.now();
    for(const [i,y] of trajectory.entries()){
      point(i?'move':'down',x,y);
      const probe=probes.find(p=>p.x===x&&p.y===y);
      for(let f=1;f<=5;f++){
        await frame();
        const visible=checkOpen();
        check(sdk.readState().activeContacts>0,'Contact did not stay down');
        if(visible.slice(probe.i,probe.i+4).every((v,k)=>v===backdrop[probe.i+k])){
          open.add(probe);lags.push(f);break;
        }
      }
      check(open.has(probe),'Missing live backdrop '+x+','+y);
    }
    contacts.push(performance.now()-begin);
    point('up',x,trajectory.at(-1));
  }
  await wait();
  const end=sdk.readState();
  check(end.objects===base.objects&&BigInt(end.generation)===BigInt(base.generation)+4n,'Missing commits');
  const final=await digest(checkOpen());
  await wait(sdk.undo());
  check(await digest(read())!==final,'Missing undo');
  await wait(sdk.redo());
  check(await digest(checkOpen())===final,'Redo changed pixels');
  return {sha:sdk.readBuildInfo().sourceRevision,before,contacts,lags,final};
}

// Reuse the 5000-stroke import fixture to cross the navigation witness
// boundary without a second expensive board setup. Each sampled column
// avoids the centered image. The pointer cursor lives outside these pixels.
export async function checkDenseDrag(sdk, readWebGLTarget, settle, navigate = false) {
  const canvas = sdk.canvas;
  const overlay = document.querySelector('canvas[id$="-preview"]');
  const r = canvas.getBoundingClientRect();
  const columns = [170, 290, 350];
  const readMain = x => {
    const result = readWebGLTarget(canvas, {role: 'canonical',
      rect: {x: Math.round(x * canvas.width / 512), y: 0, width: 1, height: canvas.height}});
    if (!result.bytes) throw Error(JSON.stringify(result.metadata));
    return result.bytes;
  };
  const read = x => {
    if (getComputedStyle(overlay).visibility === 'visible') throw Error('Unexpected ink overlay');
    return readMain(x);
  };
  const previous = columns.map(read);
  const before = sdk.readState();
  await sdk.selectTool('partialEraser');
  await sdk.setEraser({mode: 2, diameter: 24});
  let clock = 1000000;
  const point = (kind, x, y) => {
    const e = new PointerEvent('pointer' + kind, {
      pointerId: 31, pointerType: 'pen', isPrimary: true, pressure: .5,
      clientX: r.left + x * r.width / 512, clientY: r.top + y * r.height / 512,
      button: kind === 'move' ? -1 : 0, buttons: kind === 'up' ? 0 : 1, bubbles: true, cancelable: true
    });
    Object.defineProperty(e, 'timeStamp', {value: clock += 8});
    canvas.dispatchEvent(e);
  };
  const opened = [];
  const observe = () => {
    const current = columns.map(read);
    for (const {column, offset, sample} of opened) {
      if (sample.some((v, i) => current[column][offset + i] !== v))
        throw Error('Earlier cut disappeared during a later input');
    }
    return current;
  };
  for (const [column, x] of columns.entries()) {
    let y = 64;
    point('down', x, y);
    for (let j = 0; j < 8; ++j) {
      point('move', x, y + 48);
      const first = Math.ceil((y + 4) * canvas.height / 512);
      const last = Math.floor((y + 44) * canvas.height / 512);
      const source = previous[column];
      const paper = source.slice(0, 4);
      // Only count pixels well inside the swept segment where the board
      // actually contained ink. Match the untouched opaque color exactly.
      const eligible = [];
      for (let row = first; row < last; ++row) {
        const offset = 4 * row;
        if (paper.some((v, i) => Math.abs(source[offset + i] - v) >= 128)) eligible.push(offset);
      }
      if (eligible.length < 3) throw Error('Empty source strip');
      let advanced = false;
      for (let attempt = 0; attempt < 5; ++attempt) {
        await new Promise(requestAnimationFrame);
        const actual = observe()[column];
        if (!sdk.readState().activeContacts) throw Error('Premature contact retirement');
        const matching = eligible.filter(offset => paper.every((v, i) => actual[offset + i] === v));
        if (matching.length >= 3) {
          for (const offset of matching) opened.push({column, offset, sample: paper});
          advanced = true;
          break;
        }
      }
      if (!advanced) throw Error('Missing live dense cut ' + column + ' segment ' + j);
      y += 48;
    }
    point('up', x, y);
  }
  const end = await settle(observe);
  if (end.objects !== before.objects || BigInt(end.generation) !== BigInt(before.generation) + 3n)
    throw Error('Dense drag lost a commit');
  observe();

  if (navigate) await checkProjectedResume(sdk, point, readMain, settle, end);
}

// Keep the same dense board. The navigation projection still uses the
// previous canonical image when we erase in three untouched columns.
async function checkProjectedResume(sdk, point, read, settle, before) {
  const r = sdk.canvas.getBoundingClientRect();
  const frame = () => new Promise(requestAnimationFrame);
  await sdk.zoomAt(r.width / 2, r.height / 2, 15 / 16);
  await frame();
  await sdk.panBy(8, 5);
  await frame();
  await sdk.panBy(-8, -5);
  await frame();
  const camera = sdk.readState().camera;
  if (camera.scale !== 15 / 16 || camera.x !== r.width / 32 || camera.y !== r.height / 32)
    throw Error('Missing projected viewport');
  const cuts = [120, 237, 390];
  const ink = cuts.map(read);
  const controls = [114, 396];
  const outside = controls.map(read);
  for (const x of cuts) {
    for (let j = 0; j <= 8; ++j)
      point(j === 0 ? 'down' : j === 8 ? 'up' : 'move', x, 64 + j * 48);
  }
  await sdk.selectTool('ink');
  await sdk.selectBrush('round-handdrawn', 7);
  for (let j = 0; j <= 8; ++j)
    point(j === 0 ? 'down' : j === 8 ? 'up' : 'move', 48 + j * 52, 146 + 10 * Math.sin(.5 * j + 6));

  // Read the main surface independently of the upper brush. Require exposed
  // paper while a real intent is outstanding, then follow it through handoff.
  let exposed;
  const caught = await settle(state => {
    if (!exposed && (!state.pending.intents.length || state.lastCommit.presentedGeneration !== before.generation))
      throw Error('Missing projected erase before commit');
    const current = cuts.map(read);
    if (!exposed) {
      const offsets = ink.map((source, column) => {
        const paper = source.slice(0, 4), result = [];
        for (let y = 500; y < 1100; ++y) {
          const i = y * 4;
          if (paper.some((v, k) => Math.abs(v - source[i + k]) >= 128) &&
              paper.every((v, k) => current[column][i + k] === v)) result.push(i);
        }
        return result;
      });
      if (offsets.some(rows => rows.length < 300)) return;
      for (const [j, x] of controls.entries()) {
        const pixels = read(x);
        if (outside[j].some((v, i) => v !== pixels[i])) throw Error('Moved unrelated ink');
      }
      exposed = offsets;
    }
    exposed.forEach((rows, j) => {
      const paper = ink[j].slice(0, 4);
      if (rows.some(i => paper.some((v, k) => current[j][i + k] !== v)))
        throw Error('Projected cut disappeared');
    });
  });
  if (!exposed || caught.objects !== before.objects + 1 || BigInt(caught.generation) !== BigInt(before.generation) + 4n)
    throw Error('Missing erase or immediate continuation');
}

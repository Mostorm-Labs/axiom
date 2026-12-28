import {createRuntime} from '/sdk/axiom.mjs';
import {verify} from './scenario.mjs';

async function save(documentId, saved) {
  const root = await navigator.storage.getDirectory();
  const handle = await root.getFileHandle(documentId, {create:true});
  const sink = await handle.createWritable();
  await sink.write(saved.bytes);
  await sink.close();
  const bytes = new Uint8Array(await (await handle.getFile()).arrayBuffer());
  return {...saved,bytes};
}

export async function run(revision) {
  const inputs = await (await fetch('/cases.json')).json();
  const errors = [], contexts = [], pixels = [];
  const open = async (documentId,restore) => {
    const mount = document.createElement('div');
    mount.style.cssText = 'width:256px;height:256px';
    document.body.append(mount);
    const runtime = await createRuntime({mount,documentId,permission:'localSingleUser',restore,
      onError:error=>errors.push(String(error))});
    const count = [...mount.querySelectorAll('canvas')].filter(canvas=>{
      const gl = canvas.getContext('webgl2');
      return gl && !gl.isContextLost();
    }).length;
    if (count < 2) throw Error('WebGL2 surfaces unavailable');
    contexts.push(count);
    return {...runtime,async close() {
      try { await runtime.close(); } finally { mount.remove(); }
    }};
  };
  const sample = async (runtime,value) => {
    const image = await runtime.exportImage({generation:value.generation,format:'png',
      padding:0,scale:1,bounds:[0,0,80,48],background:'transparent'});
    const bitmap = await createImageBitmap(new Blob([image.bytes],{type:'image/png'}));
    try {
      if (bitmap.width !== 80 || bitmap.height !== 48) throw Error('export bounds');
      const ctx = new OffscreenCanvas(80,48).getContext('2d');
      ctx.drawImage(bitmap,0,0);
      const rgba = [...ctx.getImageData(40,24,1,1).data];
      const expected = value.theme.map((v,i)=>Math.round(255*v*(i===3 ? value.opacity : 1)));
      if (rgba.some((v,i)=>Math.abs(v-expected[i])>1)) throw Error('pixel mismatch '+rgba+' vs '+expected);
      pixels.push(rgba);
    } finally { bitmap.close(); }
  };
  const results = await verify(inputs,revision,open,save,sample);
  if (errors.length) throw Error(errors.join(', '));
  return {...results,contexts,pixels};
}

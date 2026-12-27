import {readFile,mkdtemp,realpath,rm} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {createHeadlessHost} from '../../sdk/native/node/controller.mjs';
import {createExclusiveOwner} from '../../packages/axiom-mcp/headless/owner.mjs';

const sdk=process.env.AXIOM_W6_NATIVE_SDK, sample=process.env.AXIOM_W6_PROJECT_SAMPLE;
const skip=(!sdk || !sample) && 'set AXIOM_W6_NATIVE_SDK and AXIOM_W6_PROJECT_SAMPLE';
const documentId='481914a27d4e4ea882028dd146bd0123', fontId='0202fc00000000000000000000000000';
const hash=data=>createHash('sha256').update(data).digest('hex');
const font=async entry=>entry.resourceId===fontId ? new Uint8Array(await readFile(new URL('../../assets/fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf',import.meta.url))) : undefined;
const shape=async owner=>{const basis=await owner.controller.readSceneBasis();return owner.controller.createShape({objectId:'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab',generation:basis.generation,kind:'rectangle',bounds:{x:40,y:40,width:40,height:30}});};
async function setup(wrap=host=>host) {
  const directory=await realpath(await mkdtemp(path.join(tmpdir(),'axiom-w6-managed-')));
  const library=path.join(sdk,'lib/axiom.framework/axiom'), source=new Uint8Array(await readFile(sample));
  let host=await createHeadlessHost({library,directory});
  let owner=await createExclusiveOwner({host:wrap(host),documentId});
  await owner.openProject(source,font);owner.authorize();
  return {directory,library,source,get host(){return host;},get owner(){return owner;},async restart(){await owner.close();host=await createHeadlessHost({library,directory});owner=await createExclusiveOwner({host,documentId});},async close(){await owner.close();await rm(directory,{recursive:true,force:true});}};
}

export {skip,sample,documentId,hash,shape,setup};

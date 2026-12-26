// Private source-profile adapter. Paths are fixed by the trusted host,
// and the helper uses dir-relative no-follow operations and no-replace publish.
import {spawn} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {absolute, helperArgs} from './host-path.mjs';

const helper=fileURLToPath(new URL('./project-files.py',import.meta.url));
async function invoke(request, python) {
  const child=spawn(python,[...helperArgs,helper],{stdio:['pipe','pipe','ignore']});
  const parts=[];let length=0,failed=false;
  child.stdout.on('data',chunk=>{length+=chunk.length;if(length>48*1024*1024){failed=true;child.kill();}else parts.push(chunk);});
  const done=new Promise(resolve=>{child.once('error',()=>resolve(false));child.once('close',()=>resolve(true));});
  child.stdin.on('error',()=>{});child.stdin.end(JSON.stringify(request));
  await done;
  let message;try {if(!failed)message=JSON.parse(Buffer.concat(parts).toString('utf8'));} catch {}
  if(message?.error) throw Error(message.error);
  if(!message?.result) throw Error(request.op==='create'?'PROJECT_PUBLISH_OUTCOME_UNKNOWN':'PROJECT_FILE_IO_FAILED');
  return message.result;
}

export async function authorizeProjectDirectory(directory,{python='python3'}={}) {
  if(!absolute(directory) || typeof python!=='string') throw Error('PROJECT_DIRECTORY_INVALID');
  const identity=await invoke({op:'identify',directory},python);
  return Object.freeze({
    async read(name) {
      const result=await invoke({op:'read',directory,identity,name},python);
      return {bytes:new Uint8Array(Buffer.from(result.bytes,'base64')),sha256:result.sha256};
    },
    async create(name,bytes) {
      if(!(bytes instanceof Uint8Array) || bytes.length>32*1024*1024) throw Error('PROJECT_TOO_LARGE');
      const data=Buffer.from(bytes).toString('base64');
      return invoke({op:'create',directory,identity,name,bytes:data},python);
    },
  });
}

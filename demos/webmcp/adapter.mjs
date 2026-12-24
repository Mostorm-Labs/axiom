// Optional host-side adapter. The SDK remains the command and document owner.
const empty = {type:'object',properties:{},additionalProperties:false};
const basis = {type:'object',description:'Complete opaque basis returned by axiom_read.'};
const changes = {type:'array',maxItems:4096,items:{type:'object'}};
const schema = properties => ({type:'object',properties,required:Object.keys(properties),additionalProperties:false});
const definitions = [
  ['axiom_status','Report current target capabilities and permissions.',null,empty,false],
  ['axiom_read','Read the current board and its complete basis.','scene.read',empty,false],
  ['axiom_export','Export current Scene JSON and its basis; this does not save it.','scene.read',empty,false],
  ['axiom_import','Import Scene JSON with a fresh basis. Inspect partial results; never replay blindly.','scene.import',schema({basis,scene:{type:'object'}}),true],
  ['axiom_patch','Apply ordered changes with a fresh basis. Inspect partial results; never replay blindly.','scene.patch',schema({basis,changes}),true],
  ['axiom_patch_atomic','Apply an atomic patch with a fresh basis.','scene.patchAtomic',schema({basis,changes}),true],
  ['axiom_screenshot','Export a PNG as base64. This is not a persistence acknowledgement.','scene.screenshot',empty,false],
];
const command = {'scene.read':'live_read','scene.import':'live_import','scene.patch':'live_patch','scene.patchAtomic':'live_patch_atomic','scene.screenshot':'live_screenshot'};
const fail = code => {const error=new Error(code);error.code=code;throw error;};
const base64 = bytes => {let result='';for(let i=0;i<bytes.length;i+=0x8000) result+=String.fromCharCode(...bytes.subarray(i,i+0x8000));return btoa(result);};

// select() invalidates the prior selection synchronously, even if registration
// or a previous call is still pending. authorize must be a synchronous host policy.
export function createWebMcpAdapter({commands, modelContext=globalThis.document?.modelContext}={}) {
  if (!commands || typeof commands.register!=='function') fail('INVALID_COMMAND_CLIENT');
  const supported=!!modelContext && typeof modelContext.registerTool==='function';
  let current, closed=false, tail=Promise.resolve();
  const invalidate=()=>{const old=current;current=undefined;if(old){old.active=false;old.abort.abort();old.unregister?.();}};
  const check=(entry, permission)=>{
    if(closed || current!==entry || !entry.active) fail('WEBMCP_AUTHORIZATION_REVOKED');
    let allowed=false;try{allowed=entry.authorize(permission,{...entry.target})===true;}catch{}
    if(!allowed) fail('WEBMCP_ACCESS_DENIED');
  };
  const select=({target,controller,authorize})=>{
    if(closed) return Promise.reject(Object.assign(new Error('WEBMCP_CLOSED'),{code:'WEBMCP_CLOSED'}));
    invalidate();
    const entry={target:{...target},authorize,active:true,abort:new AbortController()};current=entry;
    const setup=async()=>{
      if(!supported) {if(current===entry) {entry.active=false;current=undefined;} return {supported:false,registered:[]};}
      check(entry,'read');
      try {
        entry.unregister=commands.register({target:entry.target,controller,authorize:(permission)=>{try{check(entry,permission);return true;}catch{return false;}}});
        const caps=await commands.capabilities(entry.target);check(entry,'read');
        const registered=[];
        for(const [name,description,method,inputSchema,isWrite] of definitions){
          if(method && (!caps.methods.includes(method) || (isWrite && !caps.permissions.write))) continue;
          check(entry,'read');
          const run=async args=>{
            const permission=isWrite?'write':'read';check(entry,permission);
            if(!args || typeof args!=='object' || Array.isArray(args)) fail('INVALID_ARGUMENTS');
            if(!method){if(Object.keys(args).length) fail('INVALID_ARGUMENTS');const result=await commands.capabilities(entry.target);check(entry,permission);return result;}
            const keys=Object.keys(inputSchema.properties);if(Object.keys(args).some(k=>!keys.includes(k)) || keys.some(k=>!Object.hasOwn(args,k))) fail('INVALID_ARGUMENTS');
            let result;
            try{result=await commands.execute({command:command[method],target:entry.target,...args});}
            catch(error){if(isWrite && (current!==entry || !entry.active)) fail('LIVE_WRITE_OUTCOME_UNKNOWN');throw error;}
            try{check(entry,permission);}catch(error){if(isWrite) fail('LIVE_WRITE_OUTCOME_UNKNOWN');throw error;}
            if(method==='scene.screenshot') {const {bytes,...metadata}=result;return {...metadata,base64:base64(bytes)};}
            return result;
          };
          // Browser executeTool may replace thrown exceptions with OperationError.
          // Preserve actionable command errors as a JSON-serializable result.
          const tool={name,description,inputSchema,annotations:{readOnlyHint:!isWrite},execute:async args=>{
            try{return {ok:true,result:await run(args)};}
            catch(error){return {ok:false,code:typeof error?.code==='string'?error.code:'WEBMCP_TOOL_FAILED'};}
          }};
          await modelContext.registerTool(tool,{signal:entry.abort.signal});
          check(entry,'read');registered.push(name);
        }
        return {supported:true,registered};
      } catch(error){if(current===entry) invalidate();else {entry.abort.abort();entry.unregister?.();}throw error;}
    };
    const result=tail.then(setup);tail=result.catch(()=>{});return result;
  };
  return Object.freeze({supported,select,revoke:invalidate,dispose(){closed=true;invalidate();}});
}

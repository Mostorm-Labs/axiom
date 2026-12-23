import {createRequire} from 'node:module';
import {once} from 'node:events';
import {createHash,randomBytes,X509Certificate} from 'node:crypto';
import {createMountedLiveAdapter} from '../../src/demo-live-native-adapter.mjs';
import {createDemoLiveControl} from '../../src/demo-live-control.mjs';

const {WebSocket}=createRequire(`${(process.env.AXIOM_P1_WIRE49_DIR || process.cwd() + '/packages/axiom-mcp/src')}/package.json`)('ws');
const [config]=await once(process,'message'), sessions=new Map();
const push=(s,value)=>{if(s.wait){const resolve=s.wait;s.wait=undefined;resolve(value);}else s.queue.push(value);};
const native={capabilities:async()=>JSON.stringify({verifiedTls:true,protectedPrivateKey:true,loopbackOnly:true}),
  newId:async()=>randomBytes(16).toString('hex'),
  open:async(token,client,server,port)=>{
    if (client !== config.client || server !== config.server ||
        createHash('sha256').update(new X509Certificate(config.cert).raw).digest('hex') !== client) throw Error('identity');
    const s={queue:[]};sessions.set(token,s);
    const socket=new WebSocket(`wss://127.0.0.1:${port}/axiom`,{ca:config.ca,key:config.key,cert:config.cert});s.socket=socket;
    socket.on('message',data=>push(s,'m'+data.toString()));socket.on('close',()=>push(s,'c'));socket.on('error',()=>{});
    await once(socket,'open');
    if (createHash('sha256').update(socket._socket.getPeerCertificate().raw).digest('hex') !== server) throw Error('peer');
    return token;
  },
  receive:token=>{const s=sessions.get(token);return s.queue.length?Promise.resolve(s.queue.shift()):new Promise(resolve=>{s.wait=resolve;});},
  send:async(token,value)=>{const socket=sessions.get(token).socket;await new Promise((resolve,reject)=>socket.send(value,error=>error?reject(error):resolve()));},
  close:async token=>{const s=sessions.get(token);if(s){s.socket.terminate();push(s,'c');}}};
let stored=JSON.stringify({version:1,devices:[]});
const store={acquire:async()=>{},release:async()=>{},load:async()=>stored,save:async value=>{stored=value;}};
const controller={readState:async()=>({documentId:config.board,surface:{available:true}}),readBuildInfo:async()=>({features:{imageExport:0}}),
  exportSceneJson:async()=>({basis:{generation:'1'},scene:{version:1,objects:[]}}),
  importSceneJson:async()=>({status:'applied'}),applyScenePatch:async()=>({status:'applied'})};
const adapter=createMountedLiveAdapter({native,security:{inspectClientCertificate:async()=>true},store,controller,
  clientFingerprint:config.client,serverFingerprint:config.server,port:config.port});
const control=createDemoLiveControl(adapter,controller);
await control.begin();await control.confirm();await control.grant();process.send('ready');
await once(process,'message');process.exit(0);

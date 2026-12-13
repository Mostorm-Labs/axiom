import type {Controller, ControllerOptions} from '../../api/axiom.mjs';
import {AxiomError, SDK_VERSION} from '../../api/axiom.mjs';
import {createTransportController, type TransportReply} from '../../api/internal/transport.mjs';
import {copyDiagnosticsOptions, copyValue} from '../../api/internal/values.mjs';
import {Platform} from 'react-native';
import NativeAxiom from './specs/NativeAxiom';

export interface NativeInkPreviewSettings {
  /** Both hosts attempt device acceleration by default. Check status for actual availability. */
  readonly enabled: boolean;
  /** Use supported round presets, or preview any persistent writing brush as a simple stroke. */
  readonly brushMode: 'round' | 'allInk';
  readonly color: 'brush' | `#${string}`;
  /** Effective brush opacity, or a number from 0 to 1. */
  readonly opacity: 'brush' | number;
  /** Milliseconds from pen-down to earliest display, from 0 to 250. */
  readonly showDelayMs: number;
  readonly hideAfter: 'presented' | 'lift';
  /** Milliseconds after handoff or lift, from 0 to 250. */
  readonly hideDelayMs: number;
}

export interface NativeInkPreviewState<S extends NativeInkPreviewSettings = NativeInkPreviewSettings> {
  readonly settings: S;
  readonly status: 'unsupported' | 'unavailable' | 'disabled' | 'detached' | 'starting' | 'ready';
}

export interface NativeInkPreview<S extends NativeInkPreviewSettings = NativeInkPreviewSettings> {
  read(): Promise<NativeInkPreviewState<S>>;
  configure(settings: Partial<S>): Promise<NativeInkPreviewState<S>>;
}

export interface AndroidInkPreviewSettings extends NativeInkPreviewSettings {
  /** S65 only. Default surface. Experimental region takes over the display until lift.
   * Older Android adapters omit this field. */
  readonly refreshStrategy?: 'surface' | 'region';
}
export type AndroidInkPreviewState = NativeInkPreviewState<AndroidInkPreviewSettings>;
export type AndroidInkPreview = NativeInkPreview<AndroidInkPreviewSettings>;
export type WindowsInkPreviewSettings = NativeInkPreviewSettings;
export type WindowsInkPreviewState = NativeInkPreviewState;
export type WindowsInkPreview = NativeInkPreview;

function copyInkOptions(settings: Partial<AndroidInkPreviewSettings>, android: boolean) {
  const options = copyValue(settings);
  if (!options || typeof options !== 'object' || Array.isArray(options)) throw new AxiomError('INVALID_ARGUMENT');
  for (const [key, value] of Object.entries(options)) {
    switch (key) {
      case 'enabled':
        if (typeof value === 'boolean') continue;
        break;
      case 'brushMode':
        if (value === 'round' || value === 'allInk') continue;
        break;
      case 'refreshStrategy':
        if (android && (value === 'surface' || value === 'region')) continue;
        break;
      case 'color':
        if (value === 'brush' || (typeof value === 'string' && /^#[a-fA-F0-9]{6}$/.test(value))) continue;
        break;
      case 'opacity':
        if (value === 'brush' || (typeof value === 'number' && value >= 0 && value <= 1)) continue;
        break;
      case 'showDelayMs':
      case 'hideDelayMs':
        if (typeof value === 'number' && Number.isInteger(value) && value >= 0 && value <= 250) continue;
        break;
      case 'hideAfter':
        if (value === 'presented' || value === 'lift') continue;
        break;
    }
    throw new AxiomError('INVALID_ARGUMENT', 'Invalid ink preview option ' + key);
  }
  return options;
}

export interface NativeControllerOptions extends ControllerOptions {
  /** Compatible Android hosts try canvas-local round-pen acceleration unless disabled. */
  readonly androidInkPreview?: Partial<AndroidInkPreviewSettings>;
  /** Windows SDK defaults to immediate round-pen preview in brush paint until presentation. */
  readonly windowsInkPreview?: Partial<WindowsInkPreviewSettings>;
}

export interface NativeController extends Controller {
  /** Opaque native registry token; never a pointer or JS number ID. */
  readonly sessionToken:string;
  readonly androidInkPreview?: AndroidInkPreview;
  readonly windowsInkPreview?: WindowsInkPreview;
}
/** Bind this Controller's token to one AxiomCanvasView. */
export async function createNativeController(options:NativeControllerOptions):Promise<NativeController> {
  if (!options || options.restore && options.documentId === undefined ||
      options.documentId !== undefined && (!/^[0-9a-f]{32}$/.test(options.documentId) || /^0+$/.test(options.documentId))) {
    throw new AxiomError('INVALID_ARGUMENT');
  }
  const {onError,restore,diagnostics,androidInkPreview,windowsInkPreview,...values}=options;
  const android=Platform.OS==='android';
  const windows=Platform.OS==='windows';
  if ((!android && androidInkPreview !== undefined) || (!windows && windowsInkPreview !== undefined))
    throw new AxiomError('UNSUPPORTED');
  const sessionToken=await NativeAxiom.createSession(JSON.stringify({
    ...values,diagnostics:copyDiagnosticsOptions(diagnostics),
    androidInkPreview:androidInkPreview === undefined ? undefined : copyInkOptions(androidInkPreview,true),
    windowsInkPreview:windowsInkPreview === undefined ? undefined : copyInkOptions(windowsInkPreview,false),
    ...(restore?{restore:restore.metadata}:{}),
  }),Array.from(restore?.bytes??[]));
  if(!/^[0-9a-f]{32}$/.test(sessionToken))throw new AxiomError('INCOMPATIBLE_ENGINE');
  let closed=false,closing=false,draining=false;
  type Subscription={kind:'state'|'operation';fn:(event:never)=>void;paused:boolean;last?:string;cursor?:unknown;initialized?:boolean};
  const listeners=new Map<number,Subscription>();let serial=0;
  let nativeTail:Promise<unknown>=Promise.resolve(),pendingCalls=0;
  const request=(command:string,args:object={},bytes?:Uint8Array):Promise<TransportReply>=>{
    if(pendingCalls>=256)return Promise.reject(new AxiomError('CAPACITY'));
    const json=JSON.stringify({command,...args}),owned=Array.from(bytes??[]);++pendingCalls;
    const task=nativeTail.then(async()=>{
    const reply=JSON.parse(await NativeAxiom.request(sessionToken,json,owned));
    if(reply.bytes)reply.bytes=new Uint8Array(reply.bytes);return reply;
    });nativeTail=task.catch(()=>{});return task.finally(()=>{--pendingCalls;});
  };
  const requestInkPreview=async(action:'read'|'configure',settings?:Partial<AndroidInkPreviewSettings>)=>{
    if(closed||closing)throw new AxiomError(closed?'CLOSED':'BUSY');
    const args=action==='read' ? {action} : {action,settings:copyInkOptions(settings!,android)};
    const reply=await request(windows ? 'windowsInkPreview' : 'androidInkPreview',args);
    if(!reply.ok)throw new AxiomError(reply.code??'REJECTED');
    return reply.value as AndroidInkPreviewState;
  };
  const dispatchEvents=async()=>{
    if(closed||closing||draining)return;draining=true;
    try{
      for(const [token,s]of listeners){
        if(closed||closing||s.paused||!listeners.has(token))continue;
        try{
          if(s.kind==='state'){
            const r=await request('state');if(!r.ok)throw new AxiomError(r.code??'REJECTED');
            const key=JSON.stringify(r.value);if(key!==s.last&&listeners.has(token)&&!closed){const outcome=s.fn(r.value as never) as unknown as {then?:unknown;catch?:(fn:()=>void)=>unknown}|undefined;if(outcome?.then){outcome.catch?.(()=>{});throw new AxiomError('ASYNC_LISTENER');}s.last=key;}
          }else{
            if(!s.initialized){const r=await request('data',{action:'attach'});if(!r.ok)throw new AxiomError(r.code??'REJECTED');s.cursor=(r.value as {latest:unknown}).latest;s.initialized=true;}
            for(let n=0;n<64&&!closed&&!closing&&listeners.has(token);++n){
              const r=await request('data',{action:'next',after:s.cursor??null});if(!r.ok)throw new AxiomError(r.code??'REJECTED');if(!r.value||closed||!listeners.has(token))break;
              const metadata=r.value as Record<string,unknown>;const outcome=s.fn({...metadata,owner:sessionToken,bytes:r.bytes} as never) as unknown as {then?:unknown;catch?:(fn:()=>void)=>unknown}|undefined;if(outcome?.then){outcome.catch?.(()=>{});throw new AxiomError('ASYNC_LISTENER');}
              // A thrown listener retains the previous cursor for explicit retry.
              s.cursor=metadata;
            }
          }
        }catch(error){if(error instanceof AxiomError&&error.code==='NOT_ATTACHED')continue;s.paused=true;onError?.(error instanceof AxiomError?error:new AxiomError('EVENT_LISTENER_FAILED',String(error)));}
      }
    }finally{draining=false;}
  };
  // State notifications only; native Host services input and presentation.
  const timer=setInterval(()=>{void dispatchEvents().catch(e=>onError?.(e));},32);
  const controller=createTransportController({owner:sessionToken,version:SDK_VERSION,
    request:(command,args,bytes)=>request(command,args as object,bytes),
    subscribe(kind,fn){if(closed)throw new AxiomError('CLOSED');if(typeof fn!=='function'||listeners.size>=64)throw new AxiomError('INVALID_ARGUMENT');const token=++serial;listeners.set(token,{kind,fn,paused:false});return()=>{listeners.delete(token);};},
    dispatchEvents:async()=>{for(const s of listeners.values())s.paused=false;await dispatchEvents();},
    close:async()=>{
      closing=true;
      try {
        await nativeTail;
        await NativeAxiom.close(sessionToken);
        closed=true;clearInterval(timer);listeners.clear();
      } finally {
        closing=false;
      }
    }
  });
  const preview:AndroidInkPreview = Object.freeze({
    read:()=>requestInkPreview('read'),
    configure:(settings:Partial<AndroidInkPreviewSettings>)=>requestInkPreview('configure',settings),
  });
  return Object.freeze({...controller,sessionToken,
    androidInkPreview:android ? preview : undefined,
    windowsInkPreview:windows ? preview : undefined,
  });
}

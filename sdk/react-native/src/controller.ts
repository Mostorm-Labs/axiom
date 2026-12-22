import type {Controller, ControllerOptions} from '../../api/axiom.mjs';
import {AxiomError, SDK_VERSION} from '../../api/axiom.mjs';
import {createTransportController, type TransportReply} from '../../api/internal/transport.mjs';
import {copyDiagnosticsOptions, copyValue} from '../../api/internal/values.mjs';
import {fontAssetSource, type FontAssetLoader} from '../../api/internal/managed-fonts.mjs';
import {Platform} from 'react-native';
import NativeAxiom from './specs/NativeAxiom';

export interface NativeInkPreviewSettings {
  /** Both hosts attempt device acceleration by default. Check status for actual availability. */
  readonly enabled: boolean;
  /** Keep the Skia preview for accelerated round pens. Other brushes and
   * ordinary input always use it. Defaults to true. Older hosts omit it. */
  readonly roundSkiaPreview?: boolean;
  /** Use supported round presets, or preview any persistent writing brush as a simple stroke. */
  readonly brushMode: 'round' | 'allInk';
  readonly color: 'brush' | `#${string}`;
  /** Effective brush opacity, or a number from 0 to 1. */
  readonly opacity: 'brush' | number;
  /** Milliseconds from pen-down to earliest display, from 0 to 1000. */
  readonly showDelayMs: number;
  readonly hideAfter: 'presented' | 'lift';
  /** Milliseconds after handoff or lift, from 0 to 1000. */
  readonly hideDelayMs: number;
}

/** Host readiness, not a promise that a particular contact or brush is accelerated. */
export interface NativeInkPreviewEvent<S extends NativeInkPreviewSettings = NativeInkPreviewSettings> {
  /** Absent when the host cannot be queried, e.g. before the HWND is attached. */
  readonly settings?: S;
  readonly reason: 'deviceUnsupported' | 'hostUnsupported' | 'driverUnavailable' | 'presenterUnavailable' | 'requestFailed' | null;
  readonly recoveryCount: number;
  readonly status: 'unsupported' | 'unavailable' | 'disabled' | 'detached' | 'starting' | 'ready';
}

export interface NativeInkPreviewState<S extends NativeInkPreviewSettings = NativeInkPreviewSettings> extends NativeInkPreviewEvent<S> {
  readonly settings: S;
}

export interface NativeInkPreview<S extends NativeInkPreviewSettings = NativeInkPreviewSettings> {
  /** Initial snapshot, then changes only. Return synchronously. Unsubscribe is idempotent. */
  subscribe(listener: (event: NativeInkPreviewEvent<S>) => void): () => void;
  read(): Promise<NativeInkPreviewState<S>>;
  configure(settings: Partial<S>): Promise<NativeInkPreviewState<S>>;
}

export interface AndroidInkPreviewSettings extends NativeInkPreviewSettings {
  /** S65 only. Default region takes over the display until lift. Choose surface for canvas-local preview.
   * Older Android adapters omit this field. */
  readonly refreshStrategy?: 'surface' | 'region';
}
export type AndroidInkPreviewState = NativeInkPreviewState<AndroidInkPreviewSettings>;
export type AndroidInkPreview = NativeInkPreview<AndroidInkPreviewSettings>;
export interface WindowsInkPreviewSettings extends NativeInkPreviewSettings {
  /** Live round strokes only. Defaults to direct2d. Older Windows hosts omit it. */
  readonly roundComposition?: 'direct2d' | 'inkPresenter';
}
export type WindowsInkPreviewState = NativeInkPreviewState<WindowsInkPreviewSettings>;
export type WindowsInkPreview = NativeInkPreview<WindowsInkPreviewSettings>;

type HostInkSettings = AndroidInkPreviewSettings & WindowsInkPreviewSettings;

function copyInkOptions(settings: Partial<HostInkSettings>, android: boolean) {
  const options = copyValue(settings);
  if (!options || typeof options !== 'object' || Array.isArray(options)) throw new AxiomError('INVALID_ARGUMENT');
  for (const [key, value] of Object.entries(options)) {
    switch (key) {
      case 'enabled':
      case 'roundSkiaPreview':
        if (typeof value === 'boolean') continue;
        break;
      case 'roundComposition':
        if (!android && (value === 'direct2d' || value === 'inkPresenter')) continue;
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
        if (typeof value === 'number' && Number.isInteger(value) && value >= 0 && value <= 1000) continue;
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
  /** Asset root URL. Official external faces live below its fonts/ directory. */
  readonly fontAssetBaseURL?: string;
  /** Override URL loading with a stream or packaged asset reader. */
  readonly fontAssetLoader?: FontAssetLoader;
  /** Compatible Android hosts try canvas-local round-pen acceleration unless disabled. */
  readonly androidInkPreview?: Partial<AndroidInkPreviewSettings>;
  /** Windows SDK defaults to immediate round-pen preview in brush paint until presentation. */
  readonly windowsInkPreview?: Partial<WindowsInkPreviewSettings>;
}

export interface LegacyImportReport {
  converted:number;
  skipped:ReadonlyArray<{id:string;reason:string}>;
  degradations:ReadonlyArray<string>;
  degradedItems?:ReadonlyArray<{id:string;reason:string}>;
}
export interface LegacyImportProgress {
  phase:string; processed?:number; total?:number|null; pass?:number;
  scannedRows?:number; replayedRows?:number; totalRows?:number|null;
  processedSteps?:number; skipped?:number; readyForInput?:boolean; report?:LegacyImportReport;
}
export interface LegacyImportSession {
  /** Keep these bytes alive and unchanged until this promise settles. The SDK
   * transports the source in bounded fragments without asking for replay. */
  append(json:Uint8Array):Promise<LegacyImportProgress>; finish():Promise<LegacyImportReport>;
  progress():Promise<LegacyImportProgress>;
  cancel():Promise<LegacyImportProgress>;
}

export interface NativeController extends Controller {
  /** Opaque native registry token; never a pointer or JS number ID. */
  readonly sessionToken:string;
  readonly androidInkPreview?: AndroidInkPreview;
  readonly windowsInkPreview?: WindowsInkPreview;
  /** Keep json alive and unchanged until the returned promise settles. */
  importLegacyJson(json:Uint8Array,options?:{fontId?:string;signal?:AbortSignal;
    onProgress?:(progress:LegacyImportProgress)=>void}):Promise<LegacyImportReport>;
  beginLegacyImport(options?:{fontId?:string;onProgress?:(progress:LegacyImportProgress)=>void}):Promise<LegacyImportSession>;
}
/** Bind this Controller's token to one AxiomCanvasView. */
export async function createNativeController(options:NativeControllerOptions):Promise<NativeController> {
  if (!options || options.restore && options.documentId === undefined ||
      options.documentId !== undefined && (!/^[0-9a-f]{32}$/.test(options.documentId) || /^0+$/.test(options.documentId))) {
    throw new AxiomError('INVALID_ARGUMENT');
  }
  const {onError,restore,diagnostics,androidInkPreview,windowsInkPreview,fontAssetBaseURL,fontAssetLoader,...values}=options;
  const fontSource = fontAssetSource(fontAssetBaseURL, fontAssetLoader);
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
  type Subscription={kind:'state'|'operation'|'inkPreview';fn:(event:never)=>void;paused:boolean;last?:string;cursor?:unknown;initialized?:boolean};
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
  const legacyAction=(action:number,input?:Uint8Array,font=''):Promise<LegacyImportProgress>=>{
    if(closed||closing)return Promise.reject(new AxiomError(closed?'CLOSED':'BUSY'));
    if(pendingCalls>=256)return Promise.reject(new AxiomError('CAPACITY'));
    if(input!==undefined && (!(input instanceof Uint8Array)||input.byteLength>134217728))
      return Promise.reject(new AxiomError('INVALID_ARGUMENT','Import input exceeds the byte limit'));
    if(font && (!/^[0-9a-f]{32}$/.test(font)||action>1))return Promise.reject(new AxiomError('INVALID_ARGUMENT'));
    const bytes=Array.from(input??[]);++pendingCalls;
    const task=nativeTail.then(async()=>{
      if(typeof NativeAxiom.importLegacyJson!=='function')throw new AxiomError('INCOMPATIBLE_ENGINE');
      const reply=JSON.parse(await NativeAxiom.importLegacyJson(sessionToken,action,bytes,font));
      if(!reply.ok)throw new AxiomError(reply.code||'REJECTED',reply.message||reply.code,reply);
      return reply as LegacyImportProgress;
    });nativeTail=task.catch(()=>{});return task.finally(()=>{--pendingCalls;});
  };
  const awaitLegacy=async(onProgress?:(progress:LegacyImportProgress)=>void,signal?:AbortSignal):Promise<LegacyImportReport>=>{
    for(;;){
      if(signal?.aborted)throw new AxiomError('CANCELLED');
      const result=await legacyAction(4);onProgress?.(result);
      if(result.phase==='completed'&&result.report)return result.report;
      if(result.phase==='cancelled')throw new AxiomError('CANCELLED');
      if(result.phase==='failed')throw new AxiomError('IMPORT_FAILED_DISCARD_STAGING');
      await new Promise<void>(resolve=>setTimeout(resolve,10));
    }
  };
  const beginLegacyImport=async(options:{fontId?:string;onProgress?:(progress:LegacyImportProgress)=>void}={}):Promise<LegacyImportSession>=>{
    if(options.onProgress!==undefined&&typeof options.onProgress!=='function')throw new AxiomError('INVALID_ARGUMENT');
    await legacyAction(1,undefined,options.fontId);
    let sending=false,finishing=false;
    const send=async(action:number,bytes?:Uint8Array)=>{
      let result=await legacyAction(action,bytes);options.onProgress?.(result);
      while(result.readyForInput===false){
        await new Promise<void>(resolve=>setTimeout(resolve,1));result=await legacyAction(4);
        options.onProgress?.(result);
        if(result.phase==='cancelled')throw new AxiomError('CANCELLED');
        if(result.phase==='failed')throw new AxiomError('IMPORT_FAILED_DISCARD_STAGING');
      }
      return result;
    };
    return Object.freeze({append:async(json:Uint8Array)=>{
      if(!(json instanceof Uint8Array)||!json.byteLength||json.byteLength>134217728)throw new AxiomError('INVALID_ARGUMENT');
      if(sending||finishing)throw new AxiomError('IMPORT_BACKPRESSURE');
      sending=true;
      try {
        await send(6);
        for(let offset=0;offset<json.byteLength;offset+=65536)
          await send(7,json.subarray(offset,Math.min(offset+65536,json.byteLength)));
        return await send(8);
      } finally {sending=false;}
    },
      finish:async()=>{
        if(sending||finishing)throw new AxiomError('IMPORT_BACKPRESSURE');finishing=true;
        await legacyAction(3);return awaitLegacy(options.onProgress);
      },
      progress:()=>legacyAction(4),cancel:()=>legacyAction(5)});
  };
  const importLegacyJson=async(json:Uint8Array,options:{fontId?:string;signal?:AbortSignal;
      onProgress?:(progress:LegacyImportProgress)=>void}={}):Promise<LegacyImportReport>=>{
    if(options.signal?.aborted)throw new AxiomError('CANCELLED');
    if(!(json instanceof Uint8Array)||!json.byteLength||json.byteLength>134217728)throw new AxiomError('INVALID_ARGUMENT');
    let importer:LegacyImportSession|undefined,abortTask:Promise<unknown>|undefined;
    const abort=()=>{if(importer)abortTask=importer.cancel().catch(()=>{});};
    options.signal?.addEventListener('abort',abort,{once:true});
    try{
      importer=await beginLegacyImport({fontId:options.fontId,onProgress:options.onProgress});
      if(options.signal?.aborted)abort();
      await importer.append(json);return await importer.finish();
    }catch(error){if(options.signal?.aborted)await abortTask;else if(importer)try{await importer.cancel();}catch{}throw error;}
    finally{options.signal?.removeEventListener('abort',abort);}
  };
  let nextPreviewRead=0, recoveryCount=0;
  const requestInkPreview=async(action:'read'|'configure',settings?:Partial<HostInkSettings>)=>{
    if(closed||closing)throw new AxiomError(closed?'CLOSED':'BUSY');
    const args=action==='read' ? {action} : {action,settings:copyInkOptions(settings!,android)};
    const reply=await request(windows ? 'windowsInkPreview' : 'androidInkPreview',args);
    if(!reply.ok)throw new AxiomError(reply.code??'REJECTED');
    const value=reply.value as NativeInkPreviewState<HostInkSettings>;
    // Older native hosts return just settings and status.
    recoveryCount=value.recoveryCount ?? 0;
    if(action==='configure')nextPreviewRead=0;
    return {...value, reason:value.reason ?? null, recoveryCount};
  };
  const observePreview=async():Promise<NativeInkPreviewEvent>=>{
    try {
      const value=await requestInkPreview('read');
      return Object.freeze({...value, settings:Object.freeze(value.settings)});
    } catch(error) {
      const code=error instanceof AxiomError ? error.code : undefined;
      if(code==='NOT_ATTACHED')return Object.freeze({status:'detached',reason:null,recoveryCount});
      if(code==='UNSUPPORTED')return Object.freeze({status:'unsupported',reason:'hostUnsupported',recoveryCount});
      return Object.freeze({status:'unavailable',reason:'requestFailed',recoveryCount});
    }
  };
  const subscribe=(kind:Subscription['kind'],fn:Subscription['fn'])=>{
    if(closed||closing)throw new AxiomError(closed?'CLOSED':'BUSY');
    if(typeof fn!=='function'||listeners.size>=64)throw new AxiomError('INVALID_ARGUMENT');
    const token=++serial;
    listeners.set(token,{kind,fn,paused:false});
    if(kind==='inkPreview')nextPreviewRead=0;
    return()=>{listeners.delete(token);};
  };
  const dispatchEvents=async(force=false)=>{
    if(closed||closing||draining)return;draining=true;
    try{
      // Piggyback on the controller pump. One bounded sample per session,
      // only when observed, regardless of listener count or pen frequency.
      const samplePreview=force||Date.now()>=nextPreviewRead;
      let previewEvent: NativeInkPreviewEvent | undefined;
      for(const [token,s]of listeners){
        if(closed||closing||s.paused||!listeners.has(token))continue;
        try{
          if(s.kind==='state'||s.kind==='inkPreview'){
            let value: unknown;
            if(s.kind==='inkPreview'){
              if(!samplePreview)continue;
              if(!previewEvent){
                nextPreviewRead=Date.now()+250;
                previewEvent=await observePreview();
              }
              value=previewEvent;
            }else{
              const r=await request('state');if(!r.ok)throw new AxiomError(r.code??'REJECTED');
              value=r.value;
            }
            const key=JSON.stringify(value);
            if(key!==s.last&&listeners.has(token)&&!closed&&!closing){
              const outcome=s.fn(value as never) as unknown as {then?:unknown;catch?:(fn:()=>void)=>unknown}|undefined;
              if(outcome?.then){outcome.catch?.(()=>{});throw new AxiomError('ASYNC_LISTENER');}
              s.last=key;
            }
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
    fontSource, fontUploadChunks: true,
    onFontObserverError: error => onError?.(error instanceof AxiomError
      ? error : new AxiomError('EVENT_LISTENER_FAILED', String(error))),
    request:(command,args,bytes)=>request(command,args as object,bytes),
    subscribe,
    dispatchEvents:async()=>{for(const s of listeners.values())s.paused=false;await dispatchEvents(true);},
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
  const preview:NativeInkPreview<HostInkSettings> = Object.freeze({
    subscribe:(fn:(event:NativeInkPreviewEvent<HostInkSettings>)=>void)=>subscribe('inkPreview',fn),
    read:()=>requestInkPreview('read'),
    configure:(settings:Partial<HostInkSettings>)=>requestInkPreview('configure',settings),
  });
  return Object.freeze({...controller,sessionToken,importLegacyJson,beginLegacyImport,
    androidInkPreview:android ? preview : undefined,
    windowsInkPreview:windows ? preview : undefined,
  });
}

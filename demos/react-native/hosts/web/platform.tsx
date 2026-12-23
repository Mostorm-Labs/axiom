import React, {useEffect, useLayoutEffect, useRef, useSyncExternalStore} from 'react';
import {View, type ViewProps} from 'react-native';
import type {Controller, ControllerOptions} from '../../../../sdk/api/axiom.mjs';
import type {DemoFileHost, ImageMime} from '../../src/demo-file-host';
import type * as WebSDK from '../../../../sdk/web/axiom.mjs';
import {DEMO_SAMPLE_VIDEO_ID, demoBrushCursor, demoToolCursor, type DemoPenCursor} from '../../../shared/demo-controls.mjs';

export type DemoController = Controller;
export const isWebDemo = true;
export const demoLiveSecurity: {
  inspectClientCertificate(fingerprint:string):Promise<boolean>;
  probeLoopbackTls(clientFingerprint:string,serverFingerprint:string,host:string,port:number):Promise<boolean>;
} | null = null;
export const demoLiveTransport: {
  capabilities():Promise<string>;newId():Promise<string>;open(token:string,client:string,server:string,port:number):Promise<string>;
  receive(token:string):Promise<string>;send(token:string,value:string):Promise<void>;close(token:string):Promise<void>;
} | null = null;
export const demoPairingStore: {
  acquire():Promise<void>;release():Promise<void>;load():Promise<string>;save(value:string):Promise<void>;
} | null = null;
// Use the browser compositor for the same non-interactive backing as the iPad glass view.
export const NativeDemoGlass = CSS.supports('backdrop-filter','blur(1px)') ||
  CSS.supports('-webkit-backdrop-filter','blur(1px)') ? function WebGlass({darkAppearance,glassCornerRadius,glassTintColor}: {
    darkAppearance:boolean; glassCornerRadius?:number; glassTintColor?:string;
  }) {
    const tint = darkAppearance ? '#1b2030ab' : '#f7f9ff8c';
    const edge = darkAppearance ? '#9eacd647' : '#60749742';
    const filter = 'blur(18px) saturate(140%)';
    return <div aria-hidden="true" style={{position:'absolute',inset:0,pointerEvents:'none',
      borderRadius:glassCornerRadius ?? 999,backgroundColor:glassTintColor ?? tint,
      backdropFilter:filter,WebkitBackdropFilter:filter,boxShadow:`inset 0 0 0 1px ${edge}, 0 4px 16px #0002`}} />;
  } : null;
export const canvasResolution = undefined;
export const demoInkPreview = (_controller: DemoController) => undefined;

const touchPointer = matchMedia('(pointer: coarse)');
function subscribeTouchPointer(update: () => void) {
  touchPointer.addEventListener('change', update);
  return () => touchPointer.removeEventListener('change', update);
}

export function useDemoTouchControls() {
  return useSyncExternalStore(subscribeTouchPointer, () => touchPointer.matches);
}

const installedSDK = new URL('./axiom.mjs', import.meta.url);
const mounts = new WeakMap<Controller, {key: string; mount: HTMLElement; parking: HTMLElement}>();
let nextBoard = 0;

export async function createDemoController(options: ControllerOptions): Promise<Controller> {
  const {createController}: typeof WebSDK = await import(installedSDK.href);
  const parking = document.createElement('div');
  Object.assign(parking.style, {position: 'fixed', inset: '0', visibility: 'hidden'});
  parking.inert = true;
  const mount = document.createElement('div');
  Object.assign(mount.style, {position: 'absolute', inset: '0', isolation: 'isolate'});
  parking.append(mount);
  document.body.append(parking);
  try {
    const sdk = await createController({...options, mount});
    const controller: Controller = Object.freeze({...sdk,
      close: async () => {
        await sdk.close();
        mount.remove();
        parking.remove();
      },
    });
    mounts.set(controller, {key: String(++nextBoard), mount, parking});
    return controller;
  } catch (error) {
    parking.remove();
    throw error;
  }
}

export function demoControllerKey(controller: Controller) {
  return mounts.get(controller)?.key;
}

export function DemoVideo({left,top,width}: {left:number;top:number;width:number}) {
  return <iframe title="YouTube 视频" src={'https://www.youtube.com/embed/'+DEMO_SAMPLE_VIDEO_ID}
    referrerPolicy="strict-origin-when-cross-origin" allow="encrypted-media; fullscreen; picture-in-picture" allowFullScreen
    style={{position:'absolute',left,top,width,height:width*9/16,border:0,background:'#161922'}} />;
}

export function DemoCanvas({controller, style, onCanvasPress, brushCursor}: {
  brushCursor?: DemoPenCursor;
  controller: Controller;
  style?: ViewProps['style'];
  onCanvasPress?: () => void;
}) {
  const cursor = React.useMemo(() => brushCursor &&
    (['hand','grabbing','select','place'].includes(brushCursor.id)
      ? demoToolCursor(brushCursor.id as Parameters<typeof demoToolCursor>[0],brushCursor.mode).css
      : demoBrushCursor(brushCursor.id,brushCursor.color,brushCursor.mode)?.css), [brushCursor]);
  const slot = useRef<HTMLDivElement>(null);
  useLayoutEffect(() => {
    const target = slot.current;
    const surface = mounts.get(controller);
    if (!target || !surface) return;
    const {mount, parking} = surface;
    target.append(mount);
    parking.remove();
    return () => {
      if (mount.parentElement === target) mount.remove();
    };
  }, [controller]);
  return <View style={style}>
    <div ref={slot} style={{position: 'absolute', inset: 0, cursor}} onPointerDownCapture={onCanvasPress} />
  </View>;
}

export function useDemoObjectKeys(execute?: (key:string)=>void) {
  useEffect(()=>{
    if (!execute) return;
    const handle=(e:KeyboardEvent)=>{
      if (e.defaultPrevented || e.isComposing || e.altKey || e.shiftKey ||
          (e.target as HTMLElement)?.closest?.('input,textarea,select,[contenteditable=true],[role=dialog]')) return;
      const keys:Record<string,string>=e.ctrlKey||e.metaKey
        ? {c:'copy',d:'duplicate',x:'cut',v:'paste'} : {']':'front','[':'back',backspace:'delete',delete:'delete'};
      const action=keys[e.key.toLowerCase()];
      if(action){e.preventDefault();execute(action)}
    };
    window.addEventListener('keydown',handle);
    return ()=>window.removeEventListener('keydown',handle);
  },[execute]);
}
export function useDemoSelectionEscape(dismiss: (() => void) | undefined) {
  useEffect(() => {
    if (!dismiss) return;
    const onKeyDown = (event: KeyboardEvent) => {
      if (event.key !== 'Escape' || event.defaultPrevented) return;
      event.preventDefault();
      dismiss();
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [dismiss]);
}

export const demoSettings = {
  get(key: string) {
    try {
      const saved = localStorage.getItem(key);
      return saved === null ? undefined : JSON.parse(saved);
    } catch {
      return undefined;
    }
  },
  set(values: Record<string, unknown>) {
    try {
      for (const [key, value] of Object.entries(values)) localStorage.setItem(key, JSON.stringify(value));
    } catch {
      // The editor still works when the browser blocks persistent settings.
    }
  },
};

const imageTypes: readonly ImageMime[] = ['image/png', 'image/jpeg', 'image/webp'];
export const defaultFiles: DemoFileHost = {
  async readFont(relativePath) {
    const response = await fetch(new URL('./' + relativePath, import.meta.url));
    if (response.status === 404) return null;
    if (!response.ok) throw new Error('无法读取 Demo 外部字体');
    return new Uint8Array(await response.arrayBuffer());
  },
  async pickImage() {
    const input = document.createElement('input');
    input.type = 'file';
    input.accept = imageTypes.join(',');
    input.hidden = true;
    document.body.append(input);
    try {
      const file = await new Promise<File | null>(resolve => {
        input.addEventListener('change', () => resolve(input.files?.[0] ?? null), {once: true});
        input.addEventListener('cancel', () => resolve(null), {once: true});
        input.click();
      });
      if (!file) return null;
      const mime = imageTypes.find(type => type === file.type);
      if (!mime) throw new Error('请选择 PNG、JPEG 或 WebP 图片。');
      return {bytes: new Uint8Array(await file.arrayBuffer()), mime};
    } finally {
      input.remove();
    }
  },
  async shareImage(filename, bytes) {
    const url = URL.createObjectURL(new Blob([new Uint8Array(bytes)]));
    const link = document.createElement('a');
    link.href = url;
    link.download = filename;
    document.body.append(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  },
};

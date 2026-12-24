import React from 'react';
import type {DemoPenCursor} from '../../shared/demo-controls.mjs';
import {cursorMasks} from './demo-cursor-masks';
import {
  Platform, Settings, TurboModuleRegistry, UIManager, requireNativeComponent,
  type ColorValue, type TurboModule, type ViewProps,
} from 'react-native';
import {AxiomError} from '../../../sdk/react-native/src/index';
import {createNativeController, type NativeController, type NativeControllerOptions} from '../../../sdk/react-native/src/controller';
import NativeAxiom from '../../../sdk/react-native/src/specs/NativeAxiom';
import NativeCanvasView, {type NativeProps} from '../../../sdk/react-native/src/specs/AxiomCanvasViewNativeComponent';
import {decodeImageBytes, encodeImageBytes, type DemoFileHost, type ImageMime} from './demo-file-host';
import type {NativeLiveTransport, NativeLoopbackTransport} from './demo-live-native-socket.mjs';
import {useWindowsPenOverlay} from './demo-windows-chrome';

export function createDemoController(options: NativeControllerOptions) {
  if (Platform.OS === 'android') {
    // Opt in before the first surface attaches. Other Android consumers keep native pixels.
    const demoOptions = {...options, androidCanvasResolution: 1080};
    return createNativeController(demoOptions);
  }
  if (Platform.OS !== 'windows') return createNativeController(options);
  return createNativeController({...options, windowsInkPreview: {
    roundSkiaPreview: false, hideAfter: 'presented', hideDelayMs: 250, ...options.windowsInkPreview,
  }});
}
export type {NativeController as DemoController} from '../../../sdk/react-native/src/controller';

export const isWebDemo = false;
export const DemoVideo: React.ComponentType<{left:number;top:number;width:number}> | null = null;

interface DemoLiveSecurity extends TurboModule {
  inspectClientCertificate(fingerprint:string):Promise<boolean>;
  probeLoopbackTls(clientFingerprint:string,serverFingerprint:string,host:string,port:number):Promise<boolean>;
}
export const demoLiveSecurity = Platform.OS === 'windows'
  ? TurboModuleRegistry.get<DemoLiveSecurity>('AxiomDemoLiveSecurity') : null;
interface DemoLiveTransport extends TurboModule, NativeLiveTransport, NativeLoopbackTransport {
  capabilities():Promise<string>;
  getConstants(): {localPort: number; drawProgress?: boolean};
  readDrawProgress(): Promise<string>;
}
interface DemoPairingStore extends TurboModule {
  acquire():Promise<void>;release():Promise<void>;load():Promise<string>;save(value:string):Promise<void>;
}
export const demoLiveTransport = Platform.OS === 'windows'
  ? TurboModuleRegistry.get<DemoLiveTransport>('AxiomDemoLiveTransport') : null;
export const demoPairingStore = Platform.OS === 'windows'
  ? TurboModuleRegistry.get<DemoPairingStore>('AxiomDemoPairingStore') : null;

// Apple hosts provide Settings. Windows and Android keep a single Demo-only
// preference record and expose its initial value before the first board starts.
interface DemoPreferencesModule extends TurboModule {
  getConstants(): {initial:string};
  save(value:string): void;
}
function makeDemoSettings() {
  if (Platform.OS!=='windows' && Platform.OS!=='android') return Settings;
  const host = TurboModuleRegistry.get<DemoPreferencesModule>('AxiomDemoPreferences');
  let prefs:Record<string,unknown> = {};
  try {
    const saved = JSON.parse(host?.getConstants().initial ?? '{}');
    if (saved && typeof saved==='object' && !Array.isArray(saved)) prefs=saved;
  } catch { /* Ignore a damaged local preference record. */ }
  return {
    get: (key:string) => prefs[key],
    set: (values:Record<string,unknown>) => {
      prefs = {...prefs,...values};
      host?.save(JSON.stringify(prefs));
    },
  };
}
export const demoSettings = makeDemoSettings();
export const demoControllerKey = (controller: NativeController) => controller.sessionToken;
export const demoInkPreview = (controller: NativeController) => controller.windowsInkPreview ?? controller.androidInkPreview;
export type CanvasResolution = Readonly<{
  attachment: string;
  limit: number;
  windowWidth: number;
  windowHeight: number;
  renderWidth: number;
  renderHeight: number;
}>;

const resolutionCommand = Platform.OS === 'windows' ? 'windowsCanvasResolution'
  : Platform.OS === 'android' ? 'androidCanvasResolution' : undefined;
export const canvasResolution = resolutionCommand
  ? async (controller: NativeController, change?: {attachment: string; limit: number}): Promise<CanvasResolution> => {
    const request = {command: resolutionCommand, action: change ? 'set' : 'read', ...change};
    const reply = JSON.parse(await NativeAxiom.request(controller.sessionToken, JSON.stringify(request), []));
    if (!reply.ok) throw new AxiomError(reply.code ?? 'REJECTED');
    return reply.value;
  }
  : undefined;

export function useDemoObjectKeys(_execute?: (key:string)=>void) {}
export function useDemoSelectionEscape(_dismiss: (() => void) | undefined) {}
export function useDemoTouchControls() {
  return Platform.OS === 'android' || (Platform.OS === 'ios' && Platform.isPad);
}

// Prepare the cursor on brush/color changes, never in the pointer stream.
// The host receives generic pixels and a hotspot, independent of pen types.
function cursorPixels({id,color,mode}: DemoPenCursor) {
  const {x,y,pixels} = cursorMasks[id];
  const result = new Array<number>(2+32*32).fill(0);
  result[0]=x;
  result[1]=y;
  const ink=parseInt(color.slice(1),16);
  for(let i=0;i<pixels.length;i+=2){
    const mask=pixels[i+1];
    const edge=mask>>>16, tip=(mask>>>8)&255, body=mask&255;
    const light=mode==='dark'?edge:body;
    const dark=mode==='dark'?body:edge;
    const alpha=edge+tip+body;
    const channel=(shift:number,base:number) =>
      Math.round((255*light+base*dark+((ink>>>shift)&255)*tip)/alpha);
    result[2+pixels[i]]=(alpha<<24)|(channel(16,22)<<16)|(channel(8,25)<<8)|channel(0,34);
  }
  return result;
}

type DemoCanvasProps = Omit<NativeProps, 'sessionToken' | 'mouseCursorPixels'> & {
  brushCursor?: DemoPenCursor;
  controller: NativeController;
  onCanvasPress?: () => void;
};
export const DemoCanvas = React.forwardRef<React.ComponentRef<typeof NativeCanvasView>, DemoCanvasProps>(
  function DemoCanvas({controller, brushCursor, onCanvasPress: _onCanvasPress, ...props}, ref) {
    const cursor = React.useMemo(() => brushCursor && cursorPixels(brushCursor), [brushCursor]);
    const pens = useWindowsPenOverlay();
    return <NativeCanvasView {...props} mouseCursorPixels={cursor} windowsPenOverlay={pens} ref={ref} sessionToken={controller.sessionToken} />;
  });

const demoGlassViewName = 'AxiomDemoGlass';
export const NativeDemoGlass = Platform.OS === 'ios' && Platform.isPad &&
    Number.parseInt(String(Platform.Version), 10) >= 26 && UIManager.hasViewManagerConfig(demoGlassViewName)
  ? requireNativeComponent<ViewProps & {
    darkAppearance: boolean;
    glassTintColor?: ColorValue;
    glassCornerRadius?: number;
    glassAuxiliary?: boolean;
  }>(demoGlassViewName) : null;

interface DemoImagePicker extends TurboModule {
  pickImage(): Promise<{base64: string; mime: ImageMime} | null>;
  pickProject?(): Promise<string | null>;
  saveImage?(filename: string, base64: string): Promise<void>;
}

interface NativeDemoFiles extends DemoImagePicker {
  shareImage(filename: string, base64: string): Promise<void>;
  pickDiagnostic?(): Promise<string | null>;
  shareDiagnostic?(base64: string): Promise<void>;
  listDiagnosticFonts?(): Promise<Record<string, number>>;
  readDiagnosticFont?(sha256: string): Promise<string>;
  readDemoFont?(relativePath: string): Promise<string | null>;
  transformDiagnosticSnapshot?(base64: string, byteLength: number): Promise<string>;
}

const nativeFiles = TurboModuleRegistry.get<NativeDemoFiles>('AxiomDemoFiles');
const nativePicker = nativeFiles ?? TurboModuleRegistry.get<DemoImagePicker>('AxiomDemoImagePicker');
export const defaultFiles: DemoFileHost = {
  readFont: nativeFiles?.readDemoFont ? async path => {
    const data = await nativeFiles.readDemoFont!(path);
    return data == null ? null : decodeImageBytes(data);
  } : undefined,
  pickImage: nativePicker ? async () => {
    const image = await nativePicker.pickImage();
    return image && {bytes: decodeImageBytes(image.base64), mime: image.mime};
  } : undefined,
  pickProject: nativePicker?.pickProject ? async () => {
    const file = await nativePicker.pickProject!();
    return file === null ? null : decodeImageBytes(file);
  } : undefined,
  shareImage: nativeFiles ? (filename, bytes) => nativeFiles.shareImage(filename, encodeImageBytes(bytes))
    : nativePicker?.saveImage ? (filename, bytes) => nativePicker.saveImage!(filename, encodeImageBytes(bytes)) : undefined,
  pickDiagnostic: nativeFiles?.pickDiagnostic ? async () => {
    const file = await nativeFiles.pickDiagnostic!();
    return file === null ? null : decodeImageBytes(file);
  } : undefined,
  shareDiagnostic: nativeFiles?.shareDiagnostic ? bytes => nativeFiles.shareDiagnostic!(encodeImageBytes(bytes)) : undefined,
  diagnosticFonts: nativeFiles?.listDiagnosticFonts && nativeFiles.readDiagnosticFont ? async () => {
    const entries = await nativeFiles.listDiagnosticFonts!();
    return new Map(Object.entries(entries).map(([hash, byteLength]) =>
      [hash, {byteLength, read: async () => decodeImageBytes(await nativeFiles.readDiagnosticFont!(hash))}]));
  } : undefined,
  diagnosticCompression: nativeFiles?.transformDiagnosticSnapshot ? {
    gzip: async bytes => decodeImageBytes(await nativeFiles.transformDiagnosticSnapshot!(encodeImageBytes(bytes), 0)),
    gunzip: async (bytes, size) => decodeImageBytes(await nativeFiles.transformDiagnosticSnapshot!(encodeImageBytes(bytes), size)),
  } : undefined,
};

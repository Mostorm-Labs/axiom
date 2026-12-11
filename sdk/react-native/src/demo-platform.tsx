import React from 'react';
import {
  NativeModules, Platform, Settings, TurboModuleRegistry, UIManager, requireNativeComponent,
  type ColorValue, type TurboModule, type ViewProps,
} from 'react-native';
import {AxiomError} from './index';
import type {NativeController} from './controller';
import NativeAxiom from './specs/NativeAxiom';
import NativeCanvasView, {type NativeProps} from './specs/AxiomCanvasViewNativeComponent';
import {decodeImageBytes, encodeImageBytes, type DemoFileHost, type ImageMime} from './demo-file-host';

export {createNativeController as createDemoController} from './controller';
export type {NativeController as DemoController} from './controller';

export const isWebDemo = false;
export const demoSettings = Settings;
export const demoControllerKey = (controller: NativeController) => controller.sessionToken;
export type WindowsCanvasResolution = Readonly<{
  attachment: string;
  limit: number;
  windowWidth: number;
  windowHeight: number;
  renderWidth: number;
  renderHeight: number;
}>;

export const windowsCanvasResolution = Platform.OS === 'windows'
  ? async (controller: NativeController, change?: {attachment: string; limit: number}): Promise<WindowsCanvasResolution> => {
    const request = {command: 'windowsCanvasResolution', action: change ? 'set' : 'read', ...change};
    const reply = JSON.parse(await NativeAxiom.request(controller.sessionToken, JSON.stringify(request), []));
    if (!reply.ok) throw new AxiomError(reply.code ?? 'REJECTED');
    return reply.value;
  }
  : undefined;

export function useDemoSelectionEscape(_dismiss: (() => void) | undefined) {}
export function useDemoTouchControls() {
  return Platform.OS === 'ios' && Platform.isPad;
}

type DemoCanvasProps = Omit<NativeProps, 'sessionToken'> & {
  controller: NativeController;
  onCanvasPress?: () => void;
};
export const DemoCanvas = React.forwardRef<React.ComponentRef<typeof NativeCanvasView>, DemoCanvasProps>(
  function DemoCanvas({controller, onCanvasPress: _onCanvasPress, ...props}, ref) {
    return <NativeCanvasView {...props} ref={ref} sessionToken={controller.sessionToken} />;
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
  shareImage: nativeFiles ? (filename, bytes) => nativeFiles.shareImage(filename, encodeImageBytes(bytes)) : undefined,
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

interface S65PreviewHost {
  available: boolean;
  configure(canvasTag: number, enabled: boolean, width: number, argb: number): void;
}

const s65PreviewHost = Platform.OS === 'android'
  ? NativeModules.AxiomXbhInkPreview as S65PreviewHost | undefined
  : undefined;
export const s65Preview = s65PreviewHost?.available && typeof s65PreviewHost.configure === 'function'
  ? s65PreviewHost
  : undefined;

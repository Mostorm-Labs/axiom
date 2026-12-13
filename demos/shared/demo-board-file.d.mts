import type {Controller, ControllerOptions, RuntimeState, Id128} from '../../sdk/api/axiom.mjs';

interface DiagnosticPart {
  readonly size: number;
  arrayBuffer(): Promise<ArrayBuffer>;
}

export type DiagnosticFonts = ReadonlyMap<string, {
  byteLength: number;
  read(): Promise<Uint8Array>;
}>;

export interface DiagnosticCompression {
  gzip(bytes: Uint8Array): Promise<Uint8Array>;
  gunzip(bytes: Uint8Array, byteLength: number): Promise<Uint8Array>;
}

interface DiagnosticResource {
  id: string;
  byteLength: number;
  builtinSha256?: string;
  deferred?: true;
}

export interface DiagnosticBoard {
  header: {
    version: 1 | 2;
    documentId: Id128;
    documentRevision: string;
    recoveryFrontier: number[];
    checkpointDigest: number[];
    camera: RuntimeState['camera'];
    resources: DiagnosticResource[];
  };
  snapshot: DiagnosticPart;
  resources: ReadonlyMap<string, DiagnosticPart | {readonly size: number; readonly builtinSha256: string; readonly deferred?: true}>;
}

export function readSettledBoard(runtime: Controller): Promise<RuntimeState>;
export function diagnosticRestoreOptions(board: DiagnosticBoard):
  Promise<Required<Pick<ControllerOptions, 'documentId' | 'restore'>>>;
export function captureBoardBytes(runtime: Controller, cacheProfile: string, dpr: number,
  options?: {fonts?: DiagnosticFonts; compression?: DiagnosticCompression}): Promise<Uint8Array>;
export function readBoardBytes(bytes: Uint8Array, compression?: DiagnosticCompression): Promise<DiagnosticBoard>;
export function restoreBoardResources(runtime: Controller, board: DiagnosticBoard, fonts?: DiagnosticFonts): Promise<void>;
export function restoreBoardView(runtime: Controller, board: Pick<DiagnosticBoard['header'], 'camera'>): Promise<void>;

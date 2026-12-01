import type {Controller, RuntimeState} from '@mostorm/axiom-react-native';

interface DiagnosticPart {
  readonly size: number;
  arrayBuffer(): Promise<ArrayBuffer>;
}

export interface DiagnosticBoard {
  header: {
    documentId: string;
    documentRevision: string;
    recoveryFrontier: number[];
    checkpointDigest: number[];
    camera: RuntimeState['camera'];
  };
  snapshot: DiagnosticPart;
  resources: ReadonlyMap<string, DiagnosticPart>;
}

export function readSettledBoard(runtime: Controller): Promise<RuntimeState>;
export function captureBoardBytes(runtime: Controller, cacheProfile: string, dpr: number): Promise<Uint8Array>;
export function readBoardBytes(bytes: Uint8Array): Promise<DiagnosticBoard>;
export function restoreBoardResources(runtime: Controller, board: DiagnosticBoard): Promise<void>;
export function restoreBoardView(runtime: Controller, board: Pick<DiagnosticBoard['header'], 'camera'>): Promise<void>;

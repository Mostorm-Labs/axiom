import type {Controller, ScenePatch, SceneImportResult, AtomicSceneResult} from '../../../sdk/api/axiom.mjs';
import type {NativeLoopbackTransport} from '../src/demo-live-native-socket.mjs';

export interface NativeCodexDrawing extends Pick<NativeLoopbackTransport, 'newId'|'send'|'receive'|'close'> {
  startPrompt(id: string, prompt: string): Promise<number>;
  waitPrompt(id: string): Promise<string>;
  stopPrompt(id: string): void;
  readPromptCredential(id: string): Promise<string>;
  openPrompt(token: string, id: string): Promise<string>;
}

export type DrawingStatus = 'starting'|'connecting'|'waiting'|'planning'|'drawing'|'finishing'|'stopped'|'done'|'noChanges'|'partial'|
  'codex'|'unavailable'|'busy'|'failed'|'missing'|'network'|'timeout'|'limit'|'context'|'launch'|'request'|'unmounted'|'disconnected'|'rejected';
export type DrawingCommit = (changes:ScenePatch[], receipt:SceneImportResult|AtomicSceneResult)=>void;
export type DrawingPreparation = (changes:ScenePatch[])=>Promise<void>;
export const promptLimit: number;
export function createCodexDrawing(options: {
  native: NativeCodexDrawing;
  controller: Controller;
  isCurrent(): boolean;
  drawingInsets?(): {left:number; top:number; right:number; bottom:number};
  onState(status: DrawingStatus): void;
  onCommitted?: DrawingCommit;
  onPreparing?: DrawingPreparation;
  onDisplay?(request:string, drawing:boolean):void;
}): {send(prompt: string): Promise<void>; cancel(): void};

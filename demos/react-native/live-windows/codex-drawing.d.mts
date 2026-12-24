import type {Controller} from '../../../sdk/api/axiom.mjs';
import type {NativeLoopbackTransport} from '../src/demo-live-native-socket.mjs';

export interface NativeCodexDrawing extends Pick<NativeLoopbackTransport, 'newId'|'send'|'receive'|'close'> {
  startPrompt(id: string, prompt: string): Promise<number>;
  waitPrompt(id: string): Promise<string>;
  stopPrompt(id: string): void;
  readPromptCredential(id: string): Promise<string>;
  openPrompt(token: string, id: string): Promise<string>;
}

export type DrawingStatus = 'starting'|'drawing'|'stopped'|'done'|'noChanges'|'partial'|'codex'|'unavailable'|'busy'|'failed';
export const promptLimit: number;
export function createCodexDrawing(options: {
  native: NativeCodexDrawing;
  controller: Controller;
  isCurrent(): boolean;
  onState(status: DrawingStatus): void;
}): {send(prompt: string): Promise<void>; cancel(): void};

import type { Controller } from '../../../sdk/api/axiom.mjs';
import type { NativeLoopbackTransport } from '../src/demo-live-native-socket.mjs';

export type LocalLiveState = 'stopped' | 'connecting' | 'connected' | 'disconnected';
export function createMountedLocalLive(options: {
  native: NativeLoopbackTransport;
  port: number;
  controller: Controller;
  isCurrent(): boolean;
  onWrite?: () => ((success:boolean) => void) | undefined;
  onState(state: LocalLiveState): void;
}): {grant(): Promise<void>; revoke(): void; readonly target: {sessionId:string; canvasId:string; connectionId:string} | null};

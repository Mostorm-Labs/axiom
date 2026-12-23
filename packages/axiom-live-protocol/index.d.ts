/** Candidate wire DTOs; they do not define SDK semantic values. */
export declare const LIVE_PROTOCOL: 'axiom-live/1';
export type SceneMethod = 'scene.read' | 'scene.import' | 'scene.patch' | 'scene.screenshot' | 'scene.patchAtomic';
export declare const SCENE_METHODS: readonly SceneMethod[];
export type LiveTarget = { sessionId: string; canvasId: string; connectionId: string };
export type RegisterParams = { protocol: typeof LIVE_PROTOCOL; token: string; sessionId: string; canvasId: string; generation: string; capabilities: SceneMethod[] };
export type JsonRpcRequest<T = unknown> = { jsonrpc: '2.0'; id: string | number; method: string; params: T };
export type JsonRpcResponse<T = unknown> = { jsonrpc: '2.0'; id: string | number; result: T } | { jsonrpc: '2.0'; id: string | number; error: { code: number; message: string; data?: unknown } };
export type SceneReadParams = { target: LiveTarget };
export type SceneImportParams = { target: LiveTarget; basis: unknown; scene: unknown };
export type ScenePatchParams = { target: LiveTarget; basis: unknown; changes: unknown[] };
export type SceneScreenshot = { mimeType: 'image/png'; data: string; width: number; height: number; generation: string };

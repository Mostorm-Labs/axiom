// Host-owned, in-process adapter. It does not discover, attach to, or expose a
// Runtime; the host must explicitly provide the public controller and policy.
export type LiveRuntime = {
  exportSceneJson(): Promise<any>;
  importSceneJson(scene: any, options: { basis: any }): Promise<any>;
  applyScenePatch(changes: any[], options: { basis: any }): Promise<any>;
  exportImage?(options: {format:'png'}): Promise<{bytes:Uint8Array;mimeType:string;width:number;height:number;generation:string}>;
};

export type LivePermission = 'read' | 'write';

export function createLiveBridge(runtime: LiveRuntime, authorize: (permission: LivePermission) => boolean) {
  let closed = false;
  let pending: Promise<unknown> = Promise.resolve();
  const invoke = <T>(permission: LivePermission, operation: () => Promise<T>): Promise<T> => {
    const next = pending.then(async () => {
      if (closed || !authorize(permission)) throw new Error('LIVE_ACCESS_DENIED');
      return await operation();
    });
    pending = next.catch(() => {});
    return next;
  };
  return {
    read: () => invoke('read', () => runtime.exportSceneJson()),
    import: (scene: any, basis: any) => invoke('write', () => runtime.importSceneJson(scene, { basis })),
    patch: (changes: any[], basis: any) => invoke('write', () => runtime.applyScenePatch(changes, { basis })),
    screenshot: () => invoke('read', async () => {
      if (!runtime.exportImage) throw new Error('LIVE_SCREENSHOT_UNSUPPORTED');
      const image = await runtime.exportImage({format:'png'});
      if (image.mimeType !== 'image/png' || image.bytes.byteLength > 8 * 1024 * 1024) throw new Error('LIVE_SCREENSHOT_INVALID_OR_TOO_LARGE');
      return image;
    }),
    revoke: () => { closed = true; },
  };
}

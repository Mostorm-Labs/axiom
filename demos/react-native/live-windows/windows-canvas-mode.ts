import {useCallback, useLayoutEffect, useRef, useState} from 'react';
import {Platform, TurboModuleRegistry, type TurboModule} from 'react-native';

interface CanvasMode extends TurboModule {
  arm():Promise<number>;
  waitForRestore(serial:number):Promise<void>;
  cancel(serial:number):void;
}
const native = Platform.OS === 'windows' ? TurboModuleRegistry.get<CanvasMode>('AxiomCanvasMode') : null;

// Presentation belongs to the board. Neither a request nor its completion
// can change the user's choice to hide or reveal the controls.
export function useWindowsCanvasMode(enabled:boolean) {
  const [mode,setMode] = useState<'normal'|'canvas'|'input'>('normal');
  const revision = useRef(0);
  const lease = useRef(0);
  const restore = useCallback(() => {
    ++revision.current;
    if (lease.current) native?.cancel(lease.current);
    lease.current = 0;
    setMode('normal');
  }, []);
  useLayoutEffect(() => {
    if (!enabled) restore();
    return () => {
      ++revision.current;
      if (lease.current) native?.cancel(lease.current);
      lease.current = 0;
    };
  }, [enabled, restore]);
  const hide = useCallback(async (display:'canvas'|'input') => {
    if (!enabled || !native || lease.current) return;
    const request = ++revision.current;
    try {
      const serial = await native.arm();
      if (!serial) return;
      if (revision.current !== request) { native.cancel(serial); return; }
      lease.current = serial;
      const restored = native.waitForRestore(serial);
      setMode(display);
      await restored;
    } catch { /* Keep controls visible if Windows cannot arm recovery. */ }
    finally {
      if (revision.current === request) restore();
    }
  }, [enabled,restore]);
  return {hidden:enabled && mode !== 'normal', canvasOnly:enabled && mode === 'canvas',
    inputOnly:enabled && mode === 'input', available:!!native, restore, hide};
}

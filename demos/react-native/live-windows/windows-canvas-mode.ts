import {useCallback, useLayoutEffect, useReducer, useRef} from 'react';
import type {DrawingStatus} from './codex-drawing.mjs';
import {canvasMode, initialCanvasMode} from '../src/windows-canvas-mode.mjs';

// Component updates do not own a drawing's lifetime. Keep one request identity
// from admission through completion, including the brief finished preview.
export function useWindowsCanvasMode(enabled:boolean, onDrawingState:(state:DrawingStatus)=>void) {
  const [state, dispatch] = useReducer(canvasMode, initialCanvasMode);
  const serial = useRef(0);
  const prompt = useRef('');
  const slow = useRef('');
  const normal = useRef('');
  const onPrompt = useCallback((status:DrawingStatus) => {
    onDrawingState(status);
    if (status === 'starting') {
      prompt.current = 'prompt-' + ++serial.current;
      dispatch({type:'begin', request:prompt.current});
    } else if (!['connecting','waiting','planning','drawing','finishing'].includes(status)) {
      dispatch({type:'end', request:prompt.current, success:status === 'done'});
      prompt.current = '';
    }
  }, [onDrawingState]);
  const onWrite = useCallback(() => {
    if (slow.current) return;
    const request = 'write-' + ++serial.current;
    normal.current = request;
    dispatch({type:'begin',request});
    return (success:boolean) => {
      if (normal.current !== request || slow.current) return;
      dispatch({type:'end',request,success});
      normal.current = '';
    };
  }, []);
  const onProgress = useCallback((id?:string, phase?:string) => {
    if (id && (phase === 'moving' || phase === 'checking' || phase === 'committed')) {
      const request = 'slow-' + id;
      if (slow.current !== request) {
        slow.current = request;
        normal.current = '';
        dispatch({type:'begin', request});
      }
    } else if (slow.current || normal.current && !id) {
      dispatch({type:'end', request:slow.current || normal.current, success:phase === 'complete'});
      slow.current = '';
      normal.current = '';
    }
  }, []);
  useLayoutEffect(() => {
    if (!enabled) dispatch({type:'restore'});
  }, [enabled]);
  useLayoutEffect(() => {
    if (!state.holding || !state.request) return;
    const request = state.request;
    const timer = setTimeout(() => dispatch({type:'expire',request}), 2300);
    return () => clearTimeout(timer);
  }, [state]);
  const restore = useCallback(() => dispatch({type:'restore'}), []);
  const hide = useCallback(() => dispatch({type:'hide'}), []);
  return {hidden:enabled && state.mode !== 'visible', onPrompt, onWrite, onProgress, restore, hide};
}

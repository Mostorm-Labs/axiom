// Keep presentation separate from board permits, editing state and request lifetime.
// A read or a grant never starts a drawing. A restored request stays restored.
export const initialCanvasMode = Object.freeze({mode:'visible'});

export function canvasMode(state, event) {
  switch (event.type) {
    case 'hide': return {...state, mode:'manual', holding:false};
    case 'restore': return {...state, mode:'visible', holding:false};
    case 'begin':
      if (event.request === state.request && !state.holding) return state;
      return {mode:state.mode === 'manual' ? 'manual' : 'auto', request:event.request};
    case 'end':
      if (event.request !== state.request) return state;
      if (state.mode === 'manual') return {mode:'manual'};
      return state.mode === 'auto' && event.success ? {...state, holding:true} : initialCanvasMode;
    case 'expire':
      return state.holding && state.request === event.request ? initialCanvasMode : state;
    default: return state;
  }
}

// Use the same flat linear brush glyphs as the earlier landscape toolbar.
// Move to a second centred row if the two header groups would overlap.
export function windowsFlatToolbar(width, titleWidth, rightWidth, compact, gutter) {
  const cell = compact ? 40 : 44;
  const height = cell + 6;
  const inset = Math.max(titleWidth, rightWidth) + gutter + 10;
  const preferred = width - 2 * inset;
  const stacked = preferred < 6 * cell + 32;
  const available = Math.max(0, stacked ? width - 2*gutter : preferred);
  const count = Math.max(1,Math.min(15,Math.floor((available - 32)/cell)));
  const history = count >= 6;
  const hand = count >= 9;
  const eraser = count >= 7;
  const pens = Math.max(1, Math.min(8,count - 3 - (history ? 2 : 0) - (hand ? 1 : 0) - (eraser ? 1 : 0)));
  return {available, stacked, cell, height, history, hand, eraser, pens};
}

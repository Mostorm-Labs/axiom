// Use the same flat linear brush glyphs as the earlier landscape toolbar.
// Move to a second centred row if the two header groups would overlap.
export function windowsFlatToolbar(width, titleWidth, rightWidth, compact, gutter) {
  const cell = compact ? 40 : 44;
  const height = cell + 6;
  const inset = Math.max(titleWidth, rightWidth) + gutter + 10;
  const preferred = width - 2 * inset;
  const stacked = preferred < 11 * cell + 32;
  const available = Math.max(0, stacked ? width - 2*gutter : preferred);
  const count = Math.max(1,Math.min(11,Math.floor((available - 32)/cell)));
  const history = count >= 6;
  const hand = count >= 9;
  const eraser = count >= 7;
  const pens = Math.max(1, Math.min(4,count - 3 - (history ? 2 : 0) - (hand ? 1 : 0) - (eraser ? 1 : 0)));
  return {available, stacked, cell, height, history, hand, eraser, pens};
}

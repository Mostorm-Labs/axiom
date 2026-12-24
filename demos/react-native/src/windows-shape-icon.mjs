// canvas.pen, 02 · 编辑器: fMvN9 “Shape · 2×2”, used by m0Nvyg.
// Pencil strokes are in the 32-point node's coordinates; SVG's 24-unit
// viewBox needs a 24/32 conversion to preserve those displayed widths.
import {windowsVectorUri} from './windows-pen-art.mjs';
export function windowsShapeSvg(color) {
  const ink=/^#[0-9a-f]{6}$/i.test(color)?color:'#212535';
  return `<svg xmlns="http://www.w3.org/2000/svg" width="100%" height="100%" viewBox="0 0 24 24" fill="none" stroke="${ink}" stroke-linecap="round" stroke-linejoin="round"><path stroke-width="1.0725" d="M4.8 3.8h4.25q1 0 1 1v4.25q0 1-1 1h-4.25q-1 0-1-1v-4.25q0-1 1-1z"/><path stroke-width="1.1625" d="M17 3.25l3.8 6.75h-7.6z"/><path stroke-width="1.14" d="M6.9 13.25l3.8 3.75-3.8 3.75-3.8-3.75z"/><path stroke-width="1.125" d="M20.4 17a3.4 3.4 0 1 1-6.8 0 3.4 3.4 0 1 1 6.8 0z"/></svg>`;
}
export function windowsShapeUri(color,windows) { return windowsVectorUri(windowsShapeSvg(color),windows); }

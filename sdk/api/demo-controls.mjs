/**
 * Shared product-demo control vocabulary.
 *
 * Runtime state and command execution remain owned by the SDK Controller.
 */
export const DEMO_BRUSHES = Object.freeze([
  Object.freeze({id: 'round', label: '圆头笔', profileId: 'round-handdrawn', revision: 4}),
  Object.freeze({id: 'marker', label: '马克笔', profileId: 'marker-compact-v1', revision: 4}),
  Object.freeze({id: 'chalk', label: '粉笔', profileId: 'chalk-compact-v1', revision: 3}),
  Object.freeze({id: 'crayon', label: '蜡笔', profileId: 'crayon-wax-v1', revision: 3}),
  Object.freeze({id: 'watercolor', label: '水彩笔', profileId: 'watercolor-lite-v1', revision: 3}),
  Object.freeze({id: 'laser', label: '激光笔', profileId: 'laser-transient', revision: 1}),
]);

export const DEMO_DRAWING_TOOLS = Object.freeze([
  Object.freeze({id: 'ink', label: '画笔', runtimeTool: 'ink', toolCode: 0}),
  Object.freeze({id: 'text', label: '文字', runtimeTool: 'text', toolCode: 4}),
  Object.freeze({id: 'objectEraser', label: '对象橡皮擦', runtimeTool: 'objectEraser', toolCode: 2}),
  Object.freeze({id: 'partialEraser', label: '局部橡皮擦', runtimeTool: 'partialEraser', toolCode: 2}),
  Object.freeze({id: 'select', label: '选择', runtimeTool: 'select', toolCode: 1}),
  Object.freeze({id: 'hand', label: '平移', runtimeTool: 'hand', toolCode: 3}),
]);

export const DEMO_BOARD_ACTIONS = Object.freeze([
  Object.freeze({id: 'undo', label: '撤销'}),
  Object.freeze({id: 'redo', label: '重做'}),
  Object.freeze({id: 'fit', label: '适配'}),
  Object.freeze({id: 'background', label: '背景'}),
  Object.freeze({id: 'export', label: '导出'}),
  Object.freeze({id: 'detach', label: '重挂载'}),
]);

export const DEMO_PRESSURE_SOURCES = Object.freeze([
  Object.freeze({id: 1, label: '模拟压力（默认）'}),
  Object.freeze({id: 2, label: '设备压力'}),
]);

export const DEMO_SHAPES = Object.freeze([
  Object.freeze({id: 'rectangle', label: '矩形'}),
  Object.freeze({id: 'ellipse', label: '椭圆'}),
  Object.freeze({id: 'triangle', label: '三角形'}),
  Object.freeze({id: 'line', label: '直线'}),
  Object.freeze({id: 'arrow', label: '连线'}),
  Object.freeze({id: 'sticky', label: '便签'}),
]);

export const DEMO_SELECTION_MODES = Object.freeze([
  Object.freeze({id: 'point', label: '点选'}),
  Object.freeze({id: 'rectangle', label: '框选'}),
  Object.freeze({id: 'lasso', label: '套索'}),
]);

export const DEMO_ERASER_MODES = Object.freeze([
  Object.freeze({id: 'objectEraser', label: '整个对象'}),
  Object.freeze({id: 'partialEraser', label: '局部擦除'}),
]);

export const DEMO_PAPER_BACKGROUNDS = Object.freeze({
  parchment: Object.freeze({color: '#f3dfb5', patternColor: '#88552b', opacity: 0.52}),
  notebook: Object.freeze({color: '#fffefd', patternColor: '#779ec7', opacity: 0.48}),
});

const selectionToolbarKinds = {1: 'shape', 2: 'image', 4: 'text', 5: 'ink', 6: 'ink', 8: 'sticky', 11: 'table'};

export function resolveDemoSelectionToolbar({count, kind}) {
  return count === 1 ? selectionToolbarKinds[kind] ?? null : null;
}

export function describeDemoImage(bytes) {
  if ([137, 80, 78, 71, 13, 10, 26, 10].every((byte, i) => bytes[i] === byte)) {
    return {filename: 'axiom-image.png', mimeType: 'image/png'};
  }
  if (bytes[0] === 255 && bytes[1] === 216 && bytes[2] === 255) {
    return {filename: 'axiom-image.jpg', mimeType: 'image/jpeg'};
  }
  if ([82, 73, 70, 70].every((byte, i) => bytes[i] === byte) &&
      [87, 69, 66, 80].every((byte, i) => bytes[i + 8] === byte)) {
    return {filename: 'axiom-image.webp', mimeType: 'image/webp'};
  }
  return null;
}

export function positionDemoShapeToolbar(bounds, transform, viewport, size) {
  const [left, top, right, bottom] = bounds;
  const [a, b, c, d, tx, ty] = transform;
  const [minX, minY, maxX, maxY] = viewport;
  const [width, height] = size;
  if (width > maxX - minX || height > maxY - minY) return null;
  const corners = [[left, top], [right, top], [right, bottom], [left, bottom]];
  const xs = corners.map(([x, y]) => a * x + c * y + tx);
  const ys = corners.map(([x, y]) => b * x + d * y + ty);
  const x0 = Math.min(...xs), x1 = Math.max(...xs);
  const y0 = Math.min(...ys), y1 = Math.max(...ys);
  if (x1 < minX || x0 > maxX || y1 < minY || y0 > maxY) return null;
  // Leave room for the rotation grip above and the port below the selection.
  const aboveY = y0 - 42 - height, belowY = y1 + 24;
  const above = aboveY - minY, below = maxY - belowY - height;
  const placeAbove = above >= 0 || (below < 0 && above >= below);
  const clamp = (value, min, max) => Math.min(Math.max(value, min), max);
  return {
    x: clamp((x0 + x1 - width) / 2, minX, maxX - width),
    y: clamp(placeAbove ? aboveY : belowY, minY, maxY - height),
    placement: placeAbove ? 'above' : 'below',
    selection: [x0, y0, x1, y1],
  };
}

export function resolveDemoBrushChoices(available = DEMO_BRUSHES) {
  const revisions = new Map();
  for (const preset of available ?? []) {
    if (!preset || typeof preset.profileId !== 'string' || !Number.isInteger(preset.revision)) continue;
    const previous = revisions.get(preset.profileId);
    if (previous === undefined || preset.revision > previous) revisions.set(preset.profileId, preset.revision);
  }
  return DEMO_BRUSHES
    .filter(brush => revisions.has(brush.profileId))
    .map(brush => Object.freeze({...brush, revision: revisions.get(brush.profileId)}));
}

function shapeOutlineColor(fill, alpha = 1) {
  const rgb = fill.slice(0, 3);
  const lightness = (Math.min(...rgb) + Math.max(...rgb)) / 2;
  const target = lightness < 0.25 ? lightness + 0.18 : lightness * 0.65;
  // Preserve hue as lightness changes. Limit saturation gain for near-white tints.
  const range = Math.min(lightness, 1 - lightness);
  const gain = range ? Math.min(4, 0.8 * Math.min(target, 1 - target) / range) : 0;
  return [...rgb.map(c => Math.round((target + (c - lightness) * gain) * 255) / 255), alpha];
}

export function createDemoCreationAppearance({readDefaults, setDefaults}) {
  let palettes;
  let active = 'other';
  let matchShapeOutline = true;
  let tail = Promise.resolve();
  const enqueue = action => {
    const result = tail.then(action);
    tail = result.catch(() => {});
    return result;
  };
  return {
    select: shape => enqueue(async () => {
      const next = ['rectangle', 'ellipse', 'triangle'].includes(shape) ? 'shape'
        : shape === 'sticky' ? 'sticky' : 'other';
      if (next === active) return;
      const {fill, fillKind, stroke, strokeEnabled} = (await readDefaults()).values;
      const current = {fill, fillKind, stroke, strokeEnabled};
      if (!palettes) {
        const shapeFill = [228 / 255, 239 / 255, 250 / 255, 1];
        palettes = {
          other: current,
          shape: {fill: shapeFill, fillKind: 'solid', stroke: shapeOutlineColor(shapeFill), strokeEnabled: true},
          sticky: {...current, fill: [1, 235 / 255, 173 / 255, 1], fillKind: 'solid', strokeEnabled: false},
        };
      }
      await setDefaults(palettes[next]);
      palettes[active] = current;
      active = next;
    }),
    patch: patch => enqueue(async () => {
      const manualOutline = active === 'shape' && patch.stroke !== undefined;
      if (active === 'shape' && matchShapeOutline && patch.fill && !manualOutline) {
        const {stroke} = (await readDefaults()).values;
        patch = {...patch, stroke: shapeOutlineColor(patch.fill, stroke[3])};
      }
      const result = await setDefaults(patch);
      if (manualOutline) matchShapeOutline = false;
      return result;
    }),
  };
}

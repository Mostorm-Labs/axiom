import {writeFile} from 'node:fs/promises';
import {
  demoIconSvg, createDemoCreationAppearance, DEMO_BRUSHES, DEMO_BRUSH_NIBS, DEMO_BRUSH_NIB_COLORS,
  DEMO_BRUSH_TRAY_INK_TIPS, DEMO_BRUSH_TRAY_OUTLINE_WIDTH,
  DEMO_CHROME_ICONS, DEMO_DESKTOP_TOOL_ICONS, DEMO_GEOMETRY_ICONS,
  DEMO_SELECTION_ICON_PATHS, DEMO_SHAPES, DEMO_INK_PALETTE,
  DEMO_LANDSCAPE_QUICK_COLORS, DEMO_LANDSCAPE_BRUSH_WIDTHS, DEMO_LANDSCAPE_THEME,
} from '../../demos/shared/demo-controls.mjs';

const keys = new Set([
  ...Object.keys(DEMO_CHROME_ICONS), ...Object.keys(DEMO_DESKTOP_TOOL_ICONS),
  ...Object.keys(DEMO_GEOMETRY_ICONS), ...Object.keys(DEMO_SELECTION_ICON_PATHS),
  ...Object.keys(DEMO_BRUSH_NIBS), 'chevronUp',
]);
const icons = Object.fromEntries([...keys].map(key => {
  const svg = demoIconSvg(key, 24, {color: '#000'});
  const paths = [...svg.matchAll(/<path[^>]*\sd="([^"]+)"/g)].map(match => match[1]);
  const [, width, height] = svg.match(/viewBox="0 0 (\d+) (\d+)"/);
  return [key, {
    outline: paths.at(-1), tip: DEMO_BRUSH_TRAY_INK_TIPS[key] ?? (paths.length > 1 ? paths[0] : null),
    width: Number(width), height: Number(height),
    weight: DEMO_BRUSH_NIBS[key] ? DEMO_BRUSH_TRAY_OUTLINE_WIDTH : Number(svg.match(/stroke-width="([^"]+)"/)[1]),
    accent: DEMO_BRUSH_NIB_COLORS[key] ?? null,
  }];
}));

const creationStyles = {};
let defaults = {};
const creation = createDemoCreationAppearance({
  readDefaults: () => ({values: defaults}),
  setDefaults: patch => { defaults = patch; },
});
for (const shape of ['rectangle', 'line', 'sticky']) {
  await creation.select(shape);
  creationStyles[shape] = defaults;
}

await writeFile(process.argv[2], JSON.stringify({
  icons, brushes: DEMO_BRUSHES, shapes: DEMO_SHAPES, ink: DEMO_INK_PALETTE,
  fills: DEMO_LANDSCAPE_QUICK_COLORS, widths: DEMO_LANDSCAPE_BRUSH_WIDTHS, themes: DEMO_LANDSCAPE_THEME, creationStyles,
}));

/**
 * Shared product-demo control vocabulary.
 *
 * Runtime state and command execution remain owned by the SDK Controller.
 */
export const DEMO_BRUSHES = Object.freeze([
  Object.freeze({id: 'round', label: 'Pen', profileId: 'round-handdrawn', revision: 7}),
  Object.freeze({id: 'marker', label: 'Marker', profileId: 'highlighter-compact-v1', revision: 1}),
  Object.freeze({id: 'fountain', label: '钢笔', profileId: 'fountain-pen-v1', revision: 10}),
  Object.freeze({id: 'pencil', label: '铅笔', profileId: 'pencil-compact-v1', revision: 4}),
  Object.freeze({id: 'chalk', label: '粉笔', profileId: 'chalk-compact-v1', revision: 6}),
  Object.freeze({id: 'crayon', label: '蜡笔', profileId: 'crayon-wax-v1', revision: 8}),
  Object.freeze({id: 'watercolor', label: '水彩笔', profileId: 'watercolor-lite-v1', revision: 4}),
  Object.freeze({id: 'laser', label: '激光笔', profileId: 'laser-transient', revision: 3}),
]);

export const DEMO_DRAWING_TOOLS = Object.freeze([
  Object.freeze({id: 'ink', label: '画笔', runtimeTool: 'ink', toolCode: 0}),
  Object.freeze({id: 'text', label: '文字', runtimeTool: 'text', toolCode: 4}),
  Object.freeze({id: 'objectEraser', label: '对象橡皮擦', runtimeTool: 'objectEraser', toolCode: 2}),
  Object.freeze({id: 'partialEraser', label: '局部橡皮擦', runtimeTool: 'partialEraser', toolCode: 2}),
  Object.freeze({id: 'select', label: '点选', runtimeTool: 'select', toolCode: 1}),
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
  Object.freeze({id: 'rectangle', label: '矩形', shapeCode: 0}),
  Object.freeze({id: 'ellipse', label: '椭圆', shapeCode: 1}),
  Object.freeze({id: 'triangle', label: '三角形', shapeCode: 2}),
  Object.freeze({id: 'line', label: '直线', shapeCode: 3}),
  Object.freeze({id: 'arrow', label: '连线', shapeCode: 4}),
  Object.freeze({id: 'sticky', label: '便签', shapeCode: 5}),
  Object.freeze({id: 'diamond', label: '菱形', shapeCode: 8}),
  Object.freeze({id: 'parallelogram', label: '平行四边形', shapeCode: 9}),
]);
export const DEMO_GEOMETRY_TOOLS = Object.freeze(
  ['rectangle','ellipse','triangle','diamond','parallelogram','line','arrow'].map(id => DEMO_SHAPES.find(shape => shape.id === id)));

export const DEMO_POINT_HINT = '点击对象选中，从空白处拖动可框选多个对象。';
// Keep the SDK's mode vocabulary available to consumers. The Demo exposes only point.
export const DEMO_SELECTION_MODES = Object.freeze([
  Object.freeze({id: 'point', label: '点选', icon: 'select'}),
  Object.freeze({id: 'rectangle', label: '框选', icon: 'selectBox'}),
  Object.freeze({id: 'lasso', label: '套索', icon: 'lasso'}),
]);

export const DEMO_ERASER_SIZES = Object.freeze([24, 40, 56, 72, 80]);
export function demoEraserSize(state) {
  return DEMO_ERASER_SIZES.includes(state?.eraserDiameter) ? state.eraserDiameter : DEMO_ERASER_SIZES[0];
}

// Selecting the tool also exits shape creation, selection and text modes.
export async function selectDemoEraser(sdk, tool) {
  const state = await sdk.readState();
  const mode = tool === 'partialEraser' ? 2 : 1;
  if (state.creationMode || state.tool !== 2) await sdk.selectTool(tool);
  await sdk.setEraser({mode, diameter:demoEraserSize(state)});
}

export function demoClearKey(state) {
  return state && state.canUndo && state.inkStrokeCount === 0
    ? [state.documentId, state.target.runtimeEpoch, state.generation].join('/') : undefined;
}

// The inline Undo belongs only to this clear. Never undo another edit or clear
// newly arrived ink in response to an old Undo button.
export async function demoClearInk(sdk, undoKey) {
  const state = await sdk.readState();
  if (state.activeContacts || state.pending?.intents.length) return;
  if (undoKey) {
    if (demoClearKey(state) === undoKey) await sdk.undo();
    return;
  }
  if (!state.inkStrokeCount) return;
  await sdk.clearInk();
  const next = await sdk.readState();
  if (next.documentId === state.documentId && next.target.runtimeEpoch === state.target.runtimeEpoch &&
      BigInt(next.generation) === BigInt(state.generation) + 1n) return demoClearKey(next);
}

export const DEMO_ERASER_MODES = Object.freeze([
  Object.freeze({id: 'objectEraser', label: '整个对象'}),
  Object.freeze({id: 'partialEraser', label: '局部擦除'}),
]);

export const DEMO_PAPER_BACKGROUNDS = Object.freeze({
  parchment: Object.freeze({color: '#f3dfb5', patternColor: '#88552b', opacity: 0.52}),
  notebook: Object.freeze({color: '#fffefd', patternColor: '#779ec7', opacity: 0.48}),
});
export const DEMO_PAPER_PREVIEW_PATH = 'M5 33C37 11 57 10 51 21S22 48 38 30S78 3 72 16S44 49 73 31Q91 20 105 24';

const choices = entries => Object.freeze(entries.map(([id, label]) => Object.freeze({id, label})));
export const DEMO_PAPER_COLORS = choices([
  ['#ffffff','白色'], ['#f3dfb5','浅黄'], ['#dceee0','浅绿'],
  ['#503729','深棕'], ['#13274d','深蓝'], ['#000000','黑色'],
]);
const toolLabels = Object.fromEntries(DEMO_DRAWING_TOOLS.map(({id, label}) => [id, label]));
export const DEMO_DOCK_ITEMS = choices([
  ['hand', toolLabels.hand], ['select', toolLabels.select], ['ink', toolLabels.ink],
  ['eraser', '橡皮擦'], ['shape', '图形'], ['text', toolLabels.text], ['insert', '插入'],
  ['board', '画板'], ['properties', '参数'],
]);
export const DEMO_PRIMARY_TOOLS = Object.freeze([
  ['hand',toolLabels.hand], ['select',toolLabels.select], ['ink',toolLabels.ink],
  ['eraser','橡皮擦',true], ['text',toolLabels.text], ['sticky','便签'], ['shape','图形',true],
  ['table','表格'], ['section','分区'], ['insert','插入',true],
].map(([id,label,submenu = false]) => Object.freeze({id,label,submenu})));
export const DEMO_SAMPLE_VIDEO_ID = 'M7lc1UVf-VE';
export const DEMO_LANDSCAPE_TOOLS = Object.freeze([
  ...DEMO_PRIMARY_TOOLS.filter(({id}) => id !== 'eraser').map(item =>
    item.id === 'insert' ? Object.freeze({...item, submenu:false}) : item),
  Object.freeze({id:'comment', label:'评论', submenu:false}),
]);
export const DEMO_SETTINGS_TABS = choices([['preferences','偏好'], ['appearance','外观'], ['about','关于']]);

// Read the original narrow Web preferences as well as the current layout-independent format.
export function demoEditorPreferences(saved, defaultPill = false) {
  return {
    pill: typeof saved?.pill === 'boolean' ? saved.pill : saved?.chrome === 'short' ? false : saved?.chrome === 'pill' || defaultPill,
    palette: saved?.palette === 'mist' || saved?.palette === 'morandi' ? 'mist' : 'clear',
    preset: ['warm','blackWhite'].includes(saved?.preset) ? saved.preset : 'standard',
  };
}
export function demoFirstPen(preset) {
  return preset === 'standard' ? {id:'round',size:4} : {id:'pencil',size:2};
}
export function demoBuildRows(info) {
  return [['SDK 版本', info?.sdkSemver || info?.sdkVersion || '—'], ['Build 号', String(info?.buildNumber ?? '—')]];
}

export const DEMO_DEBUG_TABS = choices([
  ['parameters', '参数'], ['diagnostics', '诊断'], ['drawing', '绘图风格'],
]);
export const DEMO_INK_PREVIEW_MODES = choices([
  ['canonical', '跟随正式笔迹'], ['fixed', '指定颜色'],
]);
export const DEMO_INK_PREVIEW_TINT = Object.freeze([1, 0.62, 0.04, 0.55]);
export const DEMO_BOARD_CHROME = Object.freeze({
  create: '新建画板', settings: '设置', switchBoard: '切换画板',
  menu: '菜单', title: '无名称', rename: '重命名画板', share: '分享',
  parameters: '参数', navigator: '分页', map: '地图', page: '第 1 页',
  brushSettings: '颜色与线宽', eraserSettings: '擦除方式',
});

export const DEMO_CACHE_PROFILE_LABELS = Object.freeze({
  default: '平台默认', low: '低', medium: '中', high: '高', higher: '更高',
  extreme: '极高', maximum: '最高', ultra: '超高', unlimited: '不设上限',
});
export function describeDemoCacheLimits({optionalBytes, sharedBytes, entryBytes}) {
  const display = bytes => bytes === null ? '不限' : `${bytes / (1024 * 1024)} MiB`;
  return `缓存 ${display(optionalBytes)} · 共享上限 ${display(sharedBytes)} · 单项 ${display(entryBytes)}`;
}
export function describeDemoCacheUsage({canonicalBytes, previewBytes}) {
  const display = bytes => (Number(bytes) / (1024 * 1024)).toFixed(1);
  return `SDK 渲染占用 · 画板 ${display(canonicalBytes)} MiB · 预览 ${display(previewBytes)} MiB`;
}

// The Demo uses the same control vocabulary in both themes.
export const DEMO_CHROME_THEME = Object.freeze({
  light: Object.freeze({
    workspace:'#F9FAFC', surface:'#FFFFFF', edge:'#E0E2EB', rule:'#E8E9F1', control:'#F5F5F9',
    ink:'#232433', icon:'#353646', muted:'#676A7D', disabled:'#A6A9B8', active:'#6750E4', inverse:'#FFFFFF',
    tint:'#EFEAFF', tintEdge:'#DCD0FA', tintInk:'#573EC0', selection:'#6C51EA', shade:'#1C234015',
    danger:'#B23650', dangerBg:'#FCECF1',
  }),
  dark: Object.freeze({
    workspace:'#17181E', surface:'#24252E', edge:'#3A3C49', rule:'#3D3F4C', control:'#2F303B',
    ink:'#F4F3F9', icon:'#E2E2EE', muted:'#A8AABF', disabled:'#6B6E80', active:'#6A50EA', inverse:'#FFFFFF',
    tint:'#3A3057', tintEdge:'#59487F', tintInk:'#D0C1FF', selection:'#AA95FF', shade:'#08090F52',
    danger:'#FFA5B0', dangerBg:'#422936',
  }),
});
// The inspector has its own opaque surfaces even when the toolbar uses glass.
export const DEMO_DEBUG_THEME = Object.freeze({
  light: Object.freeze({...DEMO_CHROME_THEME.light, surface:'#ffffff', ink:'#202126', icon:'#30323a',
    edge:'#e3e6ef', rule:'#e6e9f0', muted:'#535c70', control:'#f0f2f7',
    active:'#202126', inverse:'#ffffff', tint:'#e6eaff', tintInk:'#4653bd', selection:'#5e6ad2'}),
  dark: Object.freeze({...DEMO_CHROME_THEME.dark, surface:'#18191d', ink:'#f2f3f6', icon:'#ecedf0',
    edge:'#30323c', rule:'#292b32', muted:'#b3bacb', control:'#252831',
    active:'#f2f3f6', inverse:'#18191d', tint:'#323858', tintInk:'#c0c7ff', selection:'#6975e1'}),
});
export function demoCacheMetrics({optionalBytes, sharedBytes, entryBytes}) {
  return [optionalBytes, sharedBytes, entryBytes].map((bytes,i) => ({
    label:['可选缓存','共享上限','单项上限'][i], value:bytes === null ? '不限' : String(bytes / 1048576),
  }));
}
export function demoUsageMetrics({canonicalBytes, previewBytes}) {
  return [canonicalBytes,previewBytes].map((bytes,i) => ({
    label:i ? '预览' : '画板', value:(Number(bytes) / 1048576).toFixed(1),
  }));
}

export const DEMO_LANDSCAPE_THEME = Object.freeze({
  light: Object.freeze({...DEMO_CHROME_THEME.light,
    surface:'#FFFFFF', edge:'#D4D7DF', rule:'#E2E4EA', control:'#F0F1F5',
    ink:'#202124', icon:'#4B5260', muted:'#687080', disabled:'#8E95A2',
    selection:'#3B82F6', shade:'#20212414',
  }),
  dark: Object.freeze({...DEMO_CHROME_THEME.dark,
    workspace:'#14161B', surface:'#18191D', edge:'#32353D', rule:'#26282E', control:'#22242A',
    ink:'#F7F8F8', icon:'#C7CAD0', muted:'#9CA3AF', disabled:'#666B77',
    active:'#8173DB', tint:'#2D2A43', tintEdge:'#484165', tintInk:'#D9D0FF', selection:'#B5A2FF',
    shade:'#00000060',
  }),
});
// Measured from the live desktop editor in canvas.pen (OGVce).
export const DEMO_DESKTOP_TOOL_ICONS = Object.freeze({
  home: 'M15 21v-8a1 1 0 0 0-1-1h-4a1 1 0 0 0-1 1v8 M3 10a2 2 0 0 1 .709-1.528l7-5.999a2 2 0 0 1 2.582 0l7 5.999A2 2 0 0 1 21 10v9a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z',
  parameters: 'M21 4h-7 M10 4H3 M21 12h-9 M8 12H3 M21 20h-5 M12 20H3 M14 2v4 M8 10v4 M16 18v4',
  share: 'm8.59 13.51 6.83 3.98 M15.41 6.51 8.59 10.49 M21 5a3 3 0 1 1-6 0 3 3 0 1 1 6 0 M9 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0 M21 19a3 3 0 1 1-6 0 3 3 0 1 1 6 0',
  // Current appearance, material and preferences in 03-editor / m5I3dp.
  moon: 'M20.985 12.486a9 9 0 1 1-9.473-9.472c.405-.022.617.46.402.803a6 6 0 0 0 8.268 8.268c.344-.215.825-.004.803.401',
  layers: 'm16.02 12 5.48 3.13a1 1 0 0 1 0 1.74L13 21.74a2 2 0 0 1-2 0l-8.5-4.87a1 1 0 0 1 0-1.74L7.98 12 M13 13.74a2 2 0 0 1-2 0L2.5 8.87a1 1 0 0 1 0-1.74L11 2.26a2 2 0 0 1 2 0l8.5 4.87a1 1 0 0 1 0 1.74Z',
  settings: 'M9.5 3h5l.8 2.4 2.4 1.4 2.5-.5 2 3.5-1.8 2v2.6l1.5 1.9-2.3 3.5-2.3-.6-2.3 1.1-.9 2.2H9.5l-.8-2.3-2.5-1.2-2.4.6-2.2-3.5 1.7-2v-2.6l-1.6-1.9 2.1-3.5 2.6.5 2.3-1.4z M15.5 12a3.5 3.5 0 1 1-7 0 3.5 3.5 0 1 1 7 0Z',
  sun: 'M12 2v2 M12 20v2 M4.93 4.93l1.41 1.41 M17.66 17.66l1.41 1.41 M2 12h2 M20 12h2 m-15.66 5.66-1.41 1.41 M19.07 4.93l-1.41 1.41 M16 12a4 4 0 1 1-8 0 4 4 0 1 1 8 0',
  map: 'M14.106 5.553a2 2 0 0 0 1.788 0l3.659-1.83A1 1 0 0 1 21 4.619v12.764a1 1 0 0 1-.553.894l-4.553 2.277a2 2 0 0 1-1.788 0l-4.212-2.106a2 2 0 0 0-1.788 0l-3.659 1.83A1 1 0 0 1 3 19.381V6.618a1 1 0 0 1 .553-.894l4.553-2.277a2 2 0 0 1 1.788 0z M15 5.764v15 M9 3.236v15',
  fit: 'M3 7V5a2 2 0 0 1 2-2h2 M17 3h2a2 2 0 0 1 2 2v2 M21 17v2a2 2 0 0 1-2 2h-2 M7 21H5a2 2 0 0 1-2-2v-2',
  undo: 'M9 14 4 9l5-5 M4 9h10.5a5.5 5.5 0 0 1 0 11H11',
  redo: 'm15 14 5-5-5-5 M20 9H9.5a5.5 5.5 0 0 0 0 11H13',
  pages: 'M15 3v18 M5 3h14a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2z',
  page: 'M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z M14 2v4a2 2 0 0 0 2 2h4 M10 9H8 M16 13H8 M16 17H8',
  shape: 'M12 2.2 16.8 10H7.2ZM3 13.5h7.5V21H3ZM21.5 17.25a4 4 0 1 1-8 0 4 4 0 1 1 8 0Z',
  hand: 'M18 11V6a2 2 0 0 0-4 0M14 10V4a2 2 0 0 0-4 0v2M10 10.5V6a2 2 0 0 0-4 0v8M18 8a2 2 0 1 1 4 0v6a8 8 0 0 1-8 8h-2c-2.8 0-4.5-.86-5.99-2.34l-3.6-3.6a2 2 0 0 1 2.83-2.82L7 15',
  select: 'M4.037 4.688a.495.495 0 0 1 .651-.651l16 6.5a.5.5 0 0 1-.063.947l-6.124 1.58a2 2 0 0 0-1.438 1.435l-1.579 6.126a.5.5 0 0 1-.947.063z',
  selectBox: 'M5 3a2 2 0 0 0-2 2 M19 3a2 2 0 0 1 2 2 M21 19a2 2 0 0 1-2 2 M5 21a2 2 0 0 1-2-2 M9 3h1 M9 21h1 M14 3h1 M14 21h1 M3 9v1 M21 9v1 M3 14v1 M21 14v1',
  lasso: 'M7 22a5 5 0 0 1-2-4 M3.3 14A6.8 6.8 0 0 1 2 10c0-4.4 4.5-8 10-8s10 3.6 10 8-4.5 8-10 8a12 12 0 0 1-5-1 M5 18a2 2 0 1 0 0-4 2 2 0 0 0 0 4z',
  text: 'M4 7V4h16v3 M9 20h6 M12 4v16',
  sticky: 'M16 3H5a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2V8ZM15 3v4a2 2 0 0 0 2 2h4',
  table: 'M4 4.5h16a2 2 0 0 1 2 2v11a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2v-11a2 2 0 0 1 2-2ZM2 12h20M8.67 4.5v15M15.33 4.5v15',
  section: 'M6 2v20M18 2v20M2 6h20M2 18h20',
  insertFile: 'M12 15V3m-5 5 5-5 5 5M3 14v4a2.5 2.5 0 0 0 2.5 2.5h13A2.5 2.5 0 0 0 21 18v-4',
  circledPlus: 'M12 3a9 9 0 1 0 0 18 9 9 0 1 0 0-18zM7.5 12h9M12 7.5v9',
  more: 'M4 12h.4m7.4 0h.4m7.4 0h.4',
});
export const DEMO_GEOMETRY_ICONS = Object.freeze({
  rectangle: 'M1.7 3.7Q1.7 1.7 3.7 1.7L22.3 1.7Q24.3 1.7 24.3 3.7L24.3 16.3Q24.3 18.3 22.3 18.3L3.7 18.3Q1.7 18.3 1.7 16.3Z',
  ellipse: 'M24.3 10A11.3 8.3 0 1 1 1.7 10A11.3 8.3 0 1 1 24.3 10Z',
  triangle: 'M13 1.7L24.3 18.3L1.7 18.3Z',
  diamond: 'M13 1.7L24.3 10L13 18.3L1.7 10Z',
  parallelogram: 'M6.38 1.7L24.3 1.7L19.62 18.3L1.7 18.3Z',
  line: 'M2 17 24 3',
  arrow: 'M2 17h11V4h11m-4-3 4 3-4 3',
});
// canvas.pen / 笔尖托盘 · 八笔一橡皮. Separate the ink face from the outline.
export const DEMO_BRUSH_NIBS = Object.freeze({
  round:['M10.35 7l0-2.65c0-1.2 0.65-2 1.65-2 1 0 1.65 0.8 1.65 2l0 2.65z',
    'M12 2.35c1 0 1.65 0.8 1.65 2l0 2.6 2 2.95 2.45 9.7q0.2 0.95-0.75 0.95l-10.7 0q-0.95 0-0.75-0.95l2.45-9.7 2-2.95 0-2.6c0-1.2 0.65-2 1.65-2z m-3.45 8.2l6.9 0'],
  marker:['M6.35 8.5l10.4-5.25q0.9-0.45 0.9 0.6l0 2.45-11.3 5.65z',
    'M6.35 8.5l10.4-5.25q0.9-0.45 0.9 0.6l0 8 1.35 2.15 0 6.5-14 0 0-6.5 1.35-2.15z m-0.6 4.7l12.5 0'],
  fountain:['M12 9.2c2.7 0 2.7 4.05 0 4.05-2.7 0-2.7-4.05 0-4.05z',
    'M12 2.25l7.05 7.85q0.8 0.95 0.35 2.25l-3.05 8.15-8.7 0-3.05-8.15q-0.45-1.3 0.35-2.25z m0 0.9l0 6.05m0 0c2.7 0 2.7 4.05 0 4.05-2.7 0-2.7-4.05 0-4.05z'],
  pencil:['M12 2.2l1.85 3.9q-1.85 0.85-3.7 0z',
    'M12 2.2l7.1 13.05 0 5.35-14.2 0 0-5.35z m-7.05 13.05l3.95-1.45 3.25 2.2 3.3-2.2 3.6 1.45m-6.9 0.75l0 4.3m-1.95-14.45q1.8 1 3.6 0'],
  chalk:['M5.6 7.4c0.25-2.8 4.3-3.8 8.1-3.35l1.55 1.5 1.5-0.45c1.35 0.6 2.35 1.75 2.1 3.05-1.1 4.55-13.4 2.8-13.25-0.75z',
    'M5.6 7.4c0.25-2.8 4.3-3.8 8.1-3.35l1.55 1.5 1.5-0.45c1.35 0.6 2.35 1.75 2.1 3.05l-1.3 10.15c-0.35 3.35-13.3 2.6-12.85-0.75z m0 0c-0.15 3.55 12.15 5.3 13.25 0.75'],
  crayon:['M7.15 12.5l2.5-7.55q0.35-1.3 1.55-1.3l1.6 0q1.2 0 1.55 1.3l2.5 7.55q-4.85 1.85-9.7 0z',
    'M6.2 20.5l0-6.3q0.05-0.95 0.95-1.7l2.5-7.55q0.35-1.3 1.55-1.3l1.6 0q1.2 0 1.55 1.3l2.5 7.55q0.9 0.75 0.95 1.7l0 6.3z m0.95-8q4.85 1.85 9.7 0m-10.45 6l11.15-3.25'],
  watercolor:['M15.25 2.2c3.25 3.65 4.05 9.5 1.3 12.8l-0.75 1.2q-2.05 0.7-3.85 0.6c3.75-4.6 5.6-9.2 3.3-14.6z',
    'M7.45 16.2c-2.85-2.3-2.6-6.1-0.15-8.2 2.5-2.05 6.15-2.05 7.95-5.8 3.3 3.65 4.05 9.5 1.3 12.8l-0.75 1.2-0.4 4.35-7.25 0z m0 0q4.2 1.1 8.35 0'],
  laser:['M12 4.75c2.6 0 2.6 3.9 0 3.9-2.6 0-2.6-3.9 0-3.9z',
    'M7.7 20.6l0-3.65q0-1.4 1.4-1.4l5.8 0q1.4 0 1.4 1.4l0 3.65z m4.3-5.2l0-3.8m0-6.85c2.6 0 2.6 3.9 0 3.9-2.6 0-2.6-3.9 0-3.9z m0-2.95l0 0.7m-5.75 1.6l1.05 0.6m10.45-0.6l-1.05 0.6'],
  eraser:[null,'M5.55 20.45l0-12.4 4.1-4.6 6.85 0q1.95 0 1.95 2l0 15z m0-7.4l12.9 0'],
});
export const DEMO_BRUSH_TRAY_OUTLINE_WIDTH = 1.25;
export const DEMO_BRUSH_TRAY_INK_TIPS = Object.freeze({
  marker: 'M9.2 7.75 16.65 4v1.5l-7.45 3.75z',
  chalk: 'M8.6 6.15c1.65-1.02 3.6-1.25 5.35-.82l.9.88c-2.08-.48-4.06-.2-5.64.76z',
  crayon: 'M10.75 4.35h2.5l.95 2.8H9.8z',
  watercolor: 'M15 4.3q1.65 1.78 1.65 4.55l-1.55-.55q.15-1.9-.8-2.68z',
});
// Each point is measured on the 24-unit tray path, before rotation. The
// marker and eraser use their working edges, and the laser uses its dot.
const nibContacts = Object.freeze({
  round:[12,2.35], marker:[12,5.65], fountain:[12,2.25], pencil:[12,2.2],
  chalk:[11.6,4], crayon:[12,3.65], watercolor:[15.25,2.2], laser:[12,6.7], eraser:[13,3.45],
});

export function demoBrushCursor(id, accent, mode = 'light') {
  if (!Object.hasOwn(nibContacts,id)) return undefined;
  const [tip,outline] = DEMO_BRUSH_NIBS[id];
  const [x,y] = nibContacts[id];
  const scale = 1.26;
  const diagonal = scale * Math.SQRT1_2;
  const hotX = Math.round(16 + (y-x)*diagonal);
  const hotY = Math.round(16 + (24-x-y)*diagonal);
  const ink = /^#[\da-f]{6}$/i.test(accent) ? accent : DEMO_BRUSH_NIB_COLORS[id];
  const dark = mode === 'dark';
  const edge = dark ? '#ffffff' : '#161922', body = dark ? '#161922' : '#ffffff';
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">` +
    `<g transform="translate(16 16) rotate(-135) scale(${scale}) translate(-12 -12)" stroke-linejoin="round" stroke-linecap="round">` +
    `<path d="${outline}" fill="${body}" stroke="${body}" stroke-width="2.65"/>` +
    (tip ? `<path d="${tip}" fill="${ink}"/>` : '') +
    `<path d="${outline}" fill="none" stroke="${edge}" stroke-width="1.25"/></g></svg>`;
  return {hotX, hotY, svg, css:`url("data:image/svg+xml,${encodeURIComponent(svg)}") ${hotX} ${hotY}, ${tip ? 'crosshair' : 'default'}`};
}

// The pointer stays under the SDK's resize / rotate cursors at selection handles.
const pointerShapes = {
  select: [4,5,DEMO_DESKTOP_TOOL_ICONS.select, 'default'],
  hand: [12,12,DEMO_DESKTOP_TOOL_ICONS.hand, 'grab'],
  grabbing: [12,12,'M6 13V8a2 2 0 0 1 4 0v2V6a2 2 0 0 1 4 0v4-3a2 2 0 0 1 4 0v4-2a2 2 0 0 1 4 0v5a8 8 0 0 1-8 8h-2c-3 0-4.5-1-6-3l-3-4a2 2 0 0 1 3-2Z','grabbing'],
  place: [12,12,'M3 12H21M12 3V21','crosshair'],
};
export function demoToolCursor(id, mode='light') {
  const [hotX,hotY,path,fallback]=pointerShapes[id];
  const edge=mode==='dark'?'#ffffff':'#161922', body=mode==='dark'?'#161922':'#ffffff';
  const svg='<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><g stroke-linejoin="round" stroke-linecap="round">'+
    '<path d="'+path+'" fill="'+(id==='place'?'none':body)+'" stroke="'+body+'" stroke-width="3.6"/>'+
    '<path d="'+path+'" fill="none" stroke="'+edge+'" stroke-width="1.65"/></g></svg>';
  return {hotX,hotY,svg,css:'url("data:image/svg+xml,'+encodeURIComponent(svg)+'") '+hotX+' '+hotY+', '+fallback};
}

// English action names and shortcuts are shared by the two selection menus.
export const DEMO_OBJECT_MENU = Object.freeze({
  copy: ['Copy','Ctrl + C'], duplicate: ['Duplicate','Ctrl + D'], cut: ['Cut','Ctrl + X'],
  front: ['Bring to front',']'], back: ['Send to back','['], lock: ['Lock',''], unlock: ['Unlock',''],
  section: ['Wrap in section',''], enter: ['Enter group',''], delete: ['Delete','Backspace'],
  paste: ['Paste','Ctrl + V'], edit: ['Edit text',''],
});
// Paths used by the selection components in canvas.pen.
export const DEMO_SELECTION_ICON_PATHS = Object.freeze({
  chevron:'m6 9 6 6 6-6',
  copy:'M8 8h13v13H8zM4 16H3V3h13v1',
  paste:'M8 5H5v16h14V5h-3M9 3h6v4H9z',
  duplicate:'M7 7h14v14H7zM3 16V3h13M10 14h8m-4-4v8',
  cut:'M5 8a3 3 0 1 0 0-6 3 3 0 0 0 0 6zm0 14a3 3 0 1 0 0-6 3 3 0 0 0 0 6zM7 7l13 13M7 17 20 4',
  front:'M3 9h11v11H3zM8 3h13v11M17 8l2-3 3 2',
  back:'M8 3h13v13H8zM3 9v12h13M2 17l2 4 3-2',
  lock:'M5 10h14v11H5zM8 10V7a4 4 0 0 1 8 0v3',
  unlock:'M5 10h14v11H5zM9 10V7a4 4 0 0 1 8 0',
  delete:'M3 6h18M8 6V3h8v3M6 6l1 15h10l1-15M10 10v7m4-7v7',
  group:'M3 8V3h5m8 0h5v5m0 8v5h-5m-8 0H3v-5M7 7h4v4H7zm6 6h4v4h-4z',
  ungroup:'M3 3h7v7H3zm11 11h7v7h-7zM10 14l-3 3m7-7 3-3',
  enter:'M4 4h16v16H4zM8 12h8m-3-3 3 3-3 3',
  leave:'M20 4H4v16h16M11 12h11m-4-4 4 4-4 4',
  textColor:'M6.6 16.8 12 2.8l5.4 14M8.4 12.2h7.2',
  textFormat:'M2.1 19 7.5 5l5.4 14M3.9 14.4h7.2M21.6 10.6v8.4m0-4.1c0-2.5-1.5-4.1-3.5-4.1s-3.6 1.7-3.6 4.1 1.5 4.1 3.6 4.1 3.5-1.6 3.5-4.1Z',
  alignment:'M2.1 19 7.5 5l5.4 14M3.9 14.4h7.2M12.5 5h9.4M14 9.67h7.9M15.5 14.33h6.4M17 19h4.9',
  alignTop:'M3.5 3.5h17M12 20V7m-4.4 4.5L12 7l4.4 4.5',
  alignMiddle:'M3.5 12h17M12 2.2V9M8.8 5.8 12 9l3.2-3.2M12 21.8V15m-3.2 3.2L12 15l3.2 3.2',
  alignBottom:'M3.5 20.5h17M12 4v13m-4.4-4.5L12 17l4.4-4.5',
  fontStandard:'M4 19 9.5 5 15 19M6 14h7M17 10h4m-2-2v10',
  fontHanddrawn:'M3 18c3-3 5-11 8-13 1-1 2-.6 2 1 0 3-1.5 9 .2 12 .9 1.7 2.1 1.6 3 .2M5 14q5-2.4 10-2.2M16.5 15l3.1-4.5q1.9-.4.9 2.8L19 17q-.5 1.8 2.2.5',
  appearance:'M3 6h7m4 0h7M3 12h2m4 0h12M3 18h12m4 0h2M10 3v6M6 9v6M16 15v6',
  roughnessRegular:'M3.05 7.7h17.9a.75.75 0 0 1 .75.75v6.7a.75.75 0 0 1-.75.75H3.05a.75.75 0 0 1-.75-.75v-6.7a.75.75 0 0 1 .75-.75z M6.3 8v3.7m3.7-3.7v2.2m3.7-2.2v3.7m3.7-3.7v2.2',
  roughnessLight:'M9.7 14.9l1-3.7L18.2 3.7q.8-.8 1.6 0l1.5 1.5q.8.8 0 1.6l-7.5 7.5-4.1.6Z M16.7 5.3l3.1 3.1 M3.2 19.1c2.4-3.2 5.6-3.6 8-1.1s5.5 2.6 8.9-.5',
  roughnessStrong:'M2.4 10.5c3.9-3.4 13.8-8 15.8-6.4 1.7 1.5-15.1 10-14.3 12 .7 1.8 15.4-7.2 16.5-6 1.4 1.8-11.9 9.3-10 10.1 1 .7 7.6-2.3 10.5-4.1',
  cornerSharp:'M5 20V5H20',
  cornerSmall:'M5 20V10a5 5 0 0 1 5-5H20',
  cornerLarge:'M5 20v-2A13 13 0 0 1 18 5h2',
  actions:'M12 5v.3M12 12v.3M12 19v.3',
  video:'M4 6h10a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2z M16 10l5-3v10l-5-3',
  comment:'M21 15a2 2 0 0 1-2 2H8l-5 4V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2z',
  heading1:'M4 6v12M4 12h8M12 6v12m4.5-6L20 10v8',
  heading2:'M4 6v12M4 12h8M12 6v12m4-6a2 2 0 0 1 4 0c0 3-4 3-4 6h4',
  heading3:'M4 6v12M4 12h8M12 6v12M16 10h2.2a2 2 0 0 1 0 4h-1.4m1.4 0a2 2 0 0 1 0 4H16',
  body:'M5.6 5.5h12.8M12 5.5v13.6',
  left:'M4 5h16M4 10h9M4 15h15M4 20h10',
  center:'M4 5h16M8 10h8M5 15h14M8 20h8',
  right:'M4 5h16M11 10h9M5 15h15M10 20h10',
  bold:'M6 12h8a4 4 0 0 1 0 8H6zM6 4h7a4 4 0 0 1 0 8H6z',
  italic:'M10 4h9M5 20h9M15 4 9 20',
  underline:'M6 3v7a6 6 0 0 0 12 0V3M4 21h16',
  strikethrough:'M17 6c-1-4-10-4-10 1 0 2 2 3 5 4m2 2c6 2 3 10-6 6M2 12h20',
  bulleted:'M8 6h13M8 12h13M8 18h13M3 6h.1M3 12h.1M3 18h.1',
  crop:'M6 3v15h15M3 6h15v15',
  replace:'M4 4h16v16H4zM5 16l5-6 4 5 2-2 3 4M14 7h2',
  download:'M12 3v12m-5-5 5 5 5-5M3 16v5h18v-5',
  done:'m4 12 5 5L20 6',
  cancel:'M6 6l12 12M18 6 6 18',
  addRow:'M4 4h16v16H4zm0 5h16M4 15h16',
  addColumn:'M4 4h16v16H4zm5 0v16m6-16v16',
  edit:'M3 5h6m6 0h6M3 19h6m6 0h6M12 4v16m-3 0h6M9 4h6',
});
export const DEMO_BRUSH_GLYPHS = Object.freeze({
  round: Object.freeze({color:'#0A3EDB', width:9}),
  marker: Object.freeze({color:'#E7CB34', width:14}),
  fountain: Object.freeze({color:'#000000', width:8}),
  pencil: Object.freeze({color:'#555C68', width:6}),
  chalk: Object.freeze({color:'#2F9E44', width:13}),
  crayon: Object.freeze({color:'#E03131', width:11}),
  watercolor: Object.freeze({color:'#419ED4', width:9}),
  laser: Object.freeze({color:'#D85E76', width:7}),
});

export const DEMO_BRUSH_NIB_COLORS = Object.freeze({
  ...Object.fromEntries(Object.entries(DEMO_BRUSH_GLYPHS).map(([id, {color}]) => [id, color])),
  marker:'#ffeb3b', pencil:'#101a31', watercolor:'#73b9ef', laser:'#ff1b0c',
});
const undoIcon = [
  [[9, 5], [4, 10], [9, 15]],
  [[4, 10], [15, 10], [17.5, 10.6], [19.3, 12.4], [20, 15],
    [19.3, 17.6], [17.5, 19.4], [15, 20], [12, 20]],
];
const ring = (x,y,radius) => Array.from({length:13}, (_,i) => {
  const angle = i * Math.PI / 6;
  return [x + Math.cos(angle) * radius, y + Math.sin(angle) * radius];
});
export const DEMO_CHROME_ICONS = Object.freeze({
  home: [[[3,11],[12,3],[21,11]], [[5,10],[5,21],[10,21],[10,15],[14,15],[14,21],[19,21],[19,10]]],
  close: [[[6,6],[18,18]], [[18,6],[6,18]]],
  unlock: [[[5,11],[19,11],[19,21],[5,21],[5,11]], [[8,11],[8,7],[9,4],[12,3],[15,4],[16,7]], [[12,15],[12,17]]],
  menu: [[[4, 6], [20, 6]], [[4, 12], [20, 12]], [[4, 18], [20, 18]]],
  parameters: [
    [[4, 6], [20, 6]], [[9, 3], [9, 9]],
    [[4, 12], [20, 12]], [[15, 9], [15, 15]],
    [[4, 18], [20, 18]], [[11, 15], [11, 21]],
  ],
  undo: undoIcon,
  redo: undoIcon.map(path => path.map(([x, y]) => [24 - x, y])),
  hand: [
    [[7,13],[7,6],[8,5],[10,5],[10,11],[10,3],[12,3],[13,4],[13,11],[13,4],[15,4],[16,5],
     [16,11],[16,6],[18,6],[19,7],[19,15],[18,19],[15,21],[10,21],[7,19],[3,14],[3,12],[5,12],[7,14]],
  ],
  select: [[[5,3],[20,12],[13,13],[10,20],[5,3]], [[13,13],[18,19]]],
  selectBox: [
    [[4,8],[4,4],[8,4]], [[16,4],[20,4],[20,8]],
    [[20,16],[20,20],[16,20]], [[8,20],[4,20],[4,16]],
    [[11,4],[13,4]], [[11,20],[13,20]], [[4,11],[4,13]], [[20,11],[20,13]],
  ],
  lasso: [[[7,17],[4,15],[3,11],[5,7],[9,5],[15,5],[20,8],[21,12],[19,16],[15,18],[10,18],[7,16],[6,14],[8,13],[10,14],[10,17],[8,20],[5,21]]],
  ink: [[[4,20],[5,15],[16,4],[18,4],[20,6],[20,8],[9,19],[4,20]], [[14,6],[18,10]]],
  round: [[[10,9],[10,4],[12,2],[14,4],[14,9]], [[9,9],[15,9],[17,13],[17,21],[7,21],[7,13],[9,9]], [[7,14],[17,14]]],
  marker: [[[8,9],[8,5],[16,2],[16,9]], [[8,9],[16,9],[18,13],[18,21],[6,21],[6,13],[8,9]], [[6,13],[18,13]]],
  fountain: [[[12,2],[18,10],[15,14],[9,14],[6,10],[12,2]], [[12,3],[12,9]], ring(12,10,1),
    [[9,14],[8,17],[8,21],[16,21],[16,17],[15,14]]],
  pencil: [[[12,2],[17,10],[17,21],[7,21],[7,10],[12,2]], [[10,6],[14,6]], [[7,10],[17,10]], [[12,11],[12,18]]],
  chalk: [[[6,21],[6,6],[8,3],[11,5],[14,3],[18,5],[18,21],[6,21]], [[6,9],[18,9]], [[6,13],[18,13]]],
  crayon: [[[8,21],[8,9],[11,3],[13,3],[16,9],[16,21],[8,21]], [[8,9],[16,9]], [[8,13],[16,13]], [[8,18],[16,18]]],
  watercolor: [[[12,2],[16,7],[17,10],[16,12],[8,12],[7,10],[8,7],[12,2]],
    [[8,12],[10,16],[11,21],[13,21],[14,16],[16,12]], [[10,16],[14,16]]],
  laser: [[[9,21],[9,8],[10,6],[14,6],[15,8],[15,21],[9,21]], [[10,9],[14,9]], [[12,12],[12,16]], [[12,3],[12,2]]],
  eraser: [[[4,16],[4,13],[13,4],[16,4],[21,9],[21,12],[13,20],[8,20],[4,16]], [[8,9],[17,18]], [[13,20],[21,20]]],
  text: [[[5,6],[5,4],[19,4],[19,6]], [[12,4],[12,20]], [[8,20],[16,20]]],
  sticky: [[[5,3],[19,3],[21,5],[21,14],[14,21],[5,21],[3,19],[3,5],[5,3]], [[14,21],[14,14],[21,14]]],
  shape: [[[12,2.2],[16.8,10],[7.2,10],[12,2.2]], [[3,13.5],[10.5,13.5],[10.5,21],[3,21],[3,13.5]], ring(17.5,17.25,4)],
  rectangle: [[[4,5],[20,5],[20,19],[4,19],[4,5]]],
  ellipse: [ring(12,12,8)],
  triangle: [[[12,4],[21,20],[3,20],[12,4]]],
  line: [[[5,19],[19,5]]],
  arrow: [[[5,19],[19,5]], [[11,5],[19,5],[19,13]]],
  diamond: [[[12,3],[21,12],[12,21],[3,12],[12,3]]],
  parallelogram: [[[8,5],[21,5],[16,19],[3,19],[8,5]]],
  insert: [[[5,12],[19,12]], [[12,5],[12,19]]],
  insertFile: [[[12,15],[12,3]],[[7,8],[12,3],[17,8]],[[3,14],[3,20],[21,20],[21,14]]],
  comment: [[[3,4],[21,4],[21,17],[8,17],[3,21],[3,4]]],
  circledPlus: [ring(12,12,9), [[8,12],[16,12]], [[12,8],[12,16]]],
  pdf: [[[5,3],[14,3],[19,8],[19,21],[5,21],[5,3]], [[14,3],[14,8],[19,8]], [[8,12],[16,12]], [[8,16],[14,16]]],
  table: [[[2,4.5],[22,4.5],[22,19.5],[2,19.5],[2,4.5]], [[2,12],[22,12]], [[8.67,4.5],[8.67,19.5]], [[15.33,4.5],[15.33,19.5]]],
  image: [[[3,4],[21,4],[21,20],[3,20],[3,4]], ring(8,9,1.5), [[4,17],[9,13],[12,16],[16,11],[20,15]]],
  section: [[[3,10],[3,4],[9,4]], [[15,4],[21,4],[21,10]], [[21,14],[21,20],[15,20]], [[9,20],[3,20],[3,14]], [[8,10],[16,10]], [[8,14],[13,14]]],
  minus: [[[5,12],[19,12]]],
  chevron: [[[5,9],[12,16],[19,9]]],
  chevronLeft: [[[15,5],[8,12],[15,19]]],
  chevronRight: [[[9,5],[16,12],[9,19]]],
  check: [[[5,12],[10,17],[19,7]]],
  fit: [[[4,9],[4,4],[9,4]], [[15,4],[20,4],[20,9]], [[20,15],[20,20],[15,20]], [[9,20],[4,20],[4,15]]],
  map: [[[3,6],[9,3],[15,6],[21,3],[21,18],[15,21],[9,18],[3,21],[3,6]], [[9,3],[9,18]], [[15,6],[15,21]]],
  pages: [[[4,4],[20,4],[20,20],[4,20],[4,4]], [[4,9],[20,9]], [[10,9],[10,20]]],
  share: [[[12,15],[12,3]], [[8,7],[12,3],[16,7]], [[7,11],[4,11],[4,21],[20,21],[20,11],[17,11]]],
  sun: [ring(12,12,4), ...Array.from({length:8},(_,i) => {
    const angle = i * Math.PI / 4;
    return [8,10].map(radius => [12 + Math.cos(angle) * radius, 12 + Math.sin(angle) * radius]);
  })],
  moon: [[[20,15],[18,18],[15,20],[11,21],[7,19],[4,16],[3,12],[4,8],[7,5],[10,4],
    [9,8],[10,11],[12,14],[16,16],[20,15]]],
  stroke: [[[5,4],[19,4],[20,5],[20,19],[19,20],[5,20],[4,19],[4,5],[5,4]]],
  route: [[[3,18],[8,18],[10,16],[10,9],[12,7],[21,7]], [[17,3],[21,7],[17,11]]],
  fill: [[[4,11],[11,4],[20,13],[13,20],[11,20],[4,13],[4,11]], [[8,3],[13,8]], [[5,13],[19,13]], [[20,16],[22,19],[20,21],[18,19],[20,16]]],
  position: [[[3,12],[21,12]], [[12,3],[12,21]], [[9,6],[12,3],[15,6]], [[18,9],[21,12],[18,15]],
    [[15,18],[12,21],[9,18]], [[6,15],[3,12],[6,9]]],
  more: [ring(5,12,1),ring(12,12,1),ring(19,12,1)],
  textColor: [[[5,17],[10,5],[15,17]], [[7,13],[13,13]]],
  textFormat: [[[3,19],[8,5],[13,19]], [[5,14],[11,14]], [[15,7],[21,7]], [[15,12],[21,12]], [[17,17],[21,17]]],
});

export function demoIconSvg(icon, pixels, {color, accent = color, tilted = false}) {
  const nib = Object.hasOwn(DEMO_BRUSH_NIBS, icon) ? DEMO_BRUSH_NIBS[icon] : undefined;
  const geometry = Object.hasOwn(DEMO_GEOMETRY_ICONS, icon) ? DEMO_GEOMETRY_ICONS[icon] : undefined;
  const segments = Object.hasOwn(DEMO_CHROME_ICONS, icon) ? DEMO_CHROME_ICONS[icon] : undefined;
  const path = nib?.[1] ?? geometry ?? (icon === 'chevronUp' ? DEMO_SELECTION_ICON_PATHS.chevron :
    Object.hasOwn(DEMO_SELECTION_ICON_PATHS, icon) ? DEMO_SELECTION_ICON_PATHS[icon] :
    Object.hasOwn(DEMO_DESKTOP_TOOL_ICONS, icon) ? DEMO_DESKTOP_TOOL_ICONS[icon] :
    segments?.map(points => `M${points.map(point => point.join(' ')).join('L')}`).join(' '));
  if (!path) return undefined;

  const viewBox = geometry ? '0 0 26 20' : '0 0 24 24';
  const angle = tilted ? -45 : icon === 'chevronUp' ? 180 : icon === 'roughnessRegular' ? -32 : 0;
  const transform = angle ? ` transform="rotate(${angle} 12 12)"` : '';
  const weight = icon === 'more' || icon === 'actions' ? 2.6 : nib ? 1.6 : 1.85;
  const tip = nib?.[0] ? `<path fill="${accent}" d="${nib[0]}"${transform}/>` : '';
  const outline = `<path fill="none" stroke="${color}" stroke-width="${weight}" stroke-linecap="round" ` +
    `stroke-linejoin="round" d="${path}"${transform}/>`;
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${pixels}" height="${pixels}" viewBox="${viewBox}">` +
    tip + outline + '</svg>';
}

export const DEMO_PARAMETER_ICONS = Object.freeze({
  stroke:'stroke', routing:'route', fill:'fill', more:'parameters', text:'text', textColor:'textColor', actions:'more',
});
export const DEMO_MINIMAP_SIZE = Object.freeze({width: 240, height: 150});
export const DEMO_LANDSCAPE_MINIMAP_SIZE = Object.freeze({width: 220, height: 104});
export const DEMO_PAGE_TABS = choices([
  ['pages', '页面'], ['comments', '评论'], ['sections', '分区'],
]);
export const DEMO_COMPACT_WIDTH = 1024;

export function demoLandscapeFooter(width, touch = false) {
  const overflow = [['fit', touch ? 1400 : 1240], ['zoom', touch ? 1400 : 1175], ['undo', 1085], ['redo', 1048]]
    .filter(([, breakpoint]) => width < breakpoint)
    .map(([action]) => action);
  if (touch) {
    const penSlots = width >= 1340 ? 8 : width >= 1320 ? 7 : width >= 1300 ? 6
      : width >= 1150 ? 5 : width >= 1000 ? 4 : 3;
    // Allow 44 points per pen and reserve the rest for the eraser, ink and tray edges.
    return {trayWidth: 107 + 44 * penSlots, overflow};
  }
  // Give the centered tray 60% of the width lost below 1240.
  const trayWidth = Math.max(112, Math.min(459, 459 + (width - 1240) * .6));
  return {trayWidth, overflow};
}

export function demoBoardTitle(value) {
  return value.trim() || DEMO_BOARD_CHROME.title;
}

function demoFontRoles(fonts) {
  const standard = fonts.find(font => font.family === 'Noto Sans CJK SC') ??
    fonts.find(font => font.family === 'Noto Sans');
  const cjk = fonts.find(font => /^(Xiaolai|小赖|小賴)/i.test(font.family));
  const handwriting = fonts.filter(font => font.family === 'Excalifont');
  const sketch = (cjk && handwriting.find(font => font.fallback === cjk.id)) ??
    (standard && handwriting.find(font => font.fallback === standard.id)) ??
    handwriting.find(font => !font.fallback);
  return {standard, sketch};
}

export function resolveDemoFontChoices(fonts) {
  const {standard, sketch} = demoFontRoles(fonts);
  const choices = [];
  if (standard) choices.push({id: standard.id, label: standard.family === 'Noto Sans' ? 'Noto Sans Latin' : standard.family});
  if (sketch) choices.push({id: sketch.id, label: 'NearHub 手绘'});
  return choices;
}

export async function importDemoFonts(text, readFont) {
  const noto = await readFont('fonts/noto-sans-cjk-sc/NotoSansCJKsc-Regular.otf');
  if (!noto) return;
  const regular = await text.importFont(noto);
  const latin = await readFont('fonts/Excalifont/Excalifont-Regular.ttf');
  if (!latin) return;
  const cjk = await readFont('fonts/Xiaolai/Xiaolai-Regular.ttf');
  const fallback = cjk ? await text.importFont(cjk) : regular;
  await text.importFont(latin, {fallback: fallback.fontId});
}

export function demoMinimapRequest(bounds, generation, frame = DEMO_MINIMAP_SIZE) {
  if (!bounds) return null;
  const [left, top, right, bottom] = bounds;
  const width = right - left, height = bottom - top;
  const unitsPerPixel = Math.max(Math.max(1, width) / frame.width, Math.max(1, height) / frame.height);
  const horizontal = Math.max(0, (frame.width * unitsPerPixel - width) / 2);
  const vertical = Math.max(0, (frame.height * unitsPerPixel - height) / 2);
  const region = [left - horizontal, top - vertical, right + horizontal, bottom + vertical];
  // The exporter rounds up to whole pixels. Keep roundoff below the target extent.
  const scale = Math.min(frame.width / (region[2] - region[0]), frame.height / (region[3] - region[1])) * (1 - Number.EPSILON);
  return {
    bounds: region, scale, padding: 0, includePattern: false, generation,
  };
}

export function demoMinimapPoint([left, top, right, bottom], x, y) {
  const fraction = value => Number.isFinite(value) ? Math.min(1, Math.max(0, value)) : .5;
  return [left + (right - left) * fraction(x), top + (bottom - top) * fraction(y)];
}

export function demoMinimapViewport([left, top, right, bottom], {surface, camera}) {
  const width = right - left, height = bottom - top;
  const startX = Math.max(0, (-camera.x / camera.scale - left) / width);
  const startY = Math.max(0, (-camera.y / camera.scale - top) / height);
  const endX = Math.min(1, ((surface.width - camera.x) / camera.scale - left) / width);
  const endY = Math.min(1, ((surface.height - camera.y) / camera.scale - top) / height);
  if (endX <= startX || endY <= startY) return null;
  return {left: startX, top: startY, width: endX - startX, height: endY - startY};
}

export function demoPanToPoint({surface, camera}, x, y) {
  return {
    x: x * camera.scale + camera.x - surface.width / 2,
    y: y * camera.scale + camera.y - surface.height / 2,
  };
}
export const DEMO_INSERT_ITEMS = Object.freeze([
  Object.freeze({id: 'sticky', label: DEMO_SHAPES.find(({id}) => id === 'sticky').label, shapeCode: 5}),
  Object.freeze({id: 'table', label: '表格', shapeCode: 6}),
  Object.freeze({id: 'image', label: '图片', shapeCode: null}),
  Object.freeze({id: 'section', label: '分区', shapeCode: 7}),
]);
export const DEMO_BOARD_ZOOM = Object.freeze([
  Object.freeze({id: 'out', label: '缩小', factor: .8}),
  Object.freeze({id: 'in', label: '放大', factor: 1.25}),
]);
export const DEMO_ZOOM_PRESETS = choices([[.5,'50%'], [.67,'67%'], [1,'100%'], [2,'200%']]);
export function demoZoomPreset(scale) {
  return DEMO_ZOOM_PRESETS.find(({id}) => Math.fround(id) === Math.fround(scale))?.id;
}
export const DEMO_BACKGROUND_MODES = choices([
  ['plain', '纯色'], ['dots', '点阵'], ['grid', '方格线'],
  ['parchment', '复古羊皮纸'], ['notebook', '白色笔记纸'],
]);
export const DEMO_FILL_MODES = choices([
  ['none', '无'], ['solid', '纯色'], ['hachure', '斜线'], ['crosshatch', '交叉线'],
]);
export const DEMO_QUICK_FILL_MODES = choices([
  ['hachure', '斜线'], ['crosshatch', '交叉线'], ['solid', '实心'],
]);

export const DEMO_BRUSH_FAMILIES = Object.freeze({round: 1, marker: 2, fountain: 1, pencil: 1, chalk: 3, crayon: 4, watercolor: 5, laser: 6});
export const DEMO_BRUSH_RANGES = Object.freeze({
  size: Object.freeze(['笔宽', 1, 128, 1]),
  opacity: Object.freeze(['透明度', 0, 1, .05]),
  colorAlpha: Object.freeze(['颜色 Alpha', 0, 1, .01]),
  thinning: Object.freeze(['粗细变化 Thinning', -1, 1, .01]),
  minWidthRatio: Object.freeze(['最细比例', 0, 1, .01]),
  maxWidthRatio: Object.freeze(['最粗比例', 0, 3, .01]),
  streamline: Object.freeze(['轨迹稳定 Streamline', 0, 1, .01]),
  smoothing: Object.freeze(['曲线平滑 Smoothing', 0, 1, .01]),
  startTaper: Object.freeze(['起笔收尖（世界单位）', 0, 128, 1]),
  endTaper: Object.freeze(['收笔收尖（世界单位）', 0, 128, 1]),
  markerAngle: Object.freeze(['笔头角度（度）', -360, 360, .01]),
  markerFlatness: Object.freeze(['扁率', .05, 1, .05]),
  density: Object.freeze(['粉笔覆盖率', 0, 1, .05]),
  textureScale: Object.freeze(['纸纹尺度', .25, 32, .25]),
  deposition: Object.freeze(['蜡笔沉积', 0, 1, .05]),
  wetEdge: Object.freeze(['水彩湿边', 0, 1, .05]),
  laserTailLength: Object.freeze(['拖尾长度（画板单位）', 1, 10000, 1]),
  laserFadeMs: Object.freeze(['淡出时长（毫秒）', 50, 10000, 1]),
});
export const DEMO_BRUSH_DESCRIPTIONS = Object.freeze({
  pressureSource: '选择由画笔设备上报压力，或根据移动轨迹模拟压力。',
  color: '设置新笔迹的颜色。',
  size: '设置笔头的基准宽度，单位是画板单位。',
  opacity: '控制整笔的不透明度，与颜色 Alpha 相乘。0 完全透明，1 完全不透明。',
  colorAlpha: '设置笔迹颜色自身的 Alpha，换颜色时保留该值。',
  thinning: '控制压力对宽度的影响。0 关闭压力变宽，负值反转变化方向。',
  minWidthRatio: '压力变化时允许的最细笔宽，占设定笔宽的比例。0.1 表示 10%。',
  maxWidthRatio: '最粗笔宽为设定笔宽的 0–3 倍。低于最细比例时，最细比例随之下调。',
  streamline: '滤掉输入轨迹的抖动。数值越大，走线越稳，急转时笔迹跟随更慢。',
  smoothing: '平滑笔迹轮廓。数值越大，细小的边缘起伏越少。',
  startTaper: '在起笔处逐渐变宽的距离。0 关闭起笔收尖。',
  endTaper: '在收笔处逐渐变细的距离。0 关闭收笔收尖。',
  markerAngle: '扁笔头长轴相对画板横轴的角度。笔头方向会影响笔迹的可见宽度。',
  markerFlatness: '扁笔头短轴与长轴的比例。越接近 1，转向时笔迹的宽窄差异越小。',
  density: '控制粉笔颗粒在纸面上的覆盖程度。',
  textureScale: '控制纸纹颗粒的大小。数值越大，纹理越粗。',
  deposition: '控制蜡笔在纸面上的颜料沉积，影响出色深浅。',
  wetEdge: '控制水彩笔迹边缘的积色强度。',
  laserTailLength: '限制激光笔拖尾可见的最长距离。',
  laserFadeMs: '控制每段光迹从画出到完全淡出的时间。',
  easing: '调整压力映射到笔迹粗细的响应曲线。',
  pressureModel: '选择用采样点间距或移动速度推算模拟压力。',
  startCap: '开启后，未收尖的起点以圆弧封口。',
  endCap: '开启后，未收尖的终点以圆弧封口。',
});
export const DEMO_BRUSH_OPTION_FIELDS = Object.freeze([
  Object.freeze({key: 'easing', label: '粗细响应 Easing', choices: choices([
    [1, 'Linear'], [2, 'Ease in'], [3, 'Ease out'], [4, 'Smoothstep'],
  ])}),
  Object.freeze({key: 'pressureModel', label: '模拟压力算法', choices: choices([
    [2, '点间距（perfect-freehand 风格）'], [1, '速度 / 时间'],
  ])}),
  Object.freeze({key: 'startCap', label: '起笔圆头 Cap'}),
  Object.freeze({key: 'endCap', label: '收笔圆头 Cap'}),
]);
const baseRanges = ['size', 'opacity', 'colorAlpha'];
const taperRanges = ['thinning', 'streamline', 'startTaper', 'endTaper'];
const vectorRanges = ['thinning', 'streamline', 'smoothing', 'startTaper', 'endTaper'];
const brushRangesByFamily = Object.freeze({
  1: [],
  2: ['markerAngle', 'markerFlatness'],
  3: ['density', 'textureScale'],
  4: ['deposition', 'textureScale'],
  5: ['wetEdge', 'textureScale'],
  6: ['laserTailLength', 'laserFadeMs'],
});
const brushHints = {
  1: '平滑圆头 · 速度模拟粗细', 2: '斜切扁头 · 半透明叠色', 3: '粉笔颗粒 · 压力控制纸纹覆盖',
  4: '柔边蜡笔 · 压力控制出墨与纸纹', 5: '柔和色洗 · 压力控制浓淡与纸纹', 6: '临时光迹 · 自动消退',
};

export function resolveDemoBrushControls(config, brushId) {
  const {family, version, roundMode, pressureSource, thinning} = config ?? {};
  const fixedWidth = family === 1 && roundMode === 1 && version === 1;
  const vector = (family === 1 && !fixedWidth) || family === 2;
  const tuned = vector || ([3, 4, 5].includes(family) && version >= 2);
  const fountain = family === 1 && brushId === 'fountain';
  const ranges = config ? [...baseRanges, ...(brushRangesByFamily[family] ?? [])] : [];
  if (tuned) ranges.push(...(vector ? vectorRanges : taperRanges), 'minWidthRatio', 'maxWidthRatio');
  return {
    pressure: !!config && family !== 6 && !fixedWidth,
    ranges,
    options: tuned ? DEMO_BRUSH_OPTION_FIELDS.filter(({key}) => key !== 'pressureModel' || (pressureSource === 1 && !fountain)) : [],
    hint: fountain ? '上行细 · 下行粗' : brushId === 'pencil' ? '石墨颗粒 · 压力控制粗细和深浅'
      : fixedWidth || (family === 1 && thinning === 0) ? '平滑圆头 · 固定笔宽' : brushHints[family] ?? '兼容笔刷',
  };
}

export function resolveDemoRoundModes(available, handdrawn) {
  const regular = [5, 2].find(revision => available.some(p => p.profileId === 'round-regular' && p.revision === revision));
  return regular && handdrawn ? [
    {id: 1, label: '定宽圆头', profileId: 'round-regular', revision: regular},
    {id: 2, label: '压力圆头', profileId: handdrawn.profileId, revision: handdrawn.revision},
  ] : [];
}

const preciseBrushBounds = {
  size: [0, 4096], startTaper: [0, 4096], endTaper: [0, 4096],
  textureScale: [.25, 1024], laserTailLength: [0, 10000],
};
export function demoBrushFieldBounds(field, config) {
  const [, minimum, maximum] = DEMO_BRUSH_RANGES[field];
  if (field === 'minWidthRatio') return [minimum, Math.min(maximum, config.maxWidthRatio)];
  return preciseBrushBounds[field] ?? [minimum, maximum];
}

export function demoBrushFieldPatch(config, field, value) {
  const [min, max] = demoBrushFieldBounds(field, config);
  if (!Number.isFinite(value) || value < min || value > max ||
      (field === 'laserFadeMs' && !Number.isInteger(value)) ||
      ((field === 'size' || field === 'laserTailLength') && value === 0)) return null;
  if (field === 'colorAlpha') return {color: [...config.color.slice(0, 3), value]};
  if (field === 'minWidthRatio') return {version: 3, minWidthRatio: value};
  if (field === 'maxWidthRatio') return {version: 3, maxWidthRatio: value, minWidthRatio: Math.min(config.minWidthRatio, value)};
  return {[field]: field === 'markerAngle' ? value * (Math.PI / 180) : value};
}

export const DEMO_APPEARANCE_RANGES = Object.freeze({
  strokeWidth: Object.freeze(['线宽', 1, 1024, 1]),
  opacity: Object.freeze(['透明度', 0, 1, .05]),
  roughness: Object.freeze(['手绘程度', 0, 3, .01]),
  cornerRadius: Object.freeze(['圆角', 0, 128, .5]),
  cornerRadiusValue: Object.freeze(['半径', 0, 16384, .5]),
  gap: Object.freeze(['间距', 2, 1024, 1]),
  hatchWidth: Object.freeze(['排线宽', .1, 64, .1]),
  angle: Object.freeze(['角度', -180, 180, 5]),
});

export const DEMO_PARAMETER_SECTIONS = Object.freeze({
  stroke: '描边', routing: '路径与端点', fill: '填充', more: '外观与尺寸', text: '文字', textColor: '文字颜色', actions: '操作',
});

export const DEMO_QUICK_PARAMETERS = Object.freeze({
  strokeWidth: choices([[1, '细'], [2, '标准'], [4, '粗']]),
  roughness: choices([[0, '朴素'], [1, '艺术'], [2, '漫画家']]),
  cornerRadius: choices([[0, '直角'], [8, '小圆角'], [16, '大圆角']]),
  fontSize: choices([[16, '正文'], [20, '小标题'], [24, '标题'], [32, '大标题']]),
});
const numericBrushWidths = widths => choices(widths.map(size => [size, String(size)]));
const centeredBrushWidths = size => numericBrushWidths([.5, .75, 1, 1.25, 1.5].map(ratio => size * ratio));
export const DEMO_ROUND_BRUSH_WIDTHS = numericBrushWidths([4, 8, 12, 16, 20]);
export const DEMO_HIGHLIGHTER_WIDTHS = numericBrushWidths([12, 18, 24, 32, 40]);
export const DEMO_FOUNTAIN_BRUSH_WIDTHS = numericBrushWidths([2, 4, 8, 12, 16]);
export const DEMO_LANDSCAPE_BRUSH_WIDTHS = Object.freeze({
  round: DEMO_ROUND_BRUSH_WIDTHS,
  marker: DEMO_HIGHLIGHTER_WIDTHS,
  fountain: DEMO_FOUNTAIN_BRUSH_WIDTHS,
  pencil: numericBrushWidths([12, 16, 20, 24, 28]),
  chalk: centeredBrushWidths(12),
  crayon: numericBrushWidths([12, 18, 24, 32, 40]),
  watercolor: centeredBrushWidths(40),
  laser: centeredBrushWidths(16),
});

// The Demo remembers colors by pen and widths for the current tray session.
export function createDemoBrushTray({readBrushConfig, selectBrush, setBrushConfig}, preferences) {
  const widths = new Map();
  const localColors = new Map();
  const colorKey = id => `axiom.demo.brush-color.${id}`;
  function readColor(id) {
    const local = localColors.get(id);
    if (local) return local.slice();
    try {
      const saved = JSON.parse(preferences?.read(colorKey(id)) ?? 'null');
      if (Array.isArray(saved) && saved.length === 4 &&
          saved.every(channel => Number.isFinite(channel) && channel >= 0 && channel <= 1)) return saved;
    } catch { /* Ignore unavailable storage or a malformed preference. */ }
    return undefined;
  }
  async function restore(id, config, size = config?.size) {
    if (!config) return config;
    const color = readColor(id) ?? config.color;
    if (size === config.size && color.every((channel, index) => channel === config.color[index])) return config;
    await setBrushConfig({...config, size, color});
    return readBrushConfig();
  }
  return {
    readColor,
    restoreColor: restore,
    async select({id, profileId, revision}, previousId) {
      const previous = previousId ? await readBrushConfig() : null;
      if (previous && previousId === id) return restore(id, previous);
      if (previous && previousId) widths.set(previousId, previous.size);
      await selectBrush(profileId, revision);
      return restore(id, await readBrushConfig(), widths.get(id));
    },
    async patch(id, makePatch) {
      const config = await readBrushConfig();
      if (!config) return config;
      const patch = makePatch(config);
      if (!patch) return config;
      await setBrushConfig({...config, ...patch});
      const updated = await readBrushConfig();
      if (id && patch.color && updated) {
        try {
          if (preferences) {
            preferences.write(colorKey(id), JSON.stringify(updated.color));
            localColors.delete(id);
          } else localColors.set(id, updated.color.slice());
        } catch {
          localColors.set(id, updated.color.slice());
        }
      }
      return updated;
    },
  };
}

export const DEMO_QUICK_COLORS = choices([
  ['none', '无'], ['#000000', '黑'], ['#ffffff', '白'], ['#e03131', '红'], ['#f08c00', '橙'],
  ['#f2c94c', '黄'], ['#2f9e44', '绿'], ['#0c8599', '青'], ['#1971c2', '蓝'], ['#7048e8', '紫'], ['#d6336c', '粉'],
]);
export const DEMO_LANDSCAPE_QUICK_COLORS = Object.freeze(DEMO_QUICK_COLORS.filter(({id}) =>
  id !== '#0c8599' && id !== '#d6336c'));
export const DEMO_INK_PALETTE = choices([
  ['#ffffff','白'], ['#000000','黑'], ['#a7aebc','银灰'], ['#b5a2ff','紫藤'], ['#f08aa4','晚霞'],
  ['#f2786c','朱红'], ['#e9b96e','琥珀'], ['#ecd977','柠黄'], ['#80cfa4','薄荷'], ['#71b9b5','湖青'],
  ['#8bbcf0','天空'],
]);
// Store light-mode paint once. The brush row and ink use the same board transform.
const penSchemes = {
  clear: ['#000000', '#0075e2', '#30b515', '#edbf00', '#e31318'],
  mist: ['#000000', '#5f84a7', '#609377', '#bb9c51', '#b56165'],
};
export function demoPenColors(mode, scheme = 'clear') {
  const labels = [mode === 'dark' ? '白' : '黑', '蓝', '绿', '黄', '红'];
  return choices(penSchemes[scheme].map((hex, i) => [demoBoardSwatch(hex, mode), labels[i]]));
}

export const DEMO_TEXT_ALIGNMENTS = choices([[2, '居中'], [1, '左对齐'], [3, '右对齐']]);
export const DEMO_TEXT_FORMATS = choices([
  ['bold', '粗体'], ['italic', '斜体'], ['underline', '下划线'], ['strikethrough', '删除线'], ['bulleted', '项目符号'],
]);

// The same HSL lightness reflection converts authored paint to a displayed
// swatch and a picker choice back to authored paint. Match foundation::boardColor.
function reflectLightness(r, g, b, scale) {
  const shift = scale - Math.max(r,g,b) - Math.min(r,g,b);
  return [r,g,b].map(channel => Math.max(0, Math.min(scale, channel + shift)));
}

export function demoBoardColor(color, mode) {
  if (mode !== 'dark') return color;
  const [r,g,b,a] = color;
  return [...reflectLightness(r,g,b,1),a];
}

// Rec. 709 luma of the visible base only. A pattern, ink or image cannot change the UI.
export function demoPaperAppearance([r,g,b]) {
  return .2126*r + .7152*g + .0722*b <= .5 ? 'dark' : 'light';
}

export function demoPaperPaints(paper,mode) {
  return {...paper, color:demoBoardColor(paper.color,mode), patternColor:demoBoardColor(paper.patternColor,mode)};
}

export const demoPaperKey = paper => [paper.mode,...paper.color,...paper.patternColor].join('/');

// One binding per Runtime. History restores authored paint, while the display
// transform is local. Remember the corresponding transform for previously seen paper.
export function createDemoPaperView(sdk) {
  const views = new Map();
  let alternate, pending = 0;
  let tail = Promise.resolve();
  function enqueue(operation) {
    pending++;
    const work = tail.then(operation).finally(() => { pending--; });
    tail = work.catch(() => {});
    return work;
  }
  function preferredMode(paper,mode) {
    const key = demoPaperKey(paper);
    if (!views.has(key)) views.set(key,mode);
    return views.get(key);
  }
  function result(paper,mode) {
    views.set(demoPaperKey(paper),mode);
    const displayed = demoPaperPaints(paper,mode);
    return {mode, displayed, appearance:demoPaperAppearance(displayed.color)};
  }
  async function read() {
    const paper = await sdk.readBackground();
    const mode = await sdk.readBoardColorMode();
    return {paper,mode};
  }
  async function change({paper,mode},target,displayed) {
    if (displayed) {
      // Use the destination mode for the inverse, so selecting black stays black.
      await sdk.setBackground(demoPaperPaints(displayed,target));
      paper = await sdk.readBackground();
    }
    if (mode !== target) await sdk.setBoardColorMode(target);
    return result(paper,target);
  }
  return {
    get busy() {return pending !== 0;},
    preferredMode,
    refresh(initialMode) {
      return enqueue(async () => {
        const current = await read();
        return change(current,preferredMode(current.paper,initialMode ?? current.mode));
      });
    },
    apply(displayed) {
      return enqueue(async () => {
        const current = await read();
        preferredMode(current.paper,current.mode);
        const next = await change(current,demoPaperAppearance(displayed.color),displayed);
        alternate = undefined;
        return next;
      });
    },
    switchTheme(theme,localClick = true) {
      return enqueue(async () => {
        const current = await read();
        const {paper,mode} = current;
        const visible = demoBoardColor(paper.color,mode);
        if (demoPaperAppearance(visible) === theme) return result(paper,mode);
        const target = mode === 'dark' ? 'light' : 'dark';
        const reflected = demoPaperPaints(paper,target);
        const returning = alternate?.key === demoPaperKey(paper);
        if (!returning && demoPaperAppearance(reflected.color) === theme) {
          return change(current,target);
        }
        // HSL reflection can leave saturated hues on the same side of 50%.
        // Only an explicit local tap may change the paper in this case.
        if (!localClick) return result(paper,mode);
        const end = theme === 'dark' ? 0 : 1;
        const color = returning ? alternate.color : visible.map((v,i) => i === 3 ? v : .4*v + .6*end);
        const next = await change(current,target,{...reflected,color});
        alternate = returning ? undefined : {key:demoPaperKey(await sdk.readBackground()),color:visible};
        return next;
      });
    },
  };
}

// Preserve "none" and leave validation of custom input to the existing picker.
export function demoBoardSwatch(value, mode) {
  if (mode !== 'dark') return value;
  const digits = value.trim().replace(/^#/, '');
  if (!/^[\da-f]{6}$/i.test(digits)) return value;
  const rgb = [0,2,4].map(offset => Number.parseInt(digits.slice(offset, offset + 2), 16));
  return '#' + reflectLightness(...rgb,255).map(n => n.toString(16).padStart(2,'0')).join('');
}

const paletteRgb = DEMO_QUICK_COLORS.slice(1).map(({id}) => [id, [1, 3, 5].map(offset =>
  Math.fround(Number.parseInt(id.slice(offset, offset + 2), 16) / 255))]);

export function demoQuickColor(color, none = false, mixed = false) {
  if (mixed) return undefined;
  if (none) return 'none';
  if (color[3] !== 1) return undefined;
  // A lightness reflection after a float32 SDK round trip can differ by one float32 epsilon.
  return paletteRgb.find(([,channels]) => channels.every((channel, index) =>
    Math.abs(channel - color[index]) <= 2 ** -23))?.[0];
}

// A custom or mixed value has no corresponding shortcut.
export function demoQuickSelection(options, value, mixed = false) {
  return mixed ? undefined : options.find(option => option.id === value)?.id;
}

const selectionToolbarKinds = {1: 'shape', 2: 'image', 4: 'text', 5: 'ink', 6: 'ink', 7: 'connector', 8: 'sticky', 11: 'table'};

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

export function positionDemoShapeToolbar(bounds, transform, viewport, size, {gapBelow = 24, panelSpace = 0, groupScope = false} = {}) {
  const [a, b, c, d, tx, ty] = transform;
  const [minX, minY, maxX, maxY] = viewport;
  const [width, height] = size;
  if (width > maxX - minX || height > maxY - minY) return null;
  const clamp = (value, min, max) => Math.min(Math.max(value, min), max);
  const pinned = {x: (minX + maxX - width) / 2, y: minY, placement: 'above',
    selection: [minX, minY, maxX, minY]};
  if (!bounds) return groupScope ? pinned : null;
  const [left, top, right, bottom] = bounds;
  const corners = [[left, top], [right, top], [right, bottom], [left, bottom]];
  const xs = corners.map(([x, y]) => a * x + c * y + tx);
  const ys = corners.map(([x, y]) => b * x + d * y + ty);
  const x0 = Math.min(...xs), x1 = Math.max(...xs);
  const y0 = Math.min(...ys), y1 = Math.max(...ys);
  if (x1 < minX || x0 > maxX || y1 < minY || y0 > maxY) return groupScope ? pinned : null;
  // Scope navigation stays above the group, even when the selection is empty.
  // Center on the visible portion and pin below the header at the top edge.
  if (groupScope) return {
    x: clamp((Math.max(x0,minX) + Math.min(x1,maxX) - width) / 2,minX,maxX-width),
    y: Math.max(minY, y0 - height - 36),
    placement: 'above', selection: [x0,y0,x1,y1],
  };
  // Keep room for selection handles and prefer a side that can also fit the menu.
  const aboveY = y0 - 42 - height, belowY = y1 + gapBelow;
  const above = aboveY - minY, below = maxY - belowY - height;
  const placeAbove = above >= panelSpace || (below < panelSpace && above >= below);
  const room = Math.min(panelSpace, maxY - minY - height);
  return {
    x: clamp((x0 + x1 - width) / 2, minX, maxX - width),
    y: clamp(placeAbove ? aboveY : belowY, minY + (placeAbove ? room : 0), maxY - height - (placeAbove ? 0 : room)),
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

export const DEMO_CONNECTOR_ROUTES = Object.freeze([
  Object.freeze({id: 1, label: '直线'}),
  Object.freeze({id: 3, label: '曲线'}),
  Object.freeze({id: 2, label: '直角折线'}),
]);
export const DEMO_CONNECTOR_MARKERS = Object.freeze([
  Object.freeze({id: 1, label: '无'}),
  Object.freeze({id: 3, label: '开口箭头'}),
  Object.freeze({id: 2, label: '实心箭头'}),
  Object.freeze({id: 4, label: '圆点'}),
  Object.freeze({id: 5, label: '菱形'}),
]);
export const DEMO_LINE_STYLES = Object.freeze([
  Object.freeze({id: 'solid', label: '实线'}),
  Object.freeze({id: 'dash', label: '虚线'}),
  Object.freeze({id: 'dot', label: '点线'}),
]);

export function demoLineStyle({dash, strokeCap}) {
  return !dash.length ? 'solid' : strokeCap === 2 && dash[0] < dash[1] / 4 ? 'dot' : 'dash';
}

export function demoLineStylePatch(style, width) {
  const unit = Math.max(1, width);
  if (style === 'dot') return {dash: [unit / 10, unit * 3], dashOffset: 0, strokeCap: 2};
  return {dash: style === 'dash' ? [unit * 4, unit * 2.5] : [], dashOffset: 0, strokeCap: 1};
}

export const DEMO_DRAWING_PRESETS = Object.freeze({
  standard: '标准绘图', sketch: '手绘草图', warm: '暖色', blackWhite: '黑白',
});
const standardShapeFill = [228 / 255, 239 / 255, 250 / 255, 1];
const standardConnectorInk = [.1, .2, .3, 1];
const sketchInk = [47 / 255, 45 / 255, 43 / 255, 1];

export function resolveDemoDrawingPreset(preset, fonts) {
  if (!['standard', 'warm', 'blackWhite'].includes(preset)) throw new Error('未知的绘图预设');
  const enabled = preset !== 'standard';
  const {standard, sketch} = demoFontRoles(fonts);
  const font = enabled ? sketch ?? standard : standard ?? sketch;
  const shapeFill = enabled ? preset === 'warm' ? [1, 241 / 255, 214 / 255, 1] : [1, 1, 1, 1] : standardShapeFill;
  const connector = {
    enabled, roughness: enabled ? 1 : 0, fillKind: 'none', strokeEnabled: true,
    stroke: enabled ? sketchInk : standardConnectorInk,
  };
  return {
    shape: {...connector, fillKind: 'solid', fill: shapeFill, stroke: enabled ? sketchInk : shapeOutlineColor(shapeFill)},
    connector,
    text: {font: font?.id ?? null, color: enabled ? sketchInk : [0, 0, 0, 1]},
  };
}

const creationPaletteKeys = ['fill', 'fillKind', 'angle', 'gap', 'hatchWidth', 'stroke', 'strokeEnabled',
  'enabled', 'roughness', 'strokeWidth', 'strokeCap', 'opacity', 'dash', 'dashOffset'];
const creationPalette = values => Object.fromEntries(creationPaletteKeys.filter(key => values[key] !== undefined).map(key => [key, values[key]]));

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
  const defaults = async () => {
    const snapshot = await readDefaults();
    if (snapshot.available === false) throw new Error('绘图默认设置暂不可用');
    return creationPalette(snapshot.values);
  };
  const initialPalettes = current => ({
    other: current,
    shape: {...current, fill: standardShapeFill, fillKind: 'solid', stroke: shapeOutlineColor(standardShapeFill), strokeEnabled: true},
    connector: {...current, fillKind: 'none'},
    sticky: {...current, fill: [1, 235 / 255, 173 / 255, 1], fillKind: 'solid', strokeEnabled: false},
  });
  return {
    select: shape => enqueue(async () => {
      const next = shape === 'line' || shape === 'arrow' ? 'connector'
        : shape === 'sticky' ? 'sticky' : DEMO_SHAPES.some(choice => choice.id === shape) ? 'shape' : 'other';
      if (next === active) return;
      const current = await defaults();
      palettes ??= initialPalettes(current);
      await setDefaults(palettes[next]);
      palettes[active] = current;
      active = next;
    }),
    applyPreset: (preset, text) => enqueue(async () => {
      const [current, catalog] = await Promise.all([defaults(), text.fonts()]);
      const values = resolveDemoDrawingPreset(preset, catalog.entries);
      const existing = palettes ?? initialPalettes(current);
      const next = {...existing, [active]: current};
      next.shape = {...next.shape, ...values.shape};
      next.connector = {...next.connector, ...values.connector};
      const editsActive = active === 'shape' || active === 'connector';
      if (editsActive) await setDefaults(next[active]);
      try {
        await text.setCreationDefaults(values.text);
      } catch (error) {
        if (editsActive) await setDefaults(current);
        throw error;
      }
      palettes = next;
      matchShapeOutline = preset === 'standard';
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

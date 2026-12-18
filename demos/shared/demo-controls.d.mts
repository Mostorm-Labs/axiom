import type {AppearanceAPI, AppearancePatch, Color, ConnectorMarker, ConnectorRoute, FontEntry, TextCreationDefaults, TextFormat, AppearanceValues, BoardOverview, Controller, DocumentBackground, ImageExportOptions, InkBrushConfig, Revision, RuntimeState} from '../../sdk/api/axiom.mjs';

export interface DemoBrush {
  readonly id: 'round'|'marker'|'fountain'|'pencil'|'chalk'|'crayon'|'watercolor'|'laser';
  readonly label: string;
  readonly profileId: string;
  readonly revision: number;
}
export interface DemoTool {readonly id:string; readonly label:string; readonly runtimeTool:string; readonly toolCode:number;}
export interface DemoBoardAction {readonly id:string; readonly label:string;}
export interface DemoPressureSource {readonly id:1|2; readonly label:string;}
export interface DemoChoice {readonly id:string; readonly label:string;}
export const DEMO_BRUSHES: readonly DemoBrush[];
export const DEMO_DRAWING_TOOLS: readonly DemoTool[];
export const DEMO_BOARD_ACTIONS: readonly DemoBoardAction[];
export const DEMO_PRESSURE_SOURCES: readonly DemoPressureSource[];
export const DEMO_SHAPES: readonly (Choice<DemoShapeIcon | 'sticky'> & {shapeCode: number})[];
export const DEMO_GEOMETRY_TOOLS: readonly (Choice<DemoShapeIcon> & {shapeCode: number})[];
export const DEMO_CONNECTOR_ROUTES: readonly Choice<ConnectorRoute>[];
export const DEMO_CONNECTOR_MARKERS: readonly Choice<ConnectorMarker>[];
export type DemoLineStyle = 'solid' | 'dash' | 'dot';
export const DEMO_LINE_STYLES: readonly Choice<DemoLineStyle>[];
export function demoLineStyle(values: Pick<AppearanceValues, 'dash' | 'strokeCap'>): DemoLineStyle;
export function demoLineStylePatch(style: DemoLineStyle, width: number): AppearancePatch;
export type DemoDrawingPreset = 'standard' | 'warm' | 'blackWhite';
export const DEMO_DRAWING_PRESETS: Readonly<Record<DemoDrawingPreset | 'sketch', string>>;
export function resolveDemoDrawingPreset(preset: DemoDrawingPreset, fonts: readonly Pick<FontEntry, 'id' | 'family' | 'fallback'>[]): {
  shape: AppearancePatch; connector: AppearancePatch; text: TextCreationDefaults;
};
export const DEMO_POINT_HINT: string;
export const DEMO_SELECTION_MODES: readonly (DemoChoice & {readonly icon: 'select' | 'selectBox' | 'lasso'})[];
export const DEMO_ERASER_SIZES: readonly number[];
export function demoEraserSize(state?: RuntimeState): number;
export function selectDemoEraser(sdk: Pick<Controller,'readState'|'selectTool'|'setEraser'>,tool:'partialEraser'|'objectEraser'): Promise<void>;
export function demoClearKey(state?:RuntimeState): string | undefined;
export function demoClearInk(sdk: Pick<Controller,'readState'|'clearInk'|'undo'>,undoKey?:string): Promise<string | undefined>;
export const DEMO_ERASER_MODES: readonly DemoChoice[];
export const DEMO_PAPER_BACKGROUNDS: Readonly<Record<'parchment' | 'notebook', Readonly<{
  color: string; patternColor: string; opacity: number;
}>>>;
type Choice<Id> = {readonly id: Id; readonly label: string};
type Range = readonly [label: string, min: number, max: number, step: number];
export type DemoDockItem = 'hand' | 'select' | 'ink' | 'eraser' | 'shape' | 'text' | 'insert' | 'board' | 'properties';
export const DEMO_DOCK_ITEMS: readonly Choice<DemoDockItem>[];
export const DEMO_PRIMARY_TOOLS: readonly (Choice<Exclude<DemoDockItem, 'board' | 'properties'> | 'sticky' | 'table' | 'section'> & {readonly submenu:boolean})[];
export const DEMO_SAMPLE_VIDEO_ID: string;
export const DEMO_LANDSCAPE_TOOLS: readonly (Choice<Exclude<DemoDockItem, 'board' | 'properties' | 'eraser'> | 'sticky' | 'table' | 'section' | 'comment'> & {readonly submenu:boolean})[];
export type DemoSettingsTab = 'preferences' | 'appearance' | 'about';
export const DEMO_SETTINGS_TABS: readonly Choice<DemoSettingsTab>[];
export type DemoEditorPreferences = {pill:boolean; palette:'clear'|'mist'; preset:DemoDrawingPreset};
export function demoEditorPreferences(saved:unknown,defaultPill?:boolean): DemoEditorPreferences;
export function demoFirstPen(preset:DemoDrawingPreset): {id:'round'|'pencil';size:number};
export type DemoBuildDetails = {sdkSemver?:string; sdkVersion?:string; buildNumber?:number};
export function demoBuildRows(info?:DemoBuildDetails): [string,string][];
export type DemoDebugTab = 'parameters' | 'diagnostics' | 'drawing';
export const DEMO_DEBUG_TABS: readonly Choice<DemoDebugTab>[];
export const DEMO_INK_PREVIEW_MODES: readonly Choice<'canonical' | 'fixed'>[];
export const DEMO_INK_PREVIEW_TINT: Readonly<Color>;
export const DEMO_BOARD_CHROME: Readonly<Record<
  'create' | 'settings' | 'switchBoard' | 'menu' | 'title' | 'rename' | 'share' | 'parameters' | 'navigator' | 'map' | 'page'
  | 'brushSettings' | 'eraserSettings', string
>>;
export const DEMO_CACHE_PROFILE_LABELS: Readonly<Record<import('../../sdk/api/axiom.mjs').CacheProfileState['profile'], string>>;
export function describeDemoCacheLimits(limits: import('../../sdk/api/axiom.mjs').CacheProfileState['limits']): string;
export function describeDemoCacheUsage(usage: import('../../sdk/api/axiom.mjs').CacheUsageState): string;
export type DemoAppearance = 'light' | 'dark';
export const DEMO_PAPER_COLORS: readonly DemoChoice[];
export const DEMO_PAPER_PREVIEW_PATH: string;
export function demoPaperAppearance(color: Color): DemoAppearance;
export function demoPaperPaints(paper: DocumentBackground, mode: DemoAppearance): DocumentBackground;
export function demoPaperKey(paper: DocumentBackground): string;
export interface DemoPaperView {
  mode: DemoAppearance;
  appearance: DemoAppearance;
  displayed: DocumentBackground;
}
export function createDemoPaperView(sdk: Pick<Controller,'readBackground'|'setBackground'|'readBoardColorMode'|'setBoardColorMode'>): {
  readonly busy: boolean;
  preferredMode(paper: DocumentBackground, mode: DemoAppearance): DemoAppearance;
  refresh(initialMode?: DemoAppearance): Promise<DemoPaperView>;
  apply(displayed: DocumentBackground): Promise<DemoPaperView>;
  switchTheme(theme: DemoAppearance, localClick?: boolean): Promise<DemoPaperView>;
};
export type DemoChromeColors = Readonly<Record<
  'workspace' | 'surface' | 'edge' | 'rule' | 'control' | 'ink' | 'icon' | 'muted' | 'disabled' | 'active' | 'inverse'
  | 'tint' | 'tintEdge' | 'tintInk' | 'selection' | 'shade' | 'danger' | 'dangerBg', string
>>;
export const DEMO_CHROME_THEME: Readonly<Record<DemoAppearance, DemoChromeColors>>;
export const DEMO_DEBUG_THEME: typeof DEMO_CHROME_THEME;
export function demoCacheMetrics(limits: import('../../sdk/api/axiom.mjs').CacheProfileState['limits']): {label:string;value:string}[];
export function demoUsageMetrics(usage: import('../../sdk/api/axiom.mjs').CacheUsageState): {label:string;value:string}[];
export const DEMO_LANDSCAPE_THEME: typeof DEMO_CHROME_THEME;
export const DEMO_DESKTOP_TOOL_ICONS: Readonly<Partial<Record<DemoChromeIcon | 'page' | 'layers' | 'settings',string>>>;
export const DEMO_GEOMETRY_ICONS: Readonly<Record<DemoShapeIcon,string>>;
export const DEMO_BRUSH_GLYPHS: Readonly<Record<DemoBrush['id'], Readonly<{color:string; width:number}>>>;
export const DEMO_BRUSH_NIBS: Readonly<Record<DemoBrush['id'] | 'eraser', readonly [ink: string | null, outline: string]>>;
export type DemoPointer = 'select' | 'hand' | 'grabbing' | 'place';
export function demoToolCursor(id:DemoPointer, mode?:DemoAppearance):{hotX:number; hotY:number; svg:string; css:string};
export const DEMO_OBJECT_MENU: Readonly<Record<'copy'|'duplicate'|'cut'|'front'|'back'|'lock'|'unlock'|'section'|'enter'|'delete'|'paste'|'edit',readonly [string,string]>>;
export type DemoPenCursor = {id: DemoBrush['id'] | 'eraser' | DemoPointer; color: string; mode: DemoAppearance};
export function demoBrushCursor(id: string, accent?: string, mode?: DemoAppearance):
  {hotX: number; hotY: number; svg: string; css: string} | undefined;
export const DEMO_BRUSH_TRAY_OUTLINE_WIDTH: number;
export const DEMO_BRUSH_TRAY_INK_TIPS: Readonly<Partial<Record<DemoBrush['id'], string>>>;
export const DEMO_BRUSH_NIB_COLORS: Readonly<Record<DemoBrush['id'], string>>;
export const DEMO_SELECTION_ICON_PATHS: Readonly<Record<
  'chevron' | 'copy' | 'paste' | 'duplicate' | 'cut' | 'front' | 'back' | 'lock' | 'unlock' | 'delete' | 'group'
  | 'ungroup' | 'enter' | 'leave' | 'textColor' | 'textFormat' | 'alignment' | 'alignTop' | 'alignMiddle' | 'alignBottom'
  | 'fontStandard' | 'fontHanddrawn' | 'appearance' | 'actions' | 'video' | 'comment' | 'heading1' | 'heading2'
  | 'heading3' | 'body' | 'left' | 'center' | 'right' | 'bold' | 'italic' | 'underline' | 'strikethrough' | 'bulleted'
  | 'crop' | 'replace' | 'download' | 'done' | 'cancel' | 'addRow' | 'addColumn' | 'edit'
  | 'roughnessRegular' | 'roughnessLight' | 'roughnessStrong' | 'cornerSharp' | 'cornerSmall' | 'cornerLarge', string
>>;
type DemoShapeIcon = 'rectangle' | 'ellipse' | 'triangle' | 'line' | 'arrow' | 'diamond' | 'parallelogram';
export type DemoChromeIcon = 'menu' | 'parameters' | 'undo' | 'redo' | 'hand' | 'select' | 'ink' | 'eraser' | 'text'
  | 'sticky' | 'shape' | 'insert' | 'minus' | 'chevron' | 'fit' | 'map' | 'pages' | 'share' | 'sun' | 'moon'
  | 'stroke' | 'route' | 'fill' | 'position' | 'more' | 'selectBox' | 'lasso' | 'home' | 'close'
  | 'comment' | 'insertFile' | 'circledPlus' | 'pdf' | 'check' | 'chevronLeft' | 'chevronRight' | 'textColor' | 'textFormat' | 'unlock'
  | DemoBrush['id'] | DemoShapeIcon | 'table' | 'image' | 'section';
type DemoIconPath = readonly (readonly [x: number, y: number])[];
export const DEMO_CHROME_ICONS: Readonly<Record<DemoChromeIcon, readonly DemoIconPath[]>>;
export function demoIconSvg(icon: string, pixels: number, paint: {color: string; accent?: string; tilted?: boolean}): string | undefined;
export const DEMO_PARAMETER_ICONS: Readonly<Record<DemoParameterSection, DemoChromeIcon>>;
export const DEMO_MINIMAP_SIZE: Readonly<{width: number; height: number}>;
export const DEMO_LANDSCAPE_MINIMAP_SIZE: typeof DEMO_MINIMAP_SIZE;
export type DemoPageTab = 'pages' | 'comments' | 'sections';
export const DEMO_PAGE_TABS: readonly Choice<DemoPageTab>[];
export const DEMO_COMPACT_WIDTH: number;
export function demoLandscapeFooter(width: number, touch?: boolean): {
  trayWidth: number; overflow: ('fit' | 'zoom' | 'undo' | 'redo')[];
};
export function demoBoardTitle(value: string): string;
export function resolveDemoFontChoices(fonts: readonly Pick<FontEntry, 'id' | 'family' | 'fallback'>[]): DemoChoice[];
export function importDemoFonts(text: Pick<Controller['text'], 'importFont'>,
  readFont: (relativePath: string) => Promise<Uint8Array | null | undefined>): Promise<void>;
type ViewportState = Pick<RuntimeState, 'camera' | 'surface'>;
type WorldBounds = NonNullable<BoardOverview['bounds']>;
export function demoMinimapRequest(bounds: WorldBounds | null, generation: Revision, frame?: typeof DEMO_MINIMAP_SIZE): ImageExportOptions | null;
export function demoMinimapPoint(bounds: WorldBounds, x: number, y: number): [number, number];
export function demoMinimapViewport(bounds: WorldBounds, state: ViewportState): {left:number; top:number; width:number; height:number} | null;
export function demoPanToPoint(state: ViewportState, x: number, y: number): {x:number; y:number};
export const DEMO_INSERT_ITEMS: readonly Readonly<
  | (Choice<'sticky' | 'table' | 'section'> & {shapeCode: 5 | 6 | 7})
  | (Choice<'image'> & {shapeCode: null})
>[];
export const DEMO_BOARD_ZOOM: readonly Readonly<Choice<'out' | 'in'> & {factor: number}>[];
export const DEMO_ZOOM_PRESETS: readonly Choice<number>[];
export function demoZoomPreset(scale: number): number | undefined;
export const DEMO_BACKGROUND_MODES: readonly Choice<DocumentBackground['mode']>[];
export const DEMO_FILL_MODES: readonly Choice<AppearanceValues['fillKind']>[];
export const DEMO_QUICK_FILL_MODES: readonly Choice<Exclude<AppearanceValues['fillKind'], 'none'>>[];
export const DEMO_BRUSH_FAMILIES: Readonly<Record<DemoBrush['id'], InkBrushConfig['family']>>;
export type DemoBrushRange = 'size' | 'opacity' | 'colorAlpha' | 'thinning' | 'streamline' | 'smoothing'
  | 'startTaper' | 'endTaper' | 'markerAngle' | 'markerFlatness' | 'density' | 'textureScale'
  | 'deposition' | 'wetEdge' | 'laserTailLength' | 'laserFadeMs' | 'minWidthRatio' | 'maxWidthRatio';
type DemoBrushOption = Readonly<
  | {key: 'easing'; label: string; choices: readonly Choice<NonNullable<InkBrushConfig['easing']>>[]}
  | {key: 'pressureModel'; label: string; choices: readonly Choice<NonNullable<InkBrushConfig['pressureModel']>>[]}
  | {key: 'startCap' | 'endCap'; label: string}
>;
export const DEMO_BRUSH_RANGES: Readonly<Record<DemoBrushRange, Range>>;
export const DEMO_BRUSH_DESCRIPTIONS: Readonly<Record<DemoBrushRange | DemoBrushOption['key'] | 'pressureSource' | 'color', string>>;
export const DEMO_BRUSH_OPTION_FIELDS: readonly DemoBrushOption[];
export function resolveDemoBrushControls(config?: InkBrushConfig | null, brushId?: DemoBrush['id']): {
  pressure: boolean;
  ranges: readonly DemoBrushRange[];
  options: readonly DemoBrushOption[];
  hint: string;
};
export function resolveDemoRoundModes(
  available: readonly Pick<DemoBrush, 'profileId' | 'revision'>[], handdrawn?: DemoBrush,
): readonly (Choice<1 | 2> & Pick<DemoBrush, 'profileId' | 'revision'>)[];
export function demoBrushFieldBounds(field: DemoBrushRange, config: Required<InkBrushConfig>): readonly [number, number];
export function demoBrushFieldPatch(config: Required<InkBrushConfig>, field: DemoBrushRange, value: number): Partial<InkBrushConfig> | null;
export const DEMO_APPEARANCE_RANGES: Readonly<Record<
  'strokeWidth' | 'opacity' | 'roughness' | 'cornerRadius' | 'cornerRadiusValue' | 'gap' | 'hatchWidth' | 'angle', Range
>>;
export const DEMO_PARAMETER_SECTIONS: Readonly<Record<'stroke' | 'routing' | 'fill' | 'more' | 'text' | 'textColor' | 'actions', string>>;
export type DemoParameterSection = keyof typeof DEMO_PARAMETER_SECTIONS;
export const DEMO_QUICK_PARAMETERS: Readonly<Record<'strokeWidth' | 'roughness' | 'cornerRadius' | 'fontSize', readonly Choice<number>[]>>;
export const DEMO_ROUND_BRUSH_WIDTHS: readonly Choice<number>[];
export const DEMO_HIGHLIGHTER_WIDTHS: readonly Choice<number>[];
export const DEMO_FOUNTAIN_BRUSH_WIDTHS: readonly Choice<number>[];
export const DEMO_LANDSCAPE_BRUSH_WIDTHS: Readonly<Record<DemoBrush['id'], readonly Choice<number>[]>>;
export function createDemoBrushTray(brushes: Pick<Controller, 'selectBrush' | 'setBrushConfig'> & {
  readBrushConfig(): Required<InkBrushConfig> | null | Promise<Required<InkBrushConfig> | null>;
}, preferences?: {
  read(key: string): string | null | undefined;
  write(key: string, value: string): void;
}): {
  readColor(id: DemoBrush['id']): Color | undefined;
  restoreColor(id: DemoBrush['id'], config: Required<InkBrushConfig>): Promise<Required<InkBrushConfig> | null>;
  select(preset: DemoBrush, previousId?: DemoBrush['id']): Promise<Required<InkBrushConfig> | null>;
  patch(id: DemoBrush['id'] | undefined, makePatch: (config: Required<InkBrushConfig>) => Partial<InkBrushConfig> | null):
    Promise<Required<InkBrushConfig> | null>;
};
type DemoQuickColor = 'none' | `#${string}`;
export const DEMO_QUICK_COLORS: readonly Choice<DemoQuickColor>[];
export const DEMO_LANDSCAPE_QUICK_COLORS: typeof DEMO_QUICK_COLORS;
export const DEMO_INK_PALETTE: readonly Choice<`#${string}`>[];
export function demoPenColors(mode: DemoAppearance, scheme?: DemoEditorPreferences['palette']): typeof DEMO_INK_PALETTE;
export const DEMO_TEXT_ALIGNMENTS: readonly Choice<NonNullable<TextFormat['alignment']>>[];
export const DEMO_TEXT_FORMATS: readonly Choice<'bold' | 'italic' | 'underline' | 'strikethrough' | 'bulleted'>[];
export function demoBoardColor(color: Color, mode: DemoAppearance): Color;
export function demoBoardSwatch(value: DemoQuickColor, mode: DemoAppearance): DemoQuickColor;
export function demoBoardSwatch(value: string, mode: DemoAppearance): string;
export function demoQuickColor(color: Color, none?: boolean, mixed?: boolean): DemoQuickColor | undefined;
export function demoQuickSelection<T extends string | number>(options: readonly Choice<T>[], value: T | null | undefined, mixed?: boolean): T | undefined;
export function resolveDemoSelectionToolbar(selection: {count: number; kind: number}): 'shape' | 'connector' | 'text' | 'ink' | 'sticky' | 'image' | 'table' | null;
export function describeDemoImage(bytes: Uint8Array): {filename: string; mimeType: 'image/png' | 'image/jpeg' | 'image/webp'} | null;
export function positionDemoShapeToolbar(
  bounds: readonly [number, number, number, number] | null,
  transform: readonly [number, number, number, number, number, number],
  viewport: readonly [number, number, number, number],
  size: readonly [number, number],
  options?: {gapBelow?: number; panelSpace?: number; groupScope?: boolean},
): {x: number; y: number; placement: 'above' | 'below'; selection: [number, number, number, number]} | null;
export function resolveDemoBrushChoices(available?: readonly {profileId:string;revision:number}[]): DemoBrush[];
export function createDemoCreationAppearance(appearance: Pick<AppearanceAPI | Controller['appearance'], 'readDefaults' | 'setDefaults'>): {
  select(shape?: Parameters<Controller['selectShape']>[0]): Promise<void>;
  patch: AppearanceAPI['setDefaults'];
  applyPreset(preset: DemoDrawingPreset, text: {
    fonts(): {entries: FontEntry[]} | Promise<{entries: FontEntry[]}>;
    setCreationDefaults: Controller['text']['setCreationDefaults'];
  }): Promise<void>;
};

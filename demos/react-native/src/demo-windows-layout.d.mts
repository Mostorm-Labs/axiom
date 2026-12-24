export const landscapeChromeCells: readonly [32, 36, 40, 44];
export const landscapeChromeGap: number;
export type WindowsDockEdge = 'top' | 'right' | 'bottom' | 'left';
export type WindowsDockTool = 'hand' | 'select' | 'sticky' | 'shape' | 'comment' | 'table' | 'section' | 'text' | 'image';
export const windowsDockTools: readonly WindowsDockTool[];
export function windowsDockPreferences(saved: unknown): {edge:WindowsDockEdge; pinned:WindowsDockTool[]; penSlots:number | undefined};
export function windowsDockPin(pinned: readonly WindowsDockTool[], id: WindowsDockTool, replace?: WindowsDockTool): readonly WindowsDockTool[];
export function windowsDockEdgeAt(x:number,y:number,width:number,height:number):WindowsDockEdge;
export function windowsEditorDock(width: number, height?:number, edge?:WindowsDockEdge, pinned?:readonly WindowsDockTool[], penSlots?:number, headerWidth?:number, dense?:boolean): {
  edge:WindowsDockEdge; vertical:boolean; compact:boolean; phone:boolean; showHandle:boolean; penWidth:number;
  visiblePinned:WindowsDockTool[]; showSelect:boolean; showShape:boolean; historyTop:boolean; showPages:boolean;
  canPin:boolean; available:number; width:number; length:number;
  cell:number; penSlot:number; gap:number; thickness:number;
};
export function windowsDockFrame(layout: ReturnType<typeof windowsEditorDock>, width:number, height:number, gutter:number, bottom:number):
  {x:number;y:number;width:number;height:number};
export function windowsDockVisualFrame(frame:{x:number;y:number;width:number;height:number},edge:WindowsDockEdge):
  {x:number;y:number;width:number;height:number};
export function windowsEditorOverlayLayout(width:number,height:number,topInset:number,bottomInset:number,
  suppressed:boolean,leftInset?:number,rightInset?:number,rail?:{bottom:number;height:number;inputHeight:number;
    leftInset:number;rightInset:number;bottomDock:boolean}):
  {maxWidth:number;maxHeight:number;bottom:number;left:number;right:number;sameRow:boolean} | undefined;

export function tabletMenuFallback(selection: readonly [number, number, number, number], layout: {
  left: number; width: number; menuWidth: number; menuLeft: number; rightEdge: number;
  roomAbove: number; roomBelow: number; above: boolean;
}): {left: number; above: boolean} | undefined;

export function landscapeChromeMetrics(cell: number, editor?: boolean): Record<
  'cell' | 'brushCell' | 'toolGap' | 'railGap' | 'railHeight' | 'railShellHeight' | 'highlightHeight' | 'brushHeight' | 'brushPadding' | 'brushGap' |
  'colorWidth' | 'railInset' | 'railPadding' | 'toolPadding' | 'zoomWidth' | 'minimumZoomWidth' | 'pageLabelWidth' |
  'selectionMenuWidth' | 'selectionMenuSpace', number
>;

type NavigationCommand = 'fit' | 'zoom' | 'undo' | 'redo';

export function demoChromeMode(platform: string, width: number, height: number, touch: boolean):
  'desktop' | 'tablet' | 'compact';

export function compactLayout(width: number, height: number): Record<
  'header' | 'dock' | 'top' | 'bottom' | 'heightLimit' | 'penWidth' | 'sheetWidth' | 'settingsWidth', number
> & {fullHeightConsole:boolean};

export function layoutDemoChrome(width: number, height: number, toolCount: number, brushCount: number, options?: {
  editor?: boolean;
  headerWidth?: number;
  touchFooter?: {trayWidth: number; overflow: readonly NavigationCommand[]};
}): {
  chrome: ReturnType<typeof landscapeChromeMetrics>;
  gutter: number;
  topStacked: boolean;
  bottomStacked: boolean;
  titleWidth: number;
  headerWidth: number;
  toolWidth: number;
  historyWidth: number;
  toolScrollable: boolean;
  brushWidth: number;
  brushScrollable: boolean;
  navigationWidth: number;
  pageWidth: number;
  pageArrowsFit: boolean;
  overflow: NavigationCommand[];
};

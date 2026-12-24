export const landscapeChromeCells: readonly [32, 36, 40, 44];
export const landscapeChromeGap: number;
export function windowsEditorDock(width: number): {
  penWidth: number; phone: boolean; showSelect: boolean; showShape: boolean;
  historyTop: boolean; showPages: boolean; width: number;
};
export function windowsEditorOverlayLayout(width: number, height: number, topInset: number, bottomInset: number,
  suppressed: boolean): {maxWidth: number; maxHeight: number; bottom: number; side: number} | undefined;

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

export const landscapeChromeCells: readonly [32, 36, 40, 44];
export const landscapeChromeGap: number;

export function landscapeChromeMetrics(cell: number): Record<
  'cell' | 'railHeight' | 'railShellHeight' | 'highlightHeight' | 'brushHeight' | 'brushPadding' | 'brushGap' |
  'colorWidth' | 'railInset' | 'railPadding' | 'toolPadding' | 'zoomWidth' | 'minimumZoomWidth' | 'pageLabelWidth' |
  'selectionMenuWidth' | 'selectionMenuSpace', number
>;

type NavigationCommand = 'fit' | 'zoom' | 'undo' | 'redo';

export function layoutDemoChrome(width: number, height: number, toolCount: number, brushCount: number, options?: {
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
  toolScrollable: boolean;
  brushWidth: number;
  brushScrollable: boolean;
  navigationWidth: number;
  pageWidth: number;
  pageArrowsFit: boolean;
  overflow: NavigationCommand[];
};

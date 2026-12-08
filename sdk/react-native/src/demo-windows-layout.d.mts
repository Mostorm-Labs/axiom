export const landscapeChromeCells: readonly [32, 36, 40, 44];
export const landscapeChromeGap: number;

export function landscapeChromeMetrics(cell: number): Record<
  'cell' | 'railHeight' | 'railShellHeight' | 'highlightHeight' | 'brushHeight' | 'brushPadding' | 'brushGap' |
  'colorWidth' | 'railInset' | 'railPadding' | 'toolPadding' | 'zoomWidth' | 'minimumZoomWidth' | 'pageLabelWidth', number
>;

export function layoutWindowsDemo(width: number, height: number, toolCount: number, brushCount: number): {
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
  overflow: Array<'fit' | 'zoom' | 'undo' | 'redo'>;
};

export function layoutWebDemo(width: number, height: number, toolCount: number, brushCount: number,
  headerWidth: number, preferredBrushWidth: number): ReturnType<typeof layoutWindowsDemo>;

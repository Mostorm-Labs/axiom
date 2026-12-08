export const windowsChromeSizes: Readonly<Record<
  'cell' | 'brushCell' | 'colorWidth' | 'brushPadding' | 'gap' | 'toolGap' | 'toolPadding' | 'itemGap' |
  'headerPadding' | 'navigationPadding' | 'pagePadding' | 'pageLabel' | 'zoomMenu' | 'titleMin' | 'titleMax', number
>>;

export function layoutWindowsDemo(width: number, height: number, toolCount: number, brushCount: number): {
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
  overflow: Array<'fit' | 'zoom' | 'undo' | 'redo'>;
};

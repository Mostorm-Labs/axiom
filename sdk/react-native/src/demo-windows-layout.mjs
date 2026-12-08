export const landscapeChromeCells = Object.freeze([32, 36, 40, 44]);
export const landscapeChromeGap = 8;

export function landscapeChromeMetrics(cell) {
  return {
    cell, railHeight: cell + 2, railShellHeight: cell - 6, highlightHeight: cell - 12,
    brushHeight: cell + 12, brushPadding: 2.5, brushGap: 2, colorWidth: cell + 5,
    railInset: 1, railPadding: 4, toolPadding: 5, zoomWidth: cell + 20,
    minimumZoomWidth: cell + 12, pageLabelWidth: Math.max(30, cell - 8),
  };
}

export function layoutWindowsDemo(width, height, toolCount, brushCount) {
  // Fabric reports the measured window in DIPs after system display scaling.
  const cell = width < 760 || height < 400 ? 32
    : width < 1080 || height < 560 ? 36
      : width < 1520 || height < 760 ? 40 : 44;
  return layoutDemoChrome(width, height, cell, toolCount, brushCount);
}

export function layoutWebDemo(width, height, toolCount, brushCount, headerWidth, preferredBrushWidth) {
  return layoutDemoChrome(width, height, 44, toolCount, brushCount, {headerWidth, preferredBrushWidth});
}

function layoutDemoChrome(width, height, cell, toolCount, brushCount, options = {}) {
  const chrome = landscapeChromeMetrics(cell);
  const {railInset, railPadding, toolPadding, brushPadding, brushGap, colorWidth,
    pageLabelWidth, zoomWidth, minimumZoomWidth} = chrome;
  const gap = landscapeChromeGap;
  const gutter = width < 480 || height < 400 ? 8 : width < 1000 || height < 540 ? 14 : 20;
  const available = Math.max(1, width - 2 * gutter);
  const rails = 2 * (railInset + railPadding);
  const divider = 1;

  const fullToolWidth = toolCount * cell + divider + 2 * (railInset + toolPadding);
  const toolWidth = Math.min(available, fullToolWidth);
  const headerWidth = options.headerWidth ?? (3 * cell + rails);
  const headerSide = (available - toolWidth) / 2 - gap;
  const topStacked = headerSide < Math.max(3 * cell + 20, headerWidth);
  const titleWidth = Math.max(1, Math.min(215, topStacked ? available - headerWidth - gap : headerSide));

  // The eraser and color are outside the scrollable brush strip.
  const brushTrayExtras = cell + colorWidth + divider + 2 * brushPadding + 3 * brushGap + 2;
  const fullBrushWidth = brushCount * cell + brushTrayExtras;
  const minimumNavigation = cell + divider + minimumZoomWidth + rails;
  const fullPageWidth = 3 * cell + pageLabelWidth + divider + rails;
  const pageWidth = Math.max(1, Math.min(fullPageWidth, available - minimumNavigation - gap));
  const singleRowBrushSpace = available - 2 * (Math.max(pageWidth, minimumNavigation) + gap);
  // On the web we can show fewer brushes before moving the tray to a second row.
  const minimumBrushWidth = options.preferredBrushWidth === undefined
    ? fullBrushWidth : Math.min(fullBrushWidth, brushTrayExtras + 3 * cell);
  const preferredBrushWidth = Math.max(minimumBrushWidth, options.preferredBrushWidth ?? fullBrushWidth);
  const brushSpace = singleRowBrushSpace >= minimumBrushWidth
    ? Math.min(singleRowBrushSpace, preferredBrushWidth) : available;
  const brushWidth = Math.min(brushSpace, fullBrushWidth);
  const footerSide = (available - brushWidth) / 2 - gap;
  const bottomStacked = footerSide < Math.max(pageWidth, minimumNavigation);
  const navigationSpace = bottomStacked ? Math.max(1, available - pageWidth - gap) : footerSide;

  const commands = [['fit', cell], ['zoom', 2 * cell], ['redo', cell], ['undo', cell + divider]];
  let navigationWidth = cell + divider + zoomWidth + rails + commands.reduce((total, [, size]) => total + size, 0);
  const overflow = [];
  for (const [command, size] of commands) {
    if (navigationWidth <= navigationSpace) break;
    overflow.push(command);
    navigationWidth -= size;
  }

  return {chrome, gutter, topStacked, bottomStacked, titleWidth, headerWidth, toolWidth,
    toolScrollable: toolWidth < fullToolWidth, brushWidth, brushScrollable: brushWidth < fullBrushWidth,
    navigationWidth: Math.min(navigationWidth, navigationSpace), pageWidth, pageArrowsFit: pageWidth === fullPageWidth, overflow};
}

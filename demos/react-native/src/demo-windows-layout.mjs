export const landscapeChromeCells = Object.freeze([32, 36, 40, 44]);
export const landscapeChromeGap = 8;

// When an outward-opening palette would be cramped, keep its trigger fixed and
// use the taller side of the toolbar. Prefer the nearest clear side of the shape.
export function tabletMenuFallback(selection, {left, width, menuWidth, menuLeft, rightEdge, roomAbove, roomBelow, above}) {
  const outward = above ? roomAbove : roomBelow;
  if (outward >= menuWidth || outward >= Math.max(roomAbove, roomBelow)) return;
  const before = Math.min(left, selection[0]) - landscapeChromeGap - menuWidth;
  const after = Math.max(left + width, selection[2]) + landscapeChromeGap;
  const candidates = [before, after].filter(x => x >= landscapeChromeGap && x + menuWidth <= rightEdge);
  candidates.sort((a, b) => Math.abs(a - menuLeft) - Math.abs(b - menuLeft));
  return {left: candidates[0] ?? menuLeft, above: !above};
}

export function landscapeChromeMetrics(cell, editor = false) {
  // canvas.pen / 03-editor. The pen tray keeps its own 44-point rhythm, even on desktop.
  if (editor) return {
    cell, brushCell:44, railHeight:44, railShellHeight:44, highlightHeight:32,
    brushHeight:52, brushPadding:2.5, brushGap:2, colorWidth:49,
    railInset:1, railPadding:5, toolPadding:5, zoomWidth:64,
    minimumZoomWidth:54, pageLabelWidth:44, toolGap:cell===32 ? 3 : 0, railGap:2,
    selectionMenuWidth:5 * cell + 22, selectionMenuSpace:cell + 10,
  };
  return {
    brushCell:cell, toolGap:0, railGap:0,
    cell, railHeight: cell + 2, railShellHeight: cell - 6, highlightHeight: cell - 12,
    brushHeight: cell + 12, brushPadding: 2.5, brushGap: 2, colorWidth: cell + 5,
    railInset: 1, railPadding: 4, toolPadding: 5, zoomWidth: cell + 20,
    minimumZoomWidth: cell + 12, pageLabelWidth: Math.max(30, cell - 8),
    selectionMenuWidth: 5 * cell + 22, selectionMenuSpace: cell + 10,
  };
}

// RNW reserves bands around an HWND. Other hosts can overlay the controls.
export function demoChromeMode(platform, width, height, touch) {
  if (platform === 'windows') return 'desktop';
  if (width < 820 || (touch && width <= height)) return 'compact';
  if (platform === 'web' || platform === 'macos') return 'desktop';
  return touch ? 'tablet' : 'compact';
}

// Layout is relative to the safe viewport. Panels float above the same canvas.
export function compactLayout(width, height) {
  const header = 48, dock = 54;
  const top = 8 + header + 6, bottom = 16 + dock + 8;
  const available = Math.max(1, width - 16);
  return {
    header, dock, top, bottom, fullHeightConsole:height < 360, heightLimit: Math.max(1, height - top - bottom),
    penWidth: Math.min(460, available), sheetWidth: Math.min(368, available),
    settingsWidth: Math.min(300, available),
  };
}

export function layoutDemoChrome(width, height, toolCount, brushCount, {touchFooter, headerWidth, editor = false} = {}) {
  // Use CSS pixels or native layout points. Fabric has already applied display scaling.
  const cell = touchFooter ? 44 : editor ? 32
    : width < 760 || height < 400 ? 32
      : width < 1080 || height < 560 ? 36
        : width < 1520 || height < 760 ? 40 : 44;
  const chrome = landscapeChromeMetrics(cell,editor);
  const {railInset, railPadding, toolPadding, toolGap, railGap, brushCell, brushPadding, brushGap, colorWidth,
    pageLabelWidth, zoomWidth, minimumZoomWidth} = chrome;
  const gap = landscapeChromeGap;
  const gutter = width < 480 || height < 400 ? 8 : width < 1000 || height < 540 ? 14 : 20;
  const available = Math.max(1, width - 2 * gutter);
  const rails = 2 * (railInset + railPadding);
  const divider = 1;

  const fullToolWidth = toolCount * (cell + toolGap) + divider + 2 * (railInset + toolPadding);
  const toolWidth = Math.min(available, fullToolWidth);
  // Desktop editor uses 36 + 34 px buttons, a 2 px gap and 4 px on either side.
  headerWidth ||= editor ? (touchFooter ? 2 * cell + 8 : 80) : 2 * cell + rails;
  const headerSide = (available - toolWidth) / 2 - gap;
  const topStacked = headerSide < Math.max(3 * cell + 20, headerWidth);
  const titleWidth = Math.max(1, Math.min(215, topStacked ? available - headerWidth - gap : headerSide));

  // The eraser and color are outside the scrollable brush strip.
  const brushTrayExtras = brushCell + colorWidth + divider + 2 * brushPadding + 3 * brushGap + 2;
  const fullBrushWidth = brushCount * brushCell + brushTrayExtras;
  const minimumNavigation = cell + divider + minimumZoomWidth + rails + 2 * railGap;
  const minimumPageWidth = cell + pageLabelWidth + divider + rails + 2 * railGap;
  const fullPageWidth = minimumPageWidth + 2 * (cell + railGap);
  const pageArrowsFit = minimumNavigation + gap + fullPageWidth <= available;
  const pageWidth = pageArrowsFit ? fullPageWidth : Math.min(minimumPageWidth, Math.max(1, available - minimumNavigation - gap));
  const singleRowBrushSpace = available - 2 * (Math.max(pageWidth, minimumNavigation) + gap);
  const minimumBrushWidth = touchFooter || editor ? Math.min(fullBrushWidth, brushTrayExtras + 3 * brushCell) : fullBrushWidth;
  const brushSpace = singleRowBrushSpace >= minimumBrushWidth
    ? Math.min(singleRowBrushSpace, touchFooter?.trayWidth ?? fullBrushWidth) : available;
  // Fit a whole number of pen buttons between the fixed controls.
  const fittedBrushes = Math.floor((brushSpace - brushTrayExtras) / brushCell);
  const brushWidth = Math.min(brushSpace, fullBrushWidth, (touchFooter || editor) && fittedBrushes > 0
    ? brushTrayExtras + fittedBrushes * brushCell : fullBrushWidth);
  const footerSide = (available - brushWidth) / 2 - gap;
  const bottomStacked = footerSide < Math.max(pageWidth, minimumNavigation);
  const navigationSpace = bottomStacked ? Math.max(1, available - pageWidth - gap) : footerSide;

  const slot = cell + railGap;
  const commands = [['fit', slot], ...editor ? [] : [['zoom', 2 * slot]],
    ['undo', slot], ['redo', slot + divider + railGap]];
  let navigationWidth = minimumNavigation + zoomWidth - minimumZoomWidth + commands.reduce((total, [, size]) => total + size, 0);
  const overflow = editor ? ['zoom'] : [];
  for (const [command, size] of commands) {
    if (navigationWidth <= navigationSpace && !touchFooter?.overflow.includes(command)) break;
    overflow.push(command);
    navigationWidth -= size;
  }

  return {chrome, gutter, topStacked, bottomStacked, titleWidth, headerWidth, toolWidth,
    toolScrollable: toolWidth < fullToolWidth, brushWidth, brushScrollable: brushWidth < fullBrushWidth,
    navigationWidth: Math.min(navigationWidth, navigationSpace), pageWidth, pageArrowsFit, overflow};
}

export const landscapeChromeCells = Object.freeze([32, 36, 40, 44]);
export const landscapeChromeGap = 8;

// 02-editor responsive dock: retain the current pen and put secondary tools
// in More without changing their saved order or the active Runtime tool.
export function windowsEditorDock(width) {
  const visiblePens = width > 1260 ? 4.5 : width > 1100 ? 3.5 : width > 820 ? 2.5 : width > 550 ? 1.5 : 1;
  const phone = width <= 550;
  const showSelect = width > 730;
  const showShape = width > 930;
  const historyTop = width <= 1150;
  const penWidth = 44 * visiblePens;
  const toolCount = 1 + Number(showSelect) + Number(showShape);
  const dividers = phone ? 0 : 2;
  return {penWidth, phone, showSelect, showShape, historyTop, showPages: !phone,
    width: penWidth + toolCount * 46 + dividers * 17 + (toolCount + dividers) * 3 + 2 * 14};
}

// Optional editor overlay lives above the dock, between the header and bottom
// controls. An open panel or dialog owns that area until it closes.
export function windowsEditorOverlayLayout(width, height, topInset, bottomInset, suppressed) {
  const maxWidth = Math.min(560, Math.max(0, width - 32));
  const maxHeight = Math.max(0, height - topInset - bottomInset - 12);
  if (suppressed || maxWidth < 200 || maxHeight < 44) return undefined;
  return {maxWidth, maxHeight, bottom: bottomInset, side:16};
}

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
  const header = 48, dock = 68;
  const actions = 48;
  const top = 8 + header + 6, bottom = 16 + actions + 8 + dock + 8;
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
  const historyWidth = 2 * cell + divider + 3 * railGap;
  const toolWidth = Math.min(available, fullToolWidth);
  // Desktop editor uses 36 + 34 px buttons, a 2 px gap and 4 px on either side.
  headerWidth ||= editor ? (touchFooter ? 2 * cell + 8 : 80) : 2 * cell + rails;
  const titleWidth = Math.max(1, Math.min(215, available - headerWidth - gap));
  const topStacked = available - titleWidth - headerWidth < 3 * cell + 2 * gap;

  // The eraser and color are outside the scrollable brush strip.
  const brushTrayExtras = brushCell + colorWidth + divider + 2 * brushPadding + 3 * brushGap + 2;
  const fullBrushWidth = brushCount * brushCell + brushTrayExtras;
  const minimumNavigation = cell + divider + minimumZoomWidth + rails + 2 * railGap + historyWidth;
  const minimumPageWidth = cell + pageLabelWidth + divider + rails + 2 * railGap;
  const fullPageWidth = minimumPageWidth + 2 * (cell + railGap);
  const pageArrowsFit = minimumNavigation + gap + fullPageWidth <= available;
  const pageWidth = pageArrowsFit ? fullPageWidth : Math.min(minimumPageWidth, Math.max(1, available - minimumNavigation - gap));
  // The pen palette floats above the tools and has the full row to itself.
  const brushSpace = Math.min(available, touchFooter?.trayWidth ?? available);
  // Fit a whole number of pen buttons between the fixed controls.
  const fittedBrushes = Math.floor((brushSpace - brushTrayExtras) / brushCell);
  const brushWidth = Math.min(brushSpace, fullBrushWidth, (touchFooter || editor) && fittedBrushes > 0
    ? brushTrayExtras + fittedBrushes * brushCell : fullBrushWidth);
  const footerSide = (available - toolWidth) / 2 - gap;
  const bottomStacked = footerSide < Math.max(pageWidth, minimumNavigation);
  const navigationSpace = bottomStacked ? Math.max(1, available - pageWidth - gap) : footerSide;

  const slot = cell + railGap;
  const commands = [['fit', slot], ...editor ? [] : [['zoom', 2 * slot]]];
  let navigationWidth = minimumNavigation + zoomWidth - minimumZoomWidth + commands.reduce((total, [, size]) => total + size, 0);
  const overflow = editor ? ['zoom'] : [];
  for (const [command, size] of commands) {
    if (navigationWidth <= navigationSpace && !touchFooter?.overflow.includes(command)) break;
    overflow.push(command);
    navigationWidth -= size;
  }

  return {chrome, gutter, topStacked, bottomStacked, titleWidth, headerWidth, toolWidth, historyWidth,
    toolScrollable: toolWidth < fullToolWidth, brushWidth, brushScrollable: brushWidth < fullBrushWidth,
    navigationWidth: Math.min(navigationWidth, navigationSpace), pageWidth, pageArrowsFit, overflow};
}

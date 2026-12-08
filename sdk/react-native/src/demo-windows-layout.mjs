export const windowsChromeSizes = Object.freeze({
  cell: 36, brushCell: 44, colorWidth: 49, brushPadding: 3.5,
  gap: 8, toolGap: 3, toolPadding: 5, itemGap: 2,
  headerPadding: 4, navigationPadding: 5, pagePadding: 3, pageLabel: 44,
  zoomMenu: 64, titleMin: 179, titleMax: 215,
});

export function layoutWindowsDemo(width, height, toolCount, brushCount) {
  const {cell, brushCell, colorWidth, brushPadding, gap, toolGap, toolPadding, itemGap,
    headerPadding, navigationPadding, pagePadding, pageLabel, zoomMenu, titleMin, titleMax} = windowsChromeSizes;
  const gutter = width < 480 || height < 400 ? 8 : 20;
  const available = Math.max(1, width - 2 * gutter);
  const border = 2;
  const divider = 1;

  // The tool tray stays centered. Each edge needs its own clearance from it.
  const fullToolWidth = toolCount * (cell + toolGap) + divider + 2 * toolPadding + border;
  const toolWidth = Math.min(available, fullToolWidth);
  const headerWidth = 3 * cell + 2 * (itemGap + headerPadding) + border;
  const headerSide = (available - toolWidth) / 2 - gap;
  const topStacked = headerSide < Math.max(titleMin, headerWidth);
  const titleWidth = Math.max(1, Math.min(titleMax, topStacked ? available - headerWidth - gap : headerSide));

  const fullBrushWidth = (brushCount + 1) * brushCell + colorWidth + divider + 2 * (brushPadding + itemGap) + border;
  const brushWidth = Math.min(available, fullBrushWidth);
  const pageWidth = 3 * cell + pageLabel + divider + 4 * itemGap + 2 * pagePadding + border;
  const minimumNavigation = cell + divider + zoomMenu + 2 * (itemGap + navigationPadding) + border;
  const footerSide = (available - brushWidth) / 2 - gap;
  const bottomStacked = footerSide < Math.max(pageWidth, minimumNavigation);
  const navigationSpace = bottomStacked ? Math.max(1, available - pageWidth - gap) : footerSide;

  const commands = [['fit', cell + itemGap], ['zoom', 2 * (cell + itemGap)], ['undo', cell + itemGap],
    ['redo', cell + divider + 2 * itemGap]];
  let navigationWidth = commands.reduce((total, [, size]) => total + size, minimumNavigation);
  const overflow = [];
  for (const [command, size] of commands) {
    if (navigationWidth <= navigationSpace) break;
    overflow.push(command);
    navigationWidth -= size;
  }

  return {gutter, topStacked, bottomStacked, titleWidth, headerWidth, toolWidth,
    toolScrollable: toolWidth < fullToolWidth, brushWidth, brushScrollable: brushWidth < fullBrushWidth,
    navigationWidth: Math.min(navigationWidth, navigationSpace), pageWidth, overflow};
}

export const landscapeChromeCells = Object.freeze([32, 36, 40, 44]);
export const landscapeChromeGap = 8;

// 02-editor responsive dock: retain the current pen and put secondary tools
// in More without changing their saved order or the active Runtime tool.
export const windowsDockTools = Object.freeze(['hand','select','sticky','shape','comment','table','section','text','image']);
export function windowsDockPreferences(saved) {
  const edges = ['top','right','bottom','left'];
  const edge = edges.includes(saved?.edge) ? saved.edge : 'left';
  const pinned = Array.isArray(saved?.pinned) ? [...new Set(saved.pinned)].filter(id=>windowsDockTools.includes(id)).slice(0,8) : ['select','shape'];
  const penSlots = Number.isInteger(saved?.penSlots) && saved.penSlots >= 1 && saved.penSlots <= 9 ? saved.penSlots : undefined;
  return {edge,pinned,penSlots};
}
export function windowsDockPin(pinned, id, replace) {
  if (!windowsDockTools.includes(id)) return pinned;
  if (pinned.includes(id) && !replace) return pinned;
  const next = pinned.filter(value=>value!==id);
  const index = replace ? next.indexOf(replace) : -1;
  if (index >= 0) next.splice(index,1,id);
  else if (next.length < 8) next.push(id);
  else return pinned;
  return next;
}
export function windowsDockEdgeAt(x,y,width,height) {
  const distances = [['top',Math.max(0,y)],['right',Math.max(0,width-x)],
    ['bottom',Math.max(0,height-y)],['left',Math.max(0,x)]];
  return distances.reduce((a,b)=>b[1]<a[1]?b:a)[0];
}

export function windowsEditorDock(width, height = Infinity, preferredEdge = 'left', pinned = ['select','shape'], penSlots, headerWidth=156, dense=false) {
  const preferredVertical=preferredEdge==='left'||preferredEdge==='right';
  const verticalAvailable=height-(dense ? 238 : 254);
  const compact = width <= 550 || height <= 550 || preferredVertical && verticalAvailable < 216;
  const edge = compact ? 'bottom' : preferredEdge;
  const vertical = edge === 'left' || edge === 'right';
  const axis = vertical ? height : width;
  const visiblePens = 4;
  const phone = width <= 550;
  const showHandle = !compact && (vertical || axis > 640);
  const historyTop = compact || !vertical && width <= 1150;
  const sideReserve = width > 1150 ? Math.max(290,headerWidth+120) : 190;
  const available = compact ? Math.max(121,width-16) : vertical ? Math.max(121,Math.min(960,verticalAvailable))
    : Math.max(121,width-2*sideReserve);
  const cell = dense ? 46 : 54;
  const penSlot = dense ? 48 : 56;
  const base = 16 + cell + (showHandle ? (vertical ? 44 : 32) : 0) + (compact ? 0 : (dense ? 12 : 21) + 25);
  const requestedPenWidth = penSlot * (penSlots ?? visiblePens);
  const penWidth = compact ? penSlot : Math.max(penSlot,Math.min(requestedPenWidth,Math.floor((available-base)/penSlot)*penSlot));
  const candidates = vertical || axis > 930 ? pinned : axis > 730 ? pinned.filter(id=>id==='select') : [];
  const sidePinLimit=vertical && penWidth>4*penSlot ? 4 : 8;
  const gap = dense ? 6 : 8;
  const pinLength=items=>items.reduce((sum,id)=>sum+cell+(id==='select'?0:gap),0);
  const visiblePinned = [];
  if(!compact) for(const id of candidates.slice(0,sidePinLimit)) {
    if(base+penWidth+pinLength([...visiblePinned,id])>available)break;
    visiblePinned.push(id);
  }
  const length = penWidth + base + pinLength(visiblePinned);
  return {edge,vertical,compact,phone,showHandle,penWidth,visiblePinned,cell,penSlot,gap,thickness:dense?58:68,
    showSelect:visiblePinned.includes('select'),showShape:visiblePinned.includes('shape'),historyTop,showPages:!compact,
    canPin:!compact && visiblePinned.length===pinned.length && pinned.length<sidePinLimit && length+cell+gap<=available,
    available,width:length,length};
}

export function windowsDockFrame(layout, width, height, gutter, bottom) {
  const {length,thickness}=layout;
  if (layout.vertical) {
    const top=64, lower=bottom+52+(layout.historyTop?0:102);
    return {x:layout.edge==='left'?gutter:width-gutter-thickness,
      y:top+Math.max(0,(height-top-lower-length)/2),width:thickness,height:length};
  }
  return {x:layout.compact?width-gutter-length:(width-length)/2,
    y:layout.edge==='top'?(width<=1150?64:gutter):height-bottom-thickness,width:length,height:thickness};
}

// Source pen cells are 108 points deep; the tray shell is 68 points deep.
// This is the conservative visual bounds, not an HWND cutout or a hit region.
export function windowsDockVisualFrame(frame, edge) {
  const overhang=(edge==='top'||edge==='bottom'?frame.height:frame.width)===58?35:40;
  if(edge==='top')return {...frame,height:frame.height+overhang};
  if(edge==='bottom')return {...frame,y:frame.y-overhang,height:frame.height+overhang};
  if(edge==='left')return {...frame,width:frame.width+overhang};
  return {...frame,x:frame.x-overhang,width:frame.width+overhang};
}

// Center with the bottom rails when their horizontal gaps allow it. A bottom
// dock, insufficient horizontal room or a tall input moves it above the rail.
export function windowsEditorOverlayLayout(width,height,topInset,bottomInset,suppressed,leftInset=0,rightInset=0,rail) {
  const safeLeft=Math.max(16,leftInset),safeRight=Math.max(16,rightInset);
  const center=width/2;
  const rowLeft=Math.max(safeLeft,rail?.leftInset ?? 0),rowRight=Math.max(safeRight,rail?.rightInset ?? 0);
  const rowWidth=Math.min(560,Math.max(0,2*Math.min(center-rowLeft,center-rowRight)));
  const rowBottom=rail ? rail.bottom+(rail.height-rail.inputHeight)/2 : 0;
  const sameRow=!!rail && !rail.bottomDock && rowWidth>=200 && rowBottom>=8;
  if(sameRow) {
    const maxHeight=Math.max(0,height-topInset-rowBottom-12);
    if(suppressed || maxHeight<44)return undefined;
    return {maxWidth:rowWidth,maxHeight,bottom:rowBottom,left:0,right:0,sameRow:true};
  }
  const centered=Math.max(0,2*Math.min(width/2-safeLeft,width/2-safeRight));
  const canCenter=centered>=200;
  const left=canCenter?0:safeLeft,right=canCenter?0:safeRight;
  const maxWidth=Math.min(560,canCenter?centered:Math.max(0,width-left-right));
  const maxHeight=Math.max(0,height-topInset-bottomInset-12);
  if(suppressed || maxWidth<200 || maxHeight<44)return undefined;
  return {maxWidth,maxHeight,bottom:bottomInset,left,right,sameRow:false};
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

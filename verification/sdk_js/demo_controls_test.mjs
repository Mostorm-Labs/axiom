import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import test from 'node:test';
import {canvasMode,initialCanvasMode,windowsFlatToolbar} from '../../demos/react-native/src/windows-canvas-mode.mjs';

test('turns hide chrome once, respect manual visibility and ignore a previous completion timer', () => {
  const begin = {type:'begin',request:'first'};
  const end = {type:'end',request:'first',success:true};
  const hidden = canvasMode(initialCanvasMode,begin);
  assert.equal(hidden.mode,'auto');
  const restored = canvasMode(hidden,{type:'restore'});
  assert.equal(canvasMode(restored,begin).mode,'visible');
  assert.equal(canvasMode(hidden,{...end,success:false}).mode,'visible');
  const hold = canvasMode(hidden,end);
  assert.equal(hold.holding,true);
  const second = canvasMode(hold,{...begin,request:'second'});
  assert.equal(canvasMode(second,{type:'expire',request:'first'}),second);
  assert.equal(canvasMode(hold,{type:'expire',request:'first'}).mode,'visible');
  const manual = canvasMode(initialCanvasMode,{type:'hide'});
  assert.equal(canvasMode(canvasMode(manual,begin),end).mode,'manual');
});

test('the Windows flat toolbar stays centred clear of both header groups', () => {
  for (const width of [320,480,640,768,1024,1280,1920]) {
    const bar=windowsFlatToolbar(width,176,98,true,width<640?12:20);
    const count=3+bar.pens+Number(bar.eraser)+Number(bar.hand)+2*Number(bar.history);
    assert.ok(count*bar.cell+32<=bar.available);
    if (!bar.stacked) assert.ok((width-bar.available)/2 >= 196);
    if (width>=1280) assert.ok(bar.pens===8 && bar.hand && bar.eraser && bar.history);
  }
});

import {
  demoEditorPreferences, demoBuildRows, demoFirstPen,
  DEMO_BOARD_ACTIONS,
  DEMO_BRUSH_NIBS,
  DEMO_BRUSHES,
  DEMO_CHROME_ICONS,
  DEMO_QUICK_COLORS,
  DEMO_INK_PALETTE,
  DEMO_LANDSCAPE_QUICK_COLORS,
  demoBoardColor,
  createDemoPaperView, demoPaperAppearance, DEMO_PAPER_COLORS,
  demoBoardSwatch,
  demoPenColors,
  demoQuickColor,
  DEMO_DRAWING_TOOLS,
  DEMO_SHAPES,
  DEMO_SELECTION_MODES,
  DEMO_ERASER_MODES,
  DEMO_ERASER_SIZES, demoEraserSize, selectDemoEraser, demoClearInk, demoClearKey,
  resolveDemoBrushChoices,
} from '../../demos/shared/demo-controls.mjs';

test('both object palettes use exact black and white and keep no fill separate', () => {
  for (const choices of [DEMO_QUICK_COLORS,DEMO_LANDSCAPE_QUICK_COLORS]) {
    const byLabel = label => choices.find(choice => choice.label === label)?.id;
    assert.equal(byLabel('黑'),'#000000');
    assert.equal(byLabel('白'),'#ffffff');
    assert.equal(byLabel('无'),'none');
  }
});

test('paper, UI and ink use the visible background in sync and async controllers', async () => {
  assert.equal(DEMO_PAPER_COLORS.length, 6);
  assert.equal(demoPaperAppearance([.5,.5,.5,1]),'dark');
  assert.equal(demoPaperAppearance([.51,.51,.51,1]),'light');
  for (const asyncReads of [false,true]) {
    const initial = {mode:'grid',color:[1,1,1,1],patternColor:[.625,.75,.875,.75]};
    let paper = initial, mode = 'light', edits = 0;
    const read = v => asyncReads ? Promise.resolve(v) : v;
    const view = createDemoPaperView({
      readBackground:()=>read(paper), readBoardColorMode:()=>read(mode),
      setBackground:async p=>{edits++;paper=p;}, setBoardColorMode:async m=>{mode=m;},
    });
    assert.equal((await view.refresh()).appearance,'light');
    const dark = {...initial,color:[0,0,0,1]};
    assert.deepEqual((await view.apply(dark)).displayed,dark);
    const saved=paper;
    assert.equal(mode,'dark');
    paper=initial;
    assert.equal((await view.refresh()).appearance,'light');
    paper=saved;
    assert.equal((await view.refresh()).appearance,'dark');
    await view.switchTheme('light');
    assert.equal(edits,1);
    assert.deepEqual((await view.switchTheme('dark')).displayed,dark);
    for(const [color,theme] of [[[1,1,0,1],'light'],[[0,0,1,1],'dark']]) {
      const selected={...initial,color};
      const applied=await view.apply(selected);
      assert.equal(applied.appearance,theme);
      assert.deepEqual(applied.displayed.color,color);
      const other=theme==='dark'?'light':'dark';
      assert.equal((await view.switchTheme(other)).appearance,other);
      assert.deepEqual((await view.switchTheme(theme)).displayed.color,color);
    }
  }
});

test('board colors reflect HSL lightness and preserve hue, saturation and alpha', () => {
  const pairs = [
    ['#000000','#ffffff'], ['#474747','#b8b8b8'], ['#27303f','#c0c9d8'],
    ['#f4f4f5','#0a0a0b'], ['#101a31','#ced8ef'], ['#1f2937','#c8d2e0'],
    ['#0a3edb','#2458f5'], ['#e4effa','#05101b'], ['#ffeb3b','#c4b000'],
    ['#ff0022','#ff0022'], ['#000001','#fefeff'],
  ];
  const rgb = hex => [1,3,5].map(i=>parseInt(hex.slice(i,i+2),16)/255);
  for (const [from,to] of pairs) {
    assert.equal(demoBoardSwatch(from,'light'),from);
    assert.equal(demoBoardSwatch(from,'dark'),to);
    assert.equal(demoBoardSwatch(to,'dark'),from);
    const original = [...rgb(from),.4];
    const shown = demoBoardColor(original,'dark');
    assert.deepEqual(demoBoardColor(original,'light'),original);
    assert.equal(shown[3],.4);
    for (const i of [0,1,2]) {
      assert(Math.abs(shown[i]-rgb(to)[i])<1e-12);
      assert(Math.abs(demoBoardColor(shown,'dark')[i]-original[i])<1e-12);
    }
  }
  assert.equal(demoBoardSwatch('FFFFFF','dark'),'#000000');
  for (const input of ['none','invalid','#ffff','#12gg00']) assert.equal(demoBoardSwatch(input,'dark'),input);
});

test('all pen swatches and custom paint reflect lightness and round-trip without hue drift', () => {
  for (const scheme of ['clear','mist']) {
    const light=demoPenColors('light',scheme), dark=demoPenColors('dark',scheme);
    assert.deepEqual(light.map(c=>c.label),['黑','蓝','绿','黄','红']);
    assert.deepEqual(dark.map(c=>c.label),['白','蓝','绿','黄','红']);
    assert.equal(light[0].id,'#000000');
    assert.equal(dark[0].id,'#ffffff');
    for (const [i,{id}] of light.entries()) {
      assert.notEqual(dark[i].id,id);
      assert.equal(demoBoardSwatch(id,'dark'),dark[i].id);
      assert.equal(demoBoardSwatch(dark[i].id,'dark'),id);
    }
  }
  assert.equal(demoBoardSwatch('#303b61','dark'),'#9ea9cf');
  assert.equal(demoBoardSwatch('#9ea9cf','dark'),'#303b61');
  assert.equal(demoBoardSwatch('#00ff80','dark'),'#00ff80');
});

test('each ink and object swatch remains selectable after conversion through SDK float precision', () => {
  assert.deepEqual(DEMO_INK_PALETTE.slice(0,2).map(({id})=>id),['#ffffff','#000000']);
  for (const {id} of [...DEMO_INK_PALETTE,...DEMO_QUICK_COLORS.slice(1)]) {
    const authored = demoBoardSwatch(id,'dark');
    assert.equal(demoBoardSwatch(authored,'dark'),id);
    const read = [1,3,5].map(i=>Math.fround(parseInt(authored.slice(i,i+2),16)/255));
    const visible = demoBoardColor([...read,1],'dark');
    if (DEMO_QUICK_COLORS.some(c=>c.id===id)) assert.equal(demoQuickColor(visible),id);
  }
});

test('the landscape React Native demo has an image mask for every shared chrome glyph', () => {
  const source = readFileSync(new URL('../../demos/react-native/src/demo-icon-masks.ts', import.meta.url), 'utf8');
  const masks = new Set([...source.matchAll(/^  (\w+): \{uri: 'data:image\/png;base64,iVBORw0KGgo[^']+'\},$/gm)]
    .map(([, name]) => name));
  const tray = Object.entries(DEMO_BRUSH_NIBS).flatMap(([id, [tip]]) =>
    tip ? [`tray_${id}`, `tray_${id}Tip`] : [`tray_${id}`]);
  const expected = ['chevronUp', ...Object.keys(DEMO_CHROME_ICONS), ...tray];
  assert.deepEqual(expected.filter(name => !masks.has(name)), [],
    'Missing masks use native View transformations instead of the shared icon geometry');
});

test('Windows chrome draws the brush tip and rounded outline together at the requested pixel size', async () => {
  const {demoIconSvg} = await import('../../demos/shared/demo-controls.mjs');
  const document = demoIconSvg('chalk', 30, {color:'#202124', accent:'#2F9E44', tilted:true});
  assert.match(document, /width="30" height="30" viewBox="0 0 24 24"/);
  assert.ok(document.includes(DEMO_BRUSH_NIBS.chalk[0]));
  assert.ok(document.includes(DEMO_BRUSH_NIBS.chalk[1]));
  assert.match(document, /fill="#2F9E44"/);
  assert.match(document, /stroke="#202124"[^>]*stroke-linecap="round"[^>]*stroke-linejoin="round"/);
  assert.match(document, /rotate\(-45 12 12\)/);
  assert.equal(demoIconSvg('missing', 30, {color:'#202124'}), undefined);
});

test('Windows toolbars fit in DIP space across display resolutions and system scales', async () => {
  const {layoutDemoChrome} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  for (const [pixels, height] of [[1024, 768], [1366, 768], [1920, 1080], [2560, 1440], [3840, 2160]]) {
    for (const scale of [1, 1.25, 1.5, 1.75, 2, 2.5]) {
      const width = pixels / scale;
      const {gutter, bottomStacked, titleWidth, toolWidth, historyWidth, headerWidth,
        brushWidth, navigationWidth, pageWidth} = layoutDemoChrome(width, height / scale, 10, 8);
      const gap = 8;
      assert.ok(titleWidth + headerWidth + 2 * gutter + gap <= width);
      assert.ok(navigationWidth + pageWidth + 2 * gutter + gap <= width);
      assert.ok(brushWidth + 2 * gutter <= width);
      assert(navigationWidth > historyWidth);
      if (!bottomStacked) {
        assert.ok(toolWidth + 2 * (Math.max(navigationWidth, pageWidth) + gutter + gap) <= width);
      }
    }
  }
});

test('03-editor keeps the compact desktop rails and full touch targets independent of the pen sizes', async () => {
  const {layoutDemoChrome} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const {demoLandscapeFooter} = await import('../../demos/shared/demo-controls.mjs');
  const full = layoutDemoChrome(1536,960,10, 8,{editor:true});
  assert.deepEqual([full.toolWidth,full.headerWidth,full.brushWidth,full.navigationWidth,full.pageWidth],
    [363,80,459,218,161]);
  assert.deepEqual(full.overflow,['zoom']);
  for (const width of [820,900,1000,1180,1280,1366,1440,1536,1920]) {
    for (const touch of [false,true]) {
      const layout = layoutDemoChrome(width,820,10, 8,{editor:true,
        touchFooter:touch ? demoLandscapeFooter(width,true) : undefined});
      const {chrome,brushWidth,navigationWidth,pageWidth,headerWidth,toolWidth,gutter} = layout;
      assert.equal(chrome.cell,touch ? 44 : 32);
      assert.equal(headerWidth,touch ? 96 : 80);
      assert.equal((brushWidth-107)%44,0);
      assert(toolWidth+2*gutter<=width);
      assert(navigationWidth>=layout.historyWidth+chrome.cell+chrome.minimumZoomWidth);
      if (!layout.bottomStacked) assert(toolWidth+2*(Math.max(navigationWidth,pageWidth)+gutter+8)<=width);
      assert(layout.titleWidth+headerWidth+2*gutter+8<=width);
    }
  }
});

test('Windows editor dock folds secondary tools and keeps fixed pen targets at the design breakpoints', async () => {
  const {windowsEditorDock} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  for (const [width, pens, select, shape, historyTop, pages] of [
    [1920,4,true,true,false,true], [1260,4,true,true,false,true],
    [1150,4,true,true,true,true], [1100,4,true,true,true,true],
    [930,4,true,false,true,true], [820,4,true,false,true,true],
    [730,3,false,false,true,true], [550,1,false,false,true,false], [320,1,false,false,true,false],
  ]) {
    const dock = windowsEditorDock(width,Infinity,'bottom');
    assert.equal(dock.penWidth, pens * 56);
    assert.equal(dock.showSelect, select);
    assert.equal(dock.showShape, shape);
    assert.equal(dock.historyTop, historyTop);
    assert.equal(dock.showPages, pages);
    assert.ok(dock.width + 16 <= width);
  }
});

test('Windows tray artwork follows the editable source and uses each actual ink color', async () => {
  const {windowsPenDefaults,windowsPenSvg,windowsPenUri,windowsPenMatrix} = await import('../../demos/react-native/src/windows-pen-art.mjs');
  assert.deepEqual(windowsPenDefaults,{round:'#419CFF',marker:'#FFC338',fountain:'#A17AF5',crayon:'#FF6355',
    eraser:'#969BAD',pencil:'#000000',chalk:'#36D18F',watercolor:'#19B9EA',laser:'#FB517E'});
  for (const kind of ['round','marker','fountain','crayon','eraser','pencil','chalk','watercolor','laser']) {
    const idle=windowsPenSvg(kind,'#1256ab',false,false),selected=windowsPenSvg(kind,'#1256ab',false,true);
    assert.match(idle,/width="54" height="118" viewBox="0 0 54 118"/);
    assert.match(idle,/#1256ab/);assert.match(idle,/#E9ECF4/);
    assert.notEqual(idle,selected);
    assert.match(windowsPenSvg(kind,'#1256ab',true,false),/#393A42/);
    const uri=windowsPenUri(kind,'#1256ab',false,true,true);
    assert.equal(Buffer.from(uri.slice('axiom-demo-icon:'.length),'base64').toString(),selected);
  }
  const fountain=windowsPenSvg('fountain','#000000',false,true);
  assert.match(fountain,/M27 0l16 24-7 18h-18l-7-18z/);
  assert.match(fountain,/#F5F6FB/);assert.match(fountain,/#A5ADBD/);
  const map=(m,x,y)=>[m[0]*x+m[4]*y+m[12],m[1]*x+m[5]*y+m[13]];
  assert.deepEqual(map(windowsPenMatrix('left'),0,0),[108,0]);
  assert.deepEqual(map(windowsPenMatrix('left'),56,108),[0,56]);
  assert.deepEqual(map(windowsPenMatrix('right'),0,0),[0,56]);
  assert.deepEqual(map(windowsPenMatrix('right'),56,108),[108,0]);
  assert.deepEqual(map(windowsPenMatrix('top'),0,0),[56,108]);
  assert.deepEqual(map(windowsPenMatrix('top'),56,108),[0,0]);
  assert.equal(windowsPenMatrix('bottom'),undefined);
});

test('Windows shape entry uses all four editable fMvN9 paths and their stroke widths', async () => {
  const {windowsShapeSvg,windowsShapeUri}=await import('../../demos/react-native/src/windows-shape-icon.mjs');
  const svg=windowsShapeSvg('#212535');
  for(const value of ['M4.8 3.8h4.25','M17 3.25l3.8 6.75','M6.9 13.25l3.8 3.75','M20.4 17a3.4',
    'stroke-width="1.0725"','stroke-width="1.1625"','stroke-width="1.14"','stroke-width="1.125"'])assert.ok(svg.includes(value));
  assert.equal(Buffer.from(windowsShapeUri('#212535',true).slice('axiom-demo-icon:'.length),'base64').toString(),svg);
  assert.ok(windowsShapeSvg('#ffffff').includes('stroke="#ffffff"'));
});

test('Windows editor input aligns with bottom rails or clears a bottom dock', async () => {
  const {windowsEditorOverlayLayout} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  assert.deepEqual(windowsEditorOverlayLayout(1536,960,64,136,false),
    {maxWidth:560,maxHeight:748,bottom:136,left:0,right:0,sameRow:false});
  assert.deepEqual(windowsEditorOverlayLayout(320,700,64,136,false),
    {maxWidth:288,maxHeight:488,bottom:136,left:0,right:0,sameRow:false});
  assert.deepEqual(windowsEditorOverlayLayout(600,700,64,120,false,136,16),
    {maxWidth:328,maxHeight:504,bottom:120,left:0,right:0,sameRow:false});
  assert.deepEqual(windowsEditorOverlayLayout(320,700,64,120,false,70,16),
    {maxWidth:234,maxHeight:504,bottom:120,left:70,right:16,sameRow:false});
  const rail={bottom:20,height:44,inputHeight:54,leftInset:172,rightInset:189,bottomDock:false};
  assert.deepEqual(windowsEditorOverlayLayout(1536,960,64,136,false,136,0,rail),
    {maxWidth:560,maxHeight:869,bottom:15,left:0,right:0,sameRow:true});
  assert.deepEqual(windowsEditorOverlayLayout(1024,720,64,136,false,136,0,rail),
    {maxWidth:560,maxHeight:629,bottom:15,left:0,right:0,sameRow:true});
  assert.equal(windowsEditorOverlayLayout(1536,960,64,136,false,0,0,{...rail,bottomDock:true}).bottom,136);
  assert.equal(windowsEditorOverlayLayout(320,700,64,136,false,0,0,rail).sameRow,false);
  assert.equal(windowsEditorOverlayLayout(1536,960,64,136,false,0,0,{...rail,inputHeight:90}).sameRow,false);
  assert.equal(windowsEditorOverlayLayout(1024,720,64,120,true),undefined);
  assert.equal(windowsEditorOverlayLayout(320,220,64,120,false),undefined);
});

test('Windows 200% compact dock fits four brushes, select, shape and side history', async () => {
  const {windowsEditorDock,windowsDockFrame} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const {windowsPenOverlayFrame,windowsPenSvg} = await import('../../demos/react-native/src/windows-pen-art.mjs');
  const dock=windowsEditorDock(1280,672,'left',undefined,undefined,80,true);
  assert.deepEqual(dock.visiblePinned,['select','shape']);
  assert.equal(dock.penWidth,4*48);
  const frame=windowsDockFrame(dock,1280,672,14,20);
  assert(frame.y+frame.height+8+82<=672-20-38);
  const svg=windowsPenSvg('fountain','#A17AF5',false,true);
  for(const side of ['top','right','bottom','left']) {
    const bounds=side==='top'||side==='bottom'?[12,12,224,108]:[12,12,108,224];
    const [x,y,w,h,items]=JSON.parse(windowsPenOverlayFrame(side,bounds,[{offset:0,raise:35,svg}]));
    assert.equal(items[0][6],svg);
    const [a,b,c,d,tx,ty]=items[0];
    const tip=[x+27*a+tx,y+27*b+ty];
    assert.deepEqual(tip,{top:[40,119],left:[119,40],right:[13,40],bottom:[40,13]}[side]);
    assert.equal(Math.min(w,h),44);
  }
});

test('Windows dock preserves its preferred edge and pins across compact layouts', async () => {
  const {windowsDockPreferences,windowsDockPin,windowsDockEdgeAt,windowsEditorDock,windowsDockFrame,windowsDockVisualFrame} =
    await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const prefs=windowsDockPreferences({edge:'left',pinned:['select','shape','select','invalid'],penSlots:7});
  assert.deepEqual(prefs,{edge:'left',pinned:['select','shape'],penSlots:7});
  assert.equal(windowsDockPreferences(undefined).edge,'left');
  for (const edge of ['top','right','bottom','left']) assert.equal(windowsDockPreferences({edge}).edge,edge);
  assert.equal(windowsEditorDock(1536,960).edge,'left');
  assert.equal(windowsEditorDock(1536,960).penWidth,4*56);
  assert.equal(windowsEditorDock(500,960).edge,'bottom');
  const pinned=windowsDockPin(prefs.pinned,'text');
  assert.deepEqual(pinned,['select','shape','text']);
  assert.deepEqual(windowsDockPin(pinned,'table','shape'),['select','table','text']);
  assert.equal(windowsDockEdgeAt(2,350,1000,700),'left');
  assert.equal(windowsDockEdgeAt(998,350,1000,700),'right');
  assert.equal(windowsDockEdgeAt(500,2,1000,700),'top');
  assert.equal(windowsDockEdgeAt(500,698,1000,700),'bottom');
  for(const edge of ['top','right','bottom','left']) {
    const full=windowsEditorDock(1536,960,edge,pinned,7);
    const frame=windowsDockFrame(full,1536,960,20,20);
    const visual=windowsDockVisualFrame(frame,edge);
    if(edge==='top')assert.deepEqual(visual,{...frame,height:frame.height+40});
    if(edge==='bottom')assert.deepEqual(visual,{...frame,y:frame.y-40,height:frame.height+40});
    if(edge==='left')assert.deepEqual(visual,{...frame,width:frame.width+40});
    if(edge==='right')assert.deepEqual(visual,{...frame,x:frame.x-40,width:frame.width+40});
    assert.equal(full.edge,edge);
    assert.equal(full.vertical,edge==='left'||edge==='right');
    assert(frame.x>=20 && frame.y>=20 && frame.x+frame.width<=1516 && frame.y+frame.height<=940);
    assert(full.length<=full.available);
    const compact=windowsEditorDock(500,960,edge,pinned,7);
    assert.equal(compact.edge,'bottom');assert.equal(compact.compact,true);
    assert.deepEqual(pinned,['select','shape','text']);
    assert.equal(windowsEditorDock(1536,960,edge,pinned,7).edge,edge);
  }
  assert.equal(windowsEditorDock(1024,550,'left',pinned).compact,true);
  assert.equal(windowsEditorDock(1024,551,'left',pinned).edge,'left');
  assert.equal(windowsEditorDock(1024,551,'left',pinned).showHandle,true);
  assert.equal(windowsEditorDock(1024,720,'left',pinned).historyTop,false);
  for(const width of [551,600,731,1024,1536]) for(const height of [551,600,720,960]) {
    const side=windowsEditorDock(width,height,'left');
    const frame=windowsDockFrame(side,width,height,20,20);
    assert.equal(side.historyTop,false);
    assert(frame.y+frame.height+8+94<=height-20-44);
  }
  assert.equal(windowsEditorDock(1536,500,'left',pinned).historyTop,true);
  const eight=['hand','select','sticky','shape','comment','table','section','text'];
  assert.strictEqual(windowsDockPin(eight,'text'),eight);
  assert.strictEqual(windowsDockPin(eight,'image'),eight);
  assert.deepEqual(windowsDockPin(eight,'image','shape'),['hand','select','sticky','image','comment','table','section','text']);
  assert.deepEqual(windowsDockPin(eight,'text','shape'),['hand','select','sticky','text','comment','table','section']);
  assert.equal(windowsEditorDock(1920,1200,'bottom',eight,9).visiblePinned.length,8);
  assert.equal(windowsEditorDock(1920,1800,'left',eight,9).visiblePinned.length,4);
  assert.equal(windowsEditorDock(1920,1800,'left',eight,4).visiblePinned.length,8);
});

test('Windows keeps the landscape rail proportions while sizing to resolution and display scaling', async () => {
  const {layoutDemoChrome} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const full = layoutDemoChrome(1920, 1080, 10, 8);
  const {cell, railHeight, railShellHeight, brushHeight} = full.chrome;
  assert.deepEqual([cell, railHeight, railShellHeight, brushHeight], [44, 46, 38, 56]);
  assert.deepEqual([full.toolWidth, full.headerWidth, full.brushWidth, full.pageWidth], [453, 98, 459, 179]);
  assert.equal(full.topStacked, false);
  assert.equal(full.bottomStacked, false);
  assert.deepEqual(full.overflow, []);
  for (const [width, height, scale, expectedCell] of [[1920, 1080, 1.5, 40], [1920, 1080, 2, 36], [1366, 768, 2, 32]]) {
    const {chrome, navigationWidth} = layoutDemoChrome(width / scale, height / scale, 10, 8);
    assert.equal(chrome.cell, expectedCell);
    assert.ok(navigationWidth >= chrome.cell + chrome.minimumZoomWidth + 11);
  }
  assert.equal(layoutDemoChrome(1920, 360, 10, 8).chrome.cell, 32);
});

test('tight Windows windows keep both tool trays reachable and fold only the zoom controls that do not fit', async () => {
  const {layoutDemoChrome} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const full = layoutDemoChrome(1920, 1040, 10, 8);
  assert.deepEqual(full.overflow, []);
  const wide = layoutDemoChrome(960, 520, 10, 8);
  assert.equal(wide.bottomStacked, false);
  assert.deepEqual(wide.overflow, ['fit']);
  const twoRows = layoutDemoChrome(540, 520, 10, 8);
  assert.equal(twoRows.topStacked, false);
  assert.equal(twoRows.bottomStacked, true);
  assert.deepEqual(twoRows.overflow, []);
  const snapped = layoutDemoChrome(320, 520, 10, 8);
  assert.equal(snapped.toolScrollable, true);
  assert.ok(snapped.brushScrollable);
  assert.equal(snapped.toolWidth, 304);
  assert.equal(snapped.brushWidth, 304);
  assert.deepEqual(snapped.overflow, ['fit','zoom']);
  assert.ok(layoutDemoChrome(270, 520, 10, 8).toolScrollable);
});

test('touch Demo packs whole pens with reachable eraser, color and side rails', async () => {
  const {layoutDemoChrome} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  const {demoLandscapeFooter} = await import('../../demos/shared/demo-controls.mjs');
  for (const [width, height, pens, stacked] of [
    [1280, 680, 5, false], [1180, 820, 5, false], [736, 924, 3, true], [390, 844, 3, true], [280, 720, 3, true],
  ]) {
    const {chrome, toolWidth, historyWidth, brushWidth, brushScrollable, bottomStacked, gutter, navigationWidth, pageWidth} =
      layoutDemoChrome(width, height, 10, 8, {touchFooter:demoLandscapeFooter(width, true), headerWidth:174});
    assert.equal(chrome.cell, 44);
    assert.equal(chrome.selectionMenuWidth, 242);
    assert.equal(brushWidth, 107 + 44 * pens);
    assert(navigationWidth > historyWidth);
    assert.equal(brushScrollable, pens < 8);
    assert.equal(bottomStacked, stacked);
    assert.ok(navigationWidth + pageWidth + 2 * gutter + 8 <= width);
    if (!stacked) assert.ok(toolWidth + 2 * (Math.max(navigationWidth, pageWidth) + gutter + 8) <= width);
  }
  const {brushWidth, overflow} = layoutDemoChrome(1180, 820, 10, 8, {touchFooter:demoLandscapeFooter(1180, true)});
  assert.equal(brushWidth, 327);
  assert.deepEqual(overflow, ['fit', 'zoom']);
  assert.equal(layoutDemoChrome(1180, 820, 10, 8).chrome.cell, 40);
});

test('tablet selection menu clears the object and the right panel on a short landscape canvas', async () => {
  const {tabletMenuFallback} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  // S65: 3840 x 2040 physical canvas pixels at density 3. The first palette would show one row.
  const layout = {left:488, width:234, menuWidth:242, menuLeft:440,
    rightEdge:1272, roomAbove:64, roomBelow:402, above:true};
  const left = tabletMenuFallback([416,220,794,469], layout);
  assert.ok(left.left >= 8 && left.left + layout.menuWidth < 416);
  assert.equal(left.above,false);
  const right = tabletMenuFallback([80,220,415,469], {...layout,left:131,menuLeft:165,rightEdge:900});
  assert.ok(right.left > 415 && right.left + layout.menuWidth <= 900);
  const narrow = tabletMenuFallback([80,220,850,469], {...layout,rightEdge:900});
  assert.deepEqual(narrow,{left:440,above:false});
  const lower = tabletMenuFallback([80,220,850,469],
    {...layout,rightEdge:900,above:false,roomBelow:64,roomAbove:402});
  assert.deepEqual(lower,{left:440,above:true});
  assert.equal(tabletMenuFallback([416,310,794,469], {...layout,roomAbove:300}),undefined);
});

test('shared demo control model exposes Pen, Marker, Fountain Pen, Pencil and the remaining brush choices', () => {
  assert.deepEqual(DEMO_BRUSHES.map(({profileId}) => profileId), [
    'round-handdrawn', 'highlighter-compact-v1', 'fountain-pen-v1', 'pencil-compact-v1', 'chalk-compact-v1',
    'crayon-wax-v1', 'watercolor-lite-v1', 'laser-transient',
  ]);
  assert.deepEqual(DEMO_BRUSHES.map(({revision})=>revision), [7,1,10,4,6,8,4,3]);
  assert.deepEqual(DEMO_DRAWING_TOOLS.map(({id}) => id), [
    'ink', 'text', 'objectEraser', 'partialEraser', 'select', 'hand',
  ]);
  assert.deepEqual(DEMO_BOARD_ACTIONS.map(({id}) => id), [
    'undo', 'redo', 'fit', 'background', 'export', 'detach',
  ]);
  assert.deepEqual(DEMO_SHAPES.map(({id}) => id), ['rectangle', 'ellipse', 'triangle', 'line', 'arrow', 'sticky', 'diamond', 'parallelogram']);
  assert.deepEqual(DEMO_SELECTION_MODES.map(({id}) => id), ['point', 'rectangle', 'lasso']);
  assert.deepEqual(DEMO_ERASER_MODES.map(({id}) => id), ['objectEraser', 'partialEraser']);
});

test('both hosts can render the same dock and insertion choices in order', async () => {
  const {DEMO_DOCK_ITEMS, DEMO_INSERT_ITEMS, DEMO_BACKGROUND_MODES, DEMO_FILL_MODES} =
    await import('../../demos/shared/demo-controls.mjs');
  assert.deepEqual(DEMO_DOCK_ITEMS?.map(({id}) => id), [
    'hand', 'select', 'ink', 'eraser', 'shape', 'text', 'insert', 'board', 'properties',
  ]);
  assert.deepEqual(DEMO_INSERT_ITEMS.map(({id}) => id), ['sticky', 'table', 'image', 'section']);
  assert.deepEqual(DEMO_BACKGROUND_MODES.map(({id}) => id), ['plain', 'dots', 'grid', 'parchment', 'notebook']);
  assert.deepEqual(DEMO_FILL_MODES.map(({id}) => id), ['none', 'solid', 'hachure', 'crosshatch']);
});

test('flowchart presets apply drawing styles before the host imports its fonts', async () => {
  const {DEMO_SHAPES, resolveDemoDrawingPreset} = await import('../../demos/shared/demo-controls.mjs');
  assert.equal(DEMO_SHAPES.find(shape => shape.id === 'diamond')?.shapeCode, 8);
  assert.equal(DEMO_SHAPES.find(shape => shape.id === 'parallelogram')?.shapeCode, 9);
  const catalog = [
    {family: 'Noto Sans CJK SC', id: '1'.repeat(32)},
    {family: 'Excalifont', id: '2'.repeat(32), fallback: '3'.repeat(32)},
    {family: 'Xiaolai', id: '3'.repeat(32)},
  ];
  assert.equal(resolveDemoDrawingPreset('standard', catalog).shape.enabled, false);
  assert.equal(resolveDemoDrawingPreset('warm', catalog).connector.roughness, 1);
  assert.deepEqual(resolveDemoDrawingPreset('blackWhite', catalog).shape.fill, [1, 1, 1, 1]);
  assert.equal(resolveDemoDrawingPreset('warm', catalog).text.font, '2'.repeat(32));
  assert.equal(resolveDemoDrawingPreset('warm', catalog.slice(0, 1)).text.font, catalog[0].id);
  assert.equal(resolveDemoDrawingPreset('warm', []).text.font, null);
});

test('the sketch preset keeps Excalifont when Xiaolai cannot be used', async () => {
  const {resolveDemoDrawingPreset, resolveDemoFontChoices} = await import('../../demos/shared/demo-controls.mjs');
  const noto = {id: '0202fc00000000000000000000000000', family: 'Noto Sans CJK SC'};
  const xiaolai = {id: '1103fc00000000000000000000000000', family: 'Xiaolai'};
  const withXiaolai = {id: '1203fc00000000000000000000000000', family: 'Excalifont', fallback: xiaolai.id};
  const withNoto = {id: '1303fc00000000000000000000000000', family: 'Excalifont', fallback: noto.id};
  assert.equal(resolveDemoDrawingPreset('warm', [noto, withNoto]).text.font, withNoto.id);
  assert.equal(resolveDemoDrawingPreset('warm', [noto, {...xiaolai, family: ''}, withXiaolai, withNoto]).text.font,
    withNoto.id);
  assert.equal(resolveDemoDrawingPreset('blackWhite', [{...noto, family: ''}, withNoto]).text.font, null);
  assert.equal(resolveDemoDrawingPreset('warm', [noto, xiaolai, withXiaolai, withNoto]).text.font, withXiaolai.id);
  assert.deepEqual(resolveDemoFontChoices([noto, withNoto]), [
    {id: noto.id, label: 'Noto Sans CJK SC'},
    {id: withNoto.id, label: 'NearHub 手绘'},
  ]);
});

test('both hosts share the board navigation layout, title and minimap math', async () => {
  const {DEMO_PRIMARY_TOOLS, DEMO_PAGE_TABS, demoBoardTitle, demoMinimapPoint, demoMinimapRequest, demoMinimapViewport, demoPanToPoint} =
    await import('../../demos/shared/demo-controls.mjs');
  assert.deepEqual(DEMO_PRIMARY_TOOLS?.map(({id}) => id), ['hand', 'select', 'ink', 'eraser', 'text', 'sticky', 'shape', 'table', 'section', 'insert']);
  assert.deepEqual(DEMO_PRIMARY_TOOLS.find(tool=>tool.id==='select'),{id:'select',label:'点选',submenu:false});
  assert.deepEqual(DEMO_PAGE_TABS?.map(({id}) => id), ['pages', 'comments', 'sections']);
  assert.equal(demoBoardTitle('  '), '无名称');
  assert.equal(demoBoardTitle('  Sprint board  '), 'Sprint board');

  const state = {surface: {width: 400, height: 200}, camera: {scale: 2, x: -200, y: -100}};
  for (const [content, landscape] of [
    [[0, 0, 600, 300], [0, -37.5, 600, 337.5]],
    [[100, 50, 160, 350], [-110, 50, 370, 350]],
  ]) {
    const {bounds, scale, ...options} = demoMinimapRequest(content, '7');
    assert.deepEqual(bounds, landscape);
    assert.equal(Math.ceil((bounds[2] - bounds[0]) * scale), 240);
    assert.equal(Math.ceil((bounds[3] - bounds[1]) * scale), 150);
    assert.deepEqual(options, {padding: 0, includePattern: false, generation: '7'});
  }
  assert.equal(demoMinimapRequest(null, '7'), null);
  assert.deepEqual(demoMinimapPoint([-110, 50, 370, 350], .5, .5), [130, 200]);
  assert.deepEqual(demoMinimapPoint([-110, 50, 370, 350], -.25, 1.5), [-110, 350]);
  assert.deepEqual(demoMinimapViewport([0, 0, 400, 200], state), {left: .25, top: .25, width: .5, height: .5});
  assert.equal(demoMinimapViewport([0, 0, 50, 50], state), null);
  assert.deepEqual(demoPanToPoint(state, 300, 150), {x: 200, y: 100});
});

test('landscape controls use absolute zoom choices and keep the compact tool vocabulary', async () => {
  const controls = await import('../../demos/shared/demo-controls.mjs');
  assert.deepEqual(controls.DEMO_LANDSCAPE_TOOLS?.map(({id}) => id),
    ['hand', 'select', 'ink', 'text', 'sticky', 'shape', 'table', 'section', 'insert', 'comment']);
  assert.deepEqual(controls.DEMO_ZOOM_PRESETS.map(({id}) => id), [.5, .67, 1, 2]);
  assert.equal(controls.demoZoomPreset(Math.fround(.67)), .67);
  assert.equal(controls.demoZoomPreset(.669), undefined);
});

test('brush width shortcuts include each preset’s nominal size', async () => {
  const {DEMO_LANDSCAPE_BRUSH_WIDTHS: widths} = await import('../../demos/shared/demo-controls.mjs');
  for (const [id, expected] of Object.entries({
    round: [4, 8, 12, 16, 20], marker: [12, 18, 24, 32, 40],
    fountain: [2, 4, 8, 12, 16], pencil: [12, 16, 20, 24, 28], crayon: [12, 18, 24, 32, 40],
  })) assert.deepEqual(widths[id].map(choice => choice.id), expected, id);
  for (const [id, nominalSize] of Object.entries({chalk: 12, watercolor: 40, laser: 16})) {
    assert.deepEqual(widths[id].map(choice => choice.id),
      [.5,.75,1,1.25,1.5].map(ratio => nominalSize * ratio), id);
  }
});

test('landscape navigation folds commands in order as the centered tray shrinks', async () => {
  const {demoLandscapeFooter} = await import('../../demos/shared/demo-controls.mjs');
  for (const [width, trayWidth, overflow] of [
    [1366, 459, []],
    [1240, 459, []],
    [1200, 435, ['fit']],
    [1150, 405, ['fit', 'zoom']],
    [1060, 351, ['fit', 'zoom', 'undo']],
    [1030, 333, ['fit', 'zoom', 'undo', 'redo']],
    [820, 207, ['fit', 'zoom', 'undo', 'redo']],
  ]) {
    assert.deepEqual(demoLandscapeFooter(width), {trayWidth, overflow});
  }
});

test('the touch footer gives navigation less space and shows whole pen buttons', async () => {
  const {demoLandscapeFooter} = await import('../../demos/shared/demo-controls.mjs');
  for (const [width, pens, overflow] of [
    [1440, 8, []],
    [1366, 8, ['fit', 'zoom']],
    [1280, 5, ['fit', 'zoom']],
    [1180, 5, ['fit', 'zoom']],
    [1110, 4, ['fit', 'zoom']],
    [1060, 4, ['fit', 'zoom', 'undo']],
    [1030, 4, ['fit', 'zoom', 'undo', 'redo']],
    [820, 3, ['fit', 'zoom', 'undo', 'redo']],
  ]) {
    assert.deepEqual(demoLandscapeFooter(width, true), {trayWidth:107 + 44 * pens, overflow});
  }
});

test('the brush tray restores each pen’s own width and color', async () => {
  const {createDemoBrushTray} = await import('../../demos/shared/demo-controls.mjs');
  const available = {
    Pen: {family:1, size:16, color:[.1, .2, .9, 1]},
    Marker: {family:2, size:24, color:[1, 1, 0, .8], opacity:.45},
  };
  let config = {...available.Pen};
  const runtime = {
    readBrushConfig: () => config,
    selectBrush: async name => { config = {...available[name]}; },
    setBrushConfig: async next => { config = next; },
  };
  const saved = new Map();
  const preferences = {read: key => saved.get(key), write: (key,value) => saved.set(key,value)};
  const owner = createDemoBrushTray(runtime, preferences);
  const pen = {id:'round', profileId:'Pen', revision:6};
  const marker = {id:'marker', profileId:'Marker', revision:1};
  config = {...config, size:9.25};
  await owner.select(marker, pen.id);
  assert.deepEqual(config.color, [1, 1, 0, .8]);
  await owner.patch(marker.id, brush => ({color:[.4, .3, .2, brush.color[3]]}));
  config = {...config, size:32};
  await owner.select(pen, marker.id);
  assert.deepEqual(config, {family:1, size:9.25, color:[.1, .2, .9, 1]});
  await owner.patch(pen.id, () => ({color:[.2, .1, .6, .5]}));
  await owner.select(marker, pen.id);
  assert.deepEqual(config, {family:2, size:32, color:[.4, .3, .2, .8], opacity:.45});
  assert.deepEqual(owner.readColor(pen.id), [.2, .1, .6, .5]);

  const reopened = createDemoBrushTray(runtime, preferences);
  await reopened.select(pen);
  assert.deepEqual(config.color, [.2, .1, .6, .5]);
  assert.deepEqual(reopened.readColor(marker.id), [.4, .3, .2, .8]);
});

test('shared brush controls distinguish family, version and pressure source', async () => {
  const {DEMO_BRUSH_RANGES, resolveDemoBrushControls} = await import('../../demos/shared/demo-controls.mjs');
  const marker = resolveDemoBrushControls({family: 2, version: 2, pressureSource: 1});
  assert.ok(marker.ranges.includes('markerAngle'));
  assert.deepEqual(marker.options.map(({key}) => key), ['easing', 'pressureModel', 'startCap', 'endCap']);
  const chalk = resolveDemoBrushControls({family: 3, version: 2, pressureSource: 2});
  assert.ok(chalk.ranges.includes('density'));
  assert.deepEqual(chalk.options.map(({key}) => key), ['easing', 'startCap', 'endCap']);
  assert.deepEqual(resolveDemoBrushControls({family: 3, version: 1, pressureSource: 1}).options, []);
  assert.deepEqual(resolveDemoBrushControls({family: 3, version: 1}).ranges,
    ['size', 'opacity', 'colorAlpha', 'density', 'textureScale']);
  const laser = resolveDemoBrushControls({family: 6, pressureSource: 1});
  assert.equal(laser.pressure, false);
  assert.deepEqual(laser.ranges, ['size', 'opacity', 'colorAlpha', 'laserTailLength', 'laserFadeMs']);
  assert.deepEqual(laser.options, []);
  assert.deepEqual(DEMO_BRUSH_RANGES.laserFadeMs.slice(1), [50, 10000, 1]);
});

test('brush controls expose Alpha and width limits while honoring fixed-width and material profiles', async () => {
  const {resolveDemoBrushControls} = await import('../../demos/shared/demo-controls.mjs');
  for (const family of [1, 2, 3, 4, 5]) {
    const controls = resolveDemoBrushControls({family, version: 2, roundMode: 2, pressureSource: 1});
    for (const field of ['colorAlpha', 'minWidthRatio', 'maxWidthRatio']) {
      assert.ok(controls.ranges.includes(field), `family ${family} must expose ${field}`);
    }
    assert.equal(controls.ranges.includes('smoothing'), family <= 2);
  }
  const regular = resolveDemoBrushControls({family: 1, version: 1, roundMode: 1}, 'round');
  assert.deepEqual(regular.ranges, ['size', 'opacity', 'colorAlpha']);
  assert.equal(regular.pressure, false);
  const laser = resolveDemoBrushControls({family: 6, version: 1});
  assert.deepEqual(laser.ranges, ['size', 'opacity', 'colorAlpha', 'laserTailLength', 'laserFadeMs']);
});

test('demo offers startup faces and prefers the loaded CJK and handwriting fallback faces', async () => {
  const {resolveDemoFontChoices} = await import('../../demos/shared/demo-controls.mjs');
  const sc = {id: '0202fc00000000000000000000000000', family: 'Noto Sans CJK SC'};
  const legacy = {id: '1003fc00000000000000000000000000', family: 'Excalifont'};
  const fallback = {id: '1103fc00000000000000000000000000', family: 'Xiaolai'};
  const handwriting = {id: '1203fc00000000000000000000000000', family: 'Excalifont', fallback: fallback.id};
  assert.deepEqual(resolveDemoFontChoices([fallback, legacy, handwriting, sc]), [
    {id: sc.id, label: 'Noto Sans CJK SC'},
    {id: handwriting.id, label: 'NearHub 手绘'},
  ]);
  const latin = {id: 'bd33d3f01e91dea357eb3d95bbcfd0f5', family: 'Noto Sans'};
  assert.deepEqual(resolveDemoFontChoices([latin, legacy]), [
    {id: latin.id, label: 'Noto Sans Latin'},
    {id: legacy.id, label: 'NearHub 手绘'},
  ]);
  assert.deepEqual(resolveDemoFontChoices([sc, legacy]), [
    {id: sc.id, label: 'Noto Sans CJK SC'},
    {id: legacy.id, label: 'NearHub 手绘'},
  ]);
  assert.deepEqual(resolveDemoFontChoices([fallback]), []);
});

test('brush choices select the highest available package revision deterministically', () => {
  const choices = resolveDemoBrushChoices([
    {profileId: 'crayon-wax-v1', revision: 2},
    {profileId: 'round-handdrawn', revision: 3},
    {profileId: 'round-handdrawn', revision: 4},
    {profileId: 'laser-transient', revision: 1},
  ]);
  assert.deepEqual(choices.map(({profileId, revision}) => [profileId, revision]), [
    ['round-handdrawn', 4], ['crayon-wax-v1', 2], ['laser-transient', 1],
  ]);
});

test('demo creation defaults preserve a separate palette for shapes, arrows, and sticky notes', async () => {
  const {createDemoCreationAppearance} = await import('../../demos/shared/demo-controls.mjs');
  const color = (r, g, b) => [r / 255, g / 255, b / 255, 1];
  const originalStroke = color(28, 40, 56);
  let values = {fill: color(64, 140, 217), fillKind: 'hachure', stroke: originalStroke, strokeEnabled: true,
    roughness: 1, angle: -45, gap: 8, hatchWidth: 1};
  const defaults = createDemoCreationAppearance({
    readDefaults: async () => ({values}),
    setDefaults: async patch => { values = {...values, ...patch}; },
  });

  await defaults.select('rectangle');
  assert.deepEqual(values.fill, color(228, 239, 250));
  assert.deepEqual(values.stroke, color(111, 155, 199));
  assert.equal(values.fillKind, 'solid');
  await defaults.patch({fill: color(216, 240, 224), roughness: 2});
  assert.ok(values.stroke[1] > values.stroke[0] && values.stroke[1] > values.stroke[2]);
  const customStroke = color(121, 69, 134), customFill = color(252, 234, 212);
  await defaults.patch({stroke: customStroke});
  await defaults.patch({fill: customFill, fillKind: 'crosshatch', angle: 30, gap: 10, hatchWidth: 1.25});

  await defaults.select('arrow');
  assert.deepEqual(values.stroke, originalStroke);
  assert.equal(values.fillKind, 'none');
  await defaults.select('sticky');
  assert.deepEqual(values.fill, color(255, 235, 173));
  assert.equal(values.strokeEnabled, false);
  await defaults.patch({fillKind: 'hachure', angle: 15, gap: 5, hatchWidth: 2});
  await defaults.select('ellipse');
  assert.deepEqual(values.fill, customFill);
  assert.deepEqual(values.stroke, customStroke);
  assert.equal(values.strokeEnabled, true);
  assert.equal(values.roughness, 2);
  assert.deepEqual([values.fillKind,values.angle,values.gap,values.hatchWidth], ['crosshatch',30,10,1.25]);
});

test('React Native demo consumes the shared control model and reads native brush state asynchronously', async () => {
  const source = await (await import('node:fs/promises')).readFile(new URL('../../demos/react-native/example.tsx', import.meta.url), 'utf8');
  for (const token of [
    'DEMO_BOARD_ACTIONS', 'DEMO_DRAWING_TOOLS', 'DEMO_PRESSURE_SOURCES', 'DEMO_SHAPES', 'DEMO_POINT_HINT', 'DEMO_ERASER_MODES', 'resolveDemoBrushChoices',
    'await controller.brushPresets()', 'await controller.readBrushConfig()', 'state?.eraserMode',
  ]) assert.match(source, new RegExp(token.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')));
});

test('Web demo consumes the same shape, selection and eraser vocabularies', async () => {
  const source = await (await import('node:fs/promises')).readFile(new URL('../../demos/web/example.html', import.meta.url), 'utf8');
  for (const token of [
    'DEMO_SHAPES', 'DEMO_POINT_HINT', 'DEMO_ERASER_MODES',
    'DEMO_GEOMETRY_TOOLS.map', 'DEMO_ERASER_MODES.map',
  ]) assert.match(source, new RegExp(token.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')));
});

test('shared shape toolbar follows camera projection and moves below a shape near the top', async () => {
  const {positionDemoShapeToolbar} = await import('../../demos/shared/demo-controls.mjs');
  const matrix = [2, 0, 0, 2, 5, 10];
  const viewport = [8, 8, 492, 392];
  const toolbar = [200, 44];
  assert.deepEqual(positionDemoShapeToolbar([50, 80, 150, 120], matrix, viewport, toolbar),
    {x: 105, y: 84, placement: 'above', selection: [105, 170, 305, 250]});
  assert.deepEqual(positionDemoShapeToolbar([0, 0, 80, 31], matrix, viewport, toolbar),
    {x: 8, y: 96, placement: 'below', selection: [5, 10, 165, 72]});
  assert.deepEqual(positionDemoShapeToolbar([50, 50, 150, 90], matrix, viewport, toolbar,
    {gapBelow:44, panelSpace:47}),
    {x: 105, y: 234, placement: 'below', selection: [105, 110, 305, 190]});
  assert.equal(positionDemoShapeToolbar([50, -100, 150, -30], matrix, viewport, toolbar), null);
});

test('group editing toolbar stays above the scope or pins to the top of the usable viewport', async () => {
  const {positionDemoShapeToolbar} = await import('../../demos/shared/demo-controls.mjs');
  const place = bounds => positionDemoShapeToolbar(bounds,[2,0,0,2,10,20],[8,60,492,500],[100,40],
    {groupScope:true,panelSpace:54});
  assert.deepEqual(place([40,100,200,250]),
    {x:200,y:144,placement:'above',selection:[90,220,410,520]});
  assert.equal(place([0,20,160,140]).y,60);
  assert.equal(place([-100,100,80,220]).x,39);
  for (const bounds of [null,[0,400,150,500],[1000,100,1200,300]]) {
    assert.deepEqual([place(bounds).x,place(bounds).y],[200,60]);
  }
});

test('selection toolbar keeps the same DIP gaps when the Windows viewport or camera changes', async () => {
  const {positionDemoShapeToolbar} = await import('../../demos/shared/demo-controls.mjs');
  const selection = [400, 280, 610, 375];
  const size = [298, 52];
  const options = {gapBelow:44, panelSpace:54};
  for (const dpi of [1, 1.5]) {
    const viewport = [8, 72, 1920 / dpi - 8, 1008 / dpi - 100];
    const upper = positionDemoShapeToolbar(selection, [1.2, 0, 0, 1.2, 40, -230], viewport, size, options);
    const lower = positionDemoShapeToolbar(selection, [1.2, 0, 0, 1.2, -40, 60], viewport, size, options);
    assert.equal(upper.placement, 'below');
    assert.equal(upper.y - upper.selection[3], 44);
    assert.equal(lower.placement, 'above');
    assert.equal(lower.selection[1] - lower.y - size[1], 42);
    assert.equal(upper.x - lower.x, 80);
  }
});

test('Web and native use the compact shell on phones and portrait tablets', async () => {
  const {demoChromeMode} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  for (const [width,height] of [[320,622],[390,844],[580,622],[736,924],[810,400]]) {
    for (const platform of ['ios','android','web','macos']) {
      assert.equal(demoChromeMode(platform, width, height, false), 'compact');
    }
    assert.equal(demoChromeMode('windows',width,height,false),'desktop');
  }
  for (const platform of ['ios','android','web']) {
    assert.equal(demoChromeMode(platform, 900, 1200, true), 'compact');
  }
  assert.equal(demoChromeMode('web', 1180, 820, true), 'desktop');
  assert.equal(demoChromeMode('macos', 1200, 740, false), 'desktop');
  for (const platform of ['ios','android']) {
    assert.equal(demoChromeMode(platform, 1180, 820, true), 'tablet');
    assert.equal(demoChromeMode(platform, 820, 1180, true), 'compact');
    assert.equal(demoChromeMode(platform, 820, 580, false), 'compact');
  }
});

test('narrow panels respect both rails and keep 44 point targets even at 320 wide', async () => {
  const {compactLayout} = await import('../../demos/react-native/src/demo-windows-layout.mjs');
  for (const [width,height] of [[320,622],[390,844],[580,622],[768,1024],[820,1180],[700,290]]) {
    const {header, dock, top, bottom, heightLimit, penWidth, sheetWidth, settingsWidth, fullHeightConsole} = compactLayout(width,height);
    assert.equal(fullHeightConsole, height < 360);
    assert(header >= 44 && dock >= 44);
    assert(top >= header + 8 && bottom >= dock + 8 && top + heightLimit + bottom <= height);
    for (const w of [penWidth,sheetWidth,settingsWidth]) assert(w <= width - 16 && w >= 5 * 44 + 24);
  }
});

test('editor preferences validate stored options and leave the active board independent', () => {
  const prefs = demoEditorPreferences({chrome:'short',palette:'morandi',preset:'blackWhite'});
  assert.deepEqual(prefs,{pill:false,palette:'mist',preset:'blackWhite'});
  assert.deepEqual(demoEditorPreferences({pill:true,preset:'missing',palette:'missing'}),{pill:true,palette:'clear',preset:'standard'});
  assert.deepEqual(demoFirstPen(prefs.preset),{id:'pencil',size:2});
  assert.deepEqual(demoFirstPen('standard'),{id:'round',size:4});
  assert.deepEqual(demoBuildRows({sdkSemver:'2.3.0',sdkVersion:'2.3.0.0',buildNumber:0}),
    [['SDK 版本','2.3.0'],['Build 号','0']]);
  assert.equal(demoBuildRows({sdkVersion:'1.0.0.7'})[0][1],'1.0.0.7');
});

test('eraser activation retains a supported diameter and defaults to 24', async () => {
  assert.deepEqual(DEMO_ERASER_SIZES,[24,40,56,72,80]);
  const calls=[];
  let state={tool:0,eraserDiameter:18};
  const sdk={
    readState:async()=>state,
    selectTool:async tool=>calls.push(tool),
    setEraser:async options=>calls.push(options),
  };
  await selectDemoEraser(sdk,'partialEraser');
  state={tool:2,eraserDiameter:72};
  assert.equal(demoEraserSize(state),72);
  await selectDemoEraser(sdk,'objectEraser');
  assert.deepEqual(calls,['partialEraser',{mode:2,diameter:24},{mode:1,diameter:72}]);
});

test('clear rejects empty boards, pending input and stale undo buttons', async () => {
  const calls=[];
  const state={documentId:'A',target:{runtimeEpoch:'9'},inkStrokeCount:0,canUndo:true,generation:'9007199254740993'};
  const sdk={
    readState:()=>({...state}),
    clearInk:async()=>{calls.push('clear');state.generation='9007199254740994';state.inkStrokeCount=0;},
    undo:async()=>calls.push('undo'),
  };
  await demoClearInk(sdk);
  state.inkStrokeCount=3;
  state.activeContacts=1;
  await demoClearInk(sdk);
  state.activeContacts=0;
  state.pending={intents:[{}]};
  await demoClearInk(sdk);
  state.pending=undefined;
  assert.deepEqual(calls,[]);
  const key=await demoClearInk(sdk);
  assert.equal(key,demoClearKey(state));
  state.documentId='B';
  await demoClearInk(sdk,key);
  state.documentId='A';
  state.generation='9007199254740995';
  await demoClearInk(sdk,key);
  state.inkStrokeCount=1;
  await demoClearInk(sdk,key);
  assert.deepEqual(calls,['clear']);
});

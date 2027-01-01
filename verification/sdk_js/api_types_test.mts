import {createRuntime,createController,createAnchorLayer,AxiomError,type DynamicFont,type LoadedFont,type FontRestoreResult,type FontLoadProgress,type AnchorRect,type Color,type RuntimeStartupProgress,type WasmTransferProgress} from '../../sdk/web/axiom.mjs';
function onStartupProgress(event: RuntimeStartupProgress) {
  if (event.phase === 'loading') {
    const bytes: number = event.decoded.loadedBytes;
    const total: number | null = event.decoded.totalBytes;
    const asset: 'axiom.wasm' = event.asset;
    const transfer: WasmTransferProgress = event.transfer;
    if (transfer.source === 'network') {
      const netLoaded: number | null = transfer.loadedBytes;
      const netTotal: number | null = transfer.totalBytes;
      void [netLoaded, netTotal];
    } else if (transfer.source === 'cache') {
      const cacheLoaded: 0 = transfer.loadedBytes;
      const cacheTotal: 0 = transfer.totalBytes;
      void [cacheLoaded, cacheTotal];
    } else {
      const unknownSource: 'unknown' = transfer.source;
      const unknownLoaded: null = transfer.loadedBytes;
      const unknownTotal: null = transfer.totalBytes;
      void [unknownSource, unknownLoaded, unknownTotal];
    }
    // @ts-expect-error top-level loadedBytes moved under decoded
    void event.loadedBytes;
    void [bytes, total, asset, transfer];
  } else {
    const initPhase: 'initializing' = event.phase;
    // @ts-expect-error only loading events carry decoded bytes
    void event.decoded;
    // @ts-expect-error only loading events carry transfer progress
    void event.transfer;
    void initPhase;
  }
  // @ts-expect-error downloading phase was renamed to loading
  if (event.phase === 'downloading') void event;
}
const networkPartial: WasmTransferProgress = {source: 'network', loadedBytes: null, totalBytes: 5_500_000};
const networkComplete: WasmTransferProgress = {source: 'network', loadedBytes: 5_500_000, totalBytes: 5_500_000};
const cacheHit: WasmTransferProgress = {source: 'cache', loadedBytes: 0, totalBytes: 0};
const unknownTransfer: WasmTransferProgress = {source: 'unknown', loadedBytes: null, totalBytes: null};
// @ts-expect-error cached transfer bytes must be 0
const invalidCache: WasmTransferProgress = {source: 'cache', loadedBytes: 1, totalBytes: 0};
// @ts-expect-error unknown transfer bytes must be null, never 0
const invalidUnknown: WasmTransferProgress = {source: 'unknown', loadedBytes: 0, totalBytes: null};
void [networkPartial, networkComplete, cacheHit, unknownTransfer, invalidCache, invalidUnknown];
void createRuntime({mount:document.createElement('div'),onStartupProgress});
const sdk=await createRuntime({mount:document.createElement('div'),permission:'localSingleUser',onOperation:bytes=>{bytes.slice();}});
await sdk.text.setCreationDefaults({...sdk.text.readCreationDefaults(),fontSize:24,stickyColor:[0.1,0.2,0.3,1]});
await sdk.captureQuickConnectorAppearance();
await sdk.initializeDocumentBackground({mode:'grid',color:[1,1,1,1],patternColor:[0.5,0.5,0.5,1]});
const selectedShape=sdk.readSelectedShapeType();
if(selectedShape.stamp){const changed=await sdk.changeShapeType('ellipse',selectedShape.stamp);const value:boolean=changed.changed;void value;
// @ts-expect-error only the five supported basic shapes are accepted
await sdk.changeShapeType('star',selectedShape.stamp);}
const shapeFeature:1=sdk.readBuildInfo().features.shapeTypeChange;void shapeFeature;
const policy = sdk.getTouchPolicy();
const palmEraseMode: 'followTool'|'object'|'partial' = policy.palmEraser.mode;
await sdk.setTouchPolicy({palmEraser:{mode:palmEraseMode}});
// @ts-expect-error invalid palm eraser mode
await sdk.setTouchPolicy({palmEraser:{mode:'auto'}});
const mode: 'unified'|'separated' = policy.penFingerMode;
await sdk.setTouchPolicy({penFingerMode:'separated',palmMode:'smartEraser',palmThreshold:{width:24,height:16}});
await sdk.resetTouchPolicy();
// @ts-expect-error invalid palm mode
await sdk.setTouchPolicy({palmMode:'automatic'});
void mode;
await sdk.setShapeClickSize({width:240,height:160});
// @ts-expect-error both dimensions are required numbers
await sdk.setShapeClickSize({width:'240'});
const legacyImportFeature:0|1=sdk.readBuildInfo().features.nearhubLegacyImport;
const programmaticInkFeature:1=sdk.readBuildInfo().features.programmaticInk;
const atomicFeature:1=sdk.readBuildInfo().features.scenePatchAtomic;
const atomicBasis=await sdk.readSceneBasis();
const atomicResult=await sdk.applyScenePatchAtomic([],{basis:atomicBasis});
const atomicStatus:'applied'|'noChange'=atomicResult.status;
await sdk.importSceneJsonAtomic({version:1,objects:[]},{basis:atomicBasis});
void [atomicFeature,atomicStatus];
void [legacyImportFeature,programmaticInkFeature,sdk.importLegacyJson,sdk.beginLegacyImport];
void sdk.submitStroke({brush:{size:4,color:[0,0,1,1],pressureSource:2},samples:[{x:1,y:2,tMs:0,pressure:.5}]});
void sdk.erasePath({points:[[1,2],[3,4]],diameter:6});
// @ts-expect-error pressure source has only simulated and device variants
void sdk.submitStroke({brush:{size:4,color:[0,0,1,1],pressureSource:3},samples:[]});
const cache=await createRuntime({mount:document.createElement('div'),diagnostics:{cacheProfile:'ultra'}});
const optionalCacheBytes:number|null=cache.diagnostics.readCacheProfile().limits.optionalBytes;
const canonicalCacheBytes:string=cache.diagnostics.readCacheUsage().canonicalBytes;
void [optionalCacheBytes,canonicalCacheBytes];
// @ts-expect-error profiles are a closed set
await createRuntime({mount:document.createElement('div'),diagnostics:{cacheProfile:'max'}});
// @ts-expect-error Cache profiles can only be configured at startup.
void cache.diagnostics.setCacheProfile('low');
const hold:number=cache.diagnostics.readInkPreviewHoldMs();
await cache.diagnostics.setInkPreviewHoldMs(hold);
const paint:Color|null=cache.diagnostics.readInkPreviewColor();
const applied:Color|null=await cache.diagnostics.setInkPreviewColor([0,1,0,.5]);
await cache.diagnostics.setInkPreviewColor(null);
void [paint,applied];
// @ts-expect-error Fixed ink preview paint requires all four channels.
await cache.diagnostics.setInkPreviewColor([0,1,0]);
const connectorOptions=sdk.readConnectorDefaults();
const wire=sdk.readConnector();
if(wire.available){
  await sdk.setConnectorEndpoint({objectId:wire.objectId,side:'end',endpoint:{point:[12,24]},generation:wire.generation});
  await sdk.setConnectorDecoration({objectId:wire.objectId,startArrow:connectorOptions.startArrow,endArrow:true});
  const painted:[number,number][]=wire.displayRoute;void painted;
  // @ts-expect-error a rebind is conditional on the full document generation
  await sdk.setConnectorEndpoint({objectId:wire.objectId,side:'start',endpoint:{objectId:wire.objectId,port:1}});
}
const clipboard=sdk.copySelection();clipboard.bytes.slice();const clipboardRevision:string=clipboard.stamp.token[0];void clipboardRevision;
await sdk.cutSelection(clipboard.stamp);await sdk.duplicateSelection({offset:[24,24]});await sdk.pasteObjects(clipboard.bytes);
// @ts-expect-error a bare array is not a Runtime-owned selection Stamp
await sdk.cutSelection(clipboard.stamp.token);
// @ts-expect-error clipboard bytes retain explicit ownership/type
await sdk.pasteObjects([1,2,3]);
// @ts-expect-error placement options are closed
await sdk.duplicateSelection({parentId:'bad'});
const imageExportVersion:1=sdk.readBuildInfo().features.imageExport;
void imageExportVersion;
const paperVersion:1=sdk.readBuildInfo().features.paperBackground;
const inkClearVersion:1=sdk.readBuildInfo().features.clearInk;
const diameter:number=sdk.readState().eraserDiameter;
const inkStrokeCount:number=sdk.readState().inkStrokeCount;
await sdk.setEraser({mode:2,diameter});
await sdk.clearInk();
void [inkClearVersion,inkStrokeCount];
const boardColorModeVersion:1=sdk.readBuildInfo().features.boardColorMode;
const boardMode:'dark'|'light'=sdk.readBoardColorMode();
const nextBoardMode:'dark'|'light'=await sdk.setBoardColorMode('dark');
void [boardColorModeVersion,boardMode,nextBoardMode];
// @ts-expect-error Only explicit, resolved display modes are accepted.
await sdk.setBoardColorMode('auto');
void paperVersion;
await sdk.setBackground({...sdk.readBackground(),mode:'parchment'});
await sdk.setBackground({...sdk.readBackground(),mode:'notebook'});
// @ts-expect-error background modes use the documented vocabulary
await sdk.setBackground({...sdk.readBackground(),mode:'unknown'});
await sdk.selectTool('objectEraser');
await sdk.selectShape('triangle');
await sdk.selectShape('table');
await sdk.selectShape('section');
const section = sdk.readSection();
section.titleFrame?.toWorld[5];section.titleFrame?.insetX;section.titleFrame?.ellipsized;section.titleMaxCharacters;
await sdk.setSectionTitleEditor(section.objectId,'inline',sdk.readState().selectionRevision);
// @ts-expect-error selection revisions are lossless decimal strings
await sdk.setSectionTitleEditor(section.objectId,'closed',42);
// @ts-expect-error creation presets remain a closed vocabulary
await sdk.selectShape('unregistered-preset');
const projection=sdk.multi.read(), property=projection.properties['3'];
await sdk.multi.setProperty(3,{type:'float',value:.5},projection.stamp,property.eligible);
const color:Color=[0,0,1,1];await sdk.text.format({color,bold:true});
const textPresent:boolean=sdk.text.read().hasText;void textPresent;
const fallback = await sdk.text.importFont(new Uint8Array([1]));
const managedFonts:readonly DynamicFont[] = sdk.fonts.list();
const onFontProgress = (event:FontLoadProgress) => {
  if (event.phase === 'downloading') {
    const loaded:number = event.loadedBytes;
    const total:number|null = event.totalBytes;
    void [loaded,total];
  } else {
    // @ts-expect-error binding has no byte counts
    void event.loadedBytes;
  }
};
const managed:LoadedFont = await sdk.fonts.load('excalifont', {onProgress:onFontProgress});
const restored:FontRestoreResult = await sdk.fonts.load({onProgress:onFontProgress});
const portable = await createController({mount:document.createElement('div')});
const portableShape=await portable.readSelectedShapeType();
if(portableShape.stamp) {const portableChange=await portable.changeShapeType('diamond',portableShape.stamp);void portableChange.changed;}
const asyncList:readonly DynamicFont[] = await portable.fonts.list();
const asyncManaged:LoadedFont = await portable.fonts.load('excalifont');
const asyncRestored:FontRestoreResult = await portable.fonts.load();
// @ts-expect-error progress options take a callback
await sdk.fonts.load('excalifont', {onProgress:true});
// @ts-expect-error the no-key overload accepts only progress options
await portable.fonts.load({key:'excalifont'});
void [managedFonts,managed,restored,asyncList,asyncManaged,asyncRestored];
const importedFont = await sdk.text.importFont(new Uint8Array([1]), {fallback: fallback.fontId});
await sdk.text.format({font:importedFont.fontId});
// @ts-expect-error a font import receives bytes
await sdk.text.importFont('https://example.com/font.otf');
// @ts-expect-error matching a fallback requires its full Id128
await sdk.text.importFont(new Uint8Array([1]), {fallback:42});
await sdk.setBackground({mode:'dots',color:[1,1,1,1],patternColor:[0,0,0,.5]});
const exported=await sdk.exportImage({format:'jpg',scale:2,background:[1,1,1,1],generation:sdk.readState().generation});
exported.bytes.slice();exported.mimeType;exported.bounds[3];exported.generation;
// @ts-expect-error formats are closed
await sdk.exportImage({format:'webp'});
// @ts-expect-error generations retain exact decimal representation
await sdk.exportImage({generation:123});
const background=sdk.readBackground();background.mode;background.patternColor[3];
// @ts-expect-error background modes are a closed vocabulary
await sdk.setBackground({mode:'checkerboard',color,patternColor:color});
await sdk.createConnector({start:{point:[1,2]},end:{objectId:sdk.readState().primary,port:4}});
const checkpoint=await sdk.captureSnapshot({generation:sdk.readState().generation,documentRevision:'9007199254740993',recoveryFrontier:[8,1,16,1,24,1]});
checkpoint.bytes.slice();checkpoint.checkpointDigest.slice();
checkpoint.throughCommit.ordinal;
sdk.data.attach({capacity:1024,byteCapacity:32*1024*1024});
const stop=sdk.subscribeOperations(packet=>{packet.bytes.slice();packet.commit.ordinal;});
sdk.subscribeState(state=>state.canUndo);
await sdk.dispatchEvents();stop();
const packet=sdk.data.readNext();if(packet){sdk.data.reportStatus(packet,3,1);sdk.data.release(packet);}
await sdk.applyRemoteOperations(packet?[packet]:[]);
await sdk.applyReplayOperations(packet?[packet]:[]);
// @ts-expect-error unsupported tools do not widen to arbitrary strings
await sdk.selectTool('brushX');
// @ts-expect-error revisions must retain exact decimal representation
await sdk.captureSnapshot({generation:1,documentRevision:'1',recoveryFrontier:[]});
// @ts-expect-error supported port identity is explicit
await sdk.createConnector({start:{objectId:'a',port:99},end:{point:[0,0]}});
const e=new AxiomError('STALE_TARGET');e.details;
const anchors=createAnchorLayer({runtime:sdk});
const anchorRect:AnchorRect=[24,36,160,90];
const marker=anchors.create({rect:anchorRect});
anchors.getElement(marker.id)?.append(document.createElement('iframe'));
anchors.setRect(marker.id,[24,36,320,180]);
anchors.list()[0].rect[3];anchors.readTransform()?.[5];
// @ts-expect-error the Shell supplies its own iframe content
anchors.create({rect:anchorRect,url:'https://example.com'});
// @ts-expect-error a rectangle requires four coordinates
anchors.setRect(marker.id,[24,36,320]);
// @ts-expect-error expected a Web Runtime
createAnchorLayer({runtime:sdk.canvas});
anchors.remove(marker.id);anchors.dispose();
await sdk.close();

const tableCreated=await sdk.table.create({rows:3,columns:3});
const table=sdk.table.read(tableCreated.objectId);
if(table.available){
 const cell={objectId:table.objectId,rowId:table.rows[0].id,columnId:table.columns[0].id,generation:table.generation};
 await sdk.updateTableCell({...cell,content:'cell'});
 await sdk.styleObjects({objectIds:[table.objectId],generation:table.generation,patch:{opacity:.5}});
 await sdk.orderObjects({objectIds:[table.objectId],generation:table.generation,placement:'front'});
 await sdk.table.edit(cell);await sdk.text.replace('cell');await sdk.text.finish();
 await sdk.table.setCellStyle({...cell,fill:[1,1,1,1],format:{bold:true,alignment:2}});
 await sdk.table.setColumnWidth({objectId:table.objectId,columnId:cell.columnId,size:160});
 const fill=await sdk.table.setFill({objectId:table.objectId,generation:table.generation,fill:[1,1,1,1]});
 await sdk.table.clearContent({objectId:fill.objectId,generation:fill.generation});
 // @ts-expect-error clear requires a generation observed on the target
 await sdk.table.clearContent({objectId:table.objectId});
}
const selectedImage=sdk.readSelectedImage();
const sceneExport=await sdk.exportSceneJson();
const sceneImport=await sdk.importSceneJson(sceneExport.scene,{basis:sceneExport.basis});
await sdk.applyScenePatch([],{basis:sceneImport.basis});
// @ts-expect-error scene mutation requires an explicit generation
await sdk.importSceneJson(sceneExport.scene,{});
// @ts-expect-error scene patch actions have a closed vocabulary
await sdk.applyScenePatch([{action:'replace'}],{basis:sceneExport.basis});
const {generation,selectionRevision}=sdk.readSelection();
const stickyResult=await sdk.updateStickyText({objectId:selectedImage.objectId,content:'note',generation});
if(stickyResult.childId)sdk.readTextObject(stickyResult.childId);
await sdk.replaceImageById(new Uint8Array(),'image/png',{objectId:selectedImage.objectId,generation});
// @ts-expect-error a direct update needs a generation
await sdk.replaceImageById(new Uint8Array(),'image/png',{objectId:selectedImage.objectId});
// @ts-expect-error the placement is a closed enumeration
await sdk.orderObjects({objectIds:[selectedImage.objectId],generation,placement:'middle'});
await sdk.replaceImage(new Uint8Array(),'image/png',{objectId:selectedImage.objectId,generation,selectionRevision});
// @ts-expect-error a chooser target includes the selection revision as well as the generation
await sdk.replaceImage(new Uint8Array(),'image/png',{objectId:selectedImage.objectId,generation});
await sdk.table.navigate(1);
// @ts-expect-error Runtime owns row and column identity allocation
await sdk.table.create({rowIds:['internal']});
// @ts-expect-error no internal canonical TableContent write API
await sdk.table.replaceContent({});
// @ts-expect-error hand-drawn grid styles require a later versioned capability
await sdk.table.setGridStyle({objectId:'id',roughness:1});
const appearance=sdk.appearance.read();
await sdk.appearance.patch({enabled:true,roughness:1.25,fillKind:'crosshatch',gap:8,hatchWidth:1},appearance);
const appearanceEdit=await sdk.appearance.begin(appearance);
await sdk.appearance.updatePreview(appearanceEdit.token,{roughness:2.1});
await sdk.appearance.cancel(appearanceEdit.token);
await sdk.appearance.setDefaults({enabled:true,roughness:.5,fillKind:'hachure'});
// @ts-expect-error Runtime owns seed allocation and explicit reseed
await sdk.appearance.patch({seed:'123'});
// @ts-expect-error version negotiation is not a writable UI property
await sdk.appearance.patch({styleVersion:2});
// @ts-expect-error full opaque session identity is required
await sdk.appearance.commit({serial:'1'});
// @ts-expect-error roughness is continuous numeric input
await sdk.appearance.patch({roughness:'high'});

void sdk.createVectorPath({commands:[{op:'move',point:[0,0]},{op:'quad',control:[30,40],point:[100,0]},{op:'close'}],fillRule:'evenodd'});
const vectorSnapshot=sdk.readVectorPath();const strokeTargets:string[]=sdk.appearance.read().strokeEligible;void vectorSnapshot;void strokeTargets;
// @ts-expect-error unknown fill rule rejects at transport
void sdk.createVectorPath({commands:[],fillRule:'alternate'});
// @ts-expect-error a quadratic command requires its control point
void sdk.createVectorPath({commands:[{op:'quad',point:[0,0]}]});

const roundedVersion:1=sdk.readBuildInfo().features.roundedCorners;
const fontFallbackVersion:2=sdk.readBuildInfo().features.fontFallback;
const radiusTargets:string[]=sdk.appearance.read().radiusEligible;
void roundedVersion;void fontFallbackVersion;void radiusTargets;
await sdk.appearance.patch({cornerRadius:24});
await sdk.appearance.updatePreview(appearanceEdit.token,{cornerRadius:12.5});
await sdk.appearance.setDefaults({cornerRadius:16});
// @ts-expect-error corner radius remains numeric, continuous local units
await sdk.appearance.patch({cornerRadius:"round"});
// @ts-expect-error derived paths are not part of the appearance DTO
await sdk.appearance.patch({roundedPath:[]});

await sdk.setBrushConfig({family:3,pressureSource:1,density:.7,textureScale:8});
const brushConfig=sdk.readBrushConfig();void brushConfig;
// @ts-expect-error pressure source must be an explicit supported enum
await sdk.setBrushConfig({family:3,pressureSource:'auto'});
// @ts-expect-error unknown brush family must reject
await sdk.setBrushConfig({family:7});

void sdk.setBrushConfig({family:1,version:2,thinning:.99,streamline:.13,smoothing:.61,easing:1,pressureModel:2,startTaper:0,endTaper:16,startCap:true,endCap:true});
void sdk.setBrushConfig({family:1,version:3,thinning:1,minWidthRatio:.1,maxWidthRatio:1});
// @ts-expect-error pressure model is a closed versioned enum
void sdk.setBrushConfig({family:1,pressureModel:3});

const pendingState=sdk.readState().pending;
if(pendingState){const serial:string=pendingState.intents[0].token.serial;void serial;
// @ts-expect-error pending DTO is read-only
pendingState.intents.push({});}

const previewOpacityCapability:1=sdk.readBuildInfo().features.shapeCreationPreviewOpacity;
void previewOpacityCapability;
await sdk.setShapeCreationPreviewOpacity({strokeMultiplier:.86,fillMultiplier:.48});
await sdk.setShapeCreationPreviewOpacity(null);
// @ts-expect-error both multipliers are required
await sdk.setShapeCreationPreviewOpacity({strokeMultiplier:.5});
// @ts-expect-error multipliers are numeric
await sdk.setShapeCreationPreviewOpacity({strokeMultiplier:'half',fillMultiplier:.5});

const stickyPreviewVersion:1=sdk.readBuildInfo().features.stickyCreationPreviewOpacity;
void stickyPreviewVersion;await sdk.setStickyCreationPreviewOpacity(.55);await sdk.setStickyCreationPreviewOpacity(null);
// @ts-expect-error preview opacity is a number or null
await sdk.setStickyCreationPreviewOpacity('55%');

const interactionMode: 'view'|'inspect'|'edit' = sdk.readState().interactionMode;
void interactionMode;
sdk.subscribeState(state => { const mode: 'view'|'inspect'|'edit' = state.interactionMode; void mode; });
void createRuntime({mount: document.body, interactionMode:'inspect'});
// @ts-expect-error interaction modes are closed and creation-only
void createRuntime({mount: document.body, interactionMode:'readOnly'});
const controllerMode: 'view'|'inspect'|'edit' = (await portable.readState()).interactionMode;
void controllerMode;

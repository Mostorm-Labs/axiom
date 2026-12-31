import type {TouchPolicy,TouchPolicyPatch,RuntimeFonts,ProgrammaticStrokeInput,ProgrammaticShapeInput,ProgrammaticObjectKind,ProgrammaticObjectQueryResult,RoundStrokeSnapshot,RoundStrokeInsert,ShapeSnapshot,PlainTextSnapshot,SceneIndex,SceneJson,SceneImportResult,AtomicSceneResult,ScenePatch,SimpleConnectorSnapshot,SceneBasis} from '../api/axiom.mjs';
export type {ControllerFonts, DynamicFont, FontLoadOptions, FontLoadProgress, FontRestoreResult, LoadedFont, RuntimeFonts} from '../api/axiom.mjs';
import type {AxiomError,Id128,Revision,ImageExportOptions,ImageExportResult,ShapeKind,ShapeChangeStamp,SelectedShapeType,ShapeChangeResult,CommitStamp,DataProgress,OperationMetadata,OperationPacket,DataStatus,Stamp,Color,InkBrushConfig,BoardColorMode,DocumentBackground,PropertyValue,Stroke,MultiProperty,MultiProjection,ResourceToken,ResourceCatalog,InitialResources,TextToken,TextSnapshot,FontEntry,FontCatalog,FontImportOptions,ImportedFont,ConnectorRoute,ConnectorMarker,ConnectorDefaults,ConnectorDecoration,TextCreationDefaults,Endpoint,ImageContent,ImageReplaceTarget,CommandResult,RuntimeState,BoardOverview,SectionOptions,SectionTitleFrame,TextFormat,AppearanceStamp,AppearanceValues,AppearancePatch,AppearanceSnapshot,AppearanceToken,AppearanceResult,AppearanceAPI,TableTarget,TableSnapshot,TableAPI,VectorPathCommand,VectorPathOptions,VectorPathSnapshot,Controller,DiagnosticsOptions,CacheProfileState,CacheUsageState} from '../api/axiom.mjs';
export * from '../api/axiom.mjs';
/** Checks the Scene JSON v1 interchange subset; does not verify target Runtime resources or importability. */
export function validateSceneJson(scene: unknown): true;
export type AnchorRect = readonly [number, number, number, number];
export interface Anchor {
  readonly id: Id128;
  readonly rect: AnchorRect;
}
export interface AnchorLayer {
  create(options: {id?: Id128; rect: AnchorRect}): Anchor;
  get(id: Id128): Anchor | null;
  /** Borrowed layout element. Attach Shell content as children. */
  getElement(id: Id128): HTMLElement | null;
  list(): Anchor[];
  setRect(id: Id128, rect: AnchorRect): Anchor;
  /** CSS affine matrix from world units to logical pixels of the submitted canvas. */
  readTransform(): readonly [number, number, number, number, number, number] | null;
  remove(id: Id128): boolean;
  dispose(): void;
}
export function createAnchorLayer(options: {runtime: Runtime}): AnchorLayer;
/** Host-decoded UTF-8 JSON. One old page maps to one fresh Axiom document. */
export type LegacyJson = string | Uint8Array;
export interface LegacyImportReport {
  converted: number;
  skipped: {id:string;reason:string}[];
  degradations: string[];
  degradedItems?: {id:string;reason:string}[];
}
export interface LegacyImportProgress {
  phase:string;
  processed?:number; total?:number|null; pass?:number;
  scannedRows?:number; replayedRows?:number; totalRows?:number|null;
  processedSteps?:number; skipped?:number; readyForInput?:boolean; report?:LegacyImportReport;
}
export interface LegacyImportSession {
  append(json:LegacyJson):Promise<LegacyImportProgress>;
  finish():Promise<LegacyImportReport>;
  progress():Promise<LegacyImportProgress>;
  cancel():Promise<LegacyImportProgress>;
}
export type WasmTransferProgress =
  | {
      source: 'network';
      /** Encoded response body bytes received over the network so far, or null when not reliably observable in real time. */
      loadedBytes: number | null;
      /** Total encoded response body bytes, or null when not reliably known. */
      totalBytes: number | null;
    }
  | {
      /** Confirmed from cache; no WASM response body was downloaded over the network. */
      source: 'cache';
      loadedBytes: 0;
      totalBytes: 0;
    }
  | {
      /** Transfer source could not be reliably determined. */
      source: 'unknown';
      loadedBytes: null;
      totalBytes: null;
    };
export type RuntimeStartupProgress =
  | {
      phase: 'loading';
      asset: 'axiom.wasm';
      decoded: {
        /** Decoded bytes read from the main WASM response stream. */
        loadedBytes: number;
        /** Total decoded bytes, or null when the size cannot be determined reliably. */
        totalBytes: number | null;
      };
      /** Network-transferred WASM response body bytes, excluding HTTP headers and TLS overhead. */
      transfer: WasmTransferProgress;
    }
  | {
      /** Main WASM response body has finished reading while Runtime is still initializing; compilation may already be underway. */
      phase: 'initializing';
    };
export type InteractionMode = 'view'|'inspect'|'edit';
export type WebRuntimeState = RuntimeState & {interactionMode:InteractionMode};
export interface RuntimeOptions {
  diagnostics?:DiagnosticsOptions;
  mount: HTMLElement; documentId?: Id128; assetBaseURL?: URL | string;
  initialResources?:InitialResources;permission?:'unconfigured'|'localSingleUser'|'contextUnavailable';interactionMode?:InteractionMode;
  onOperation?: (bytes:Uint8Array)=>void; onError?:(error:AxiomError)=>void;
  /** Observes this startup before the factory Promise settles. */
  onStartupProgress?: (event: RuntimeStartupProgress)=>void;
  onFrame?:(frame:{presented:Revision})=>void;
  onChange?:(state:WebRuntimeState)=>void;
  restore?: {bytes:Uint8Array;metadata:{documentRevision:Revision;recoveryFrontier:number[];checkpointDigest:number[];resourceBinding:Revision}};
}
export type OverlayResult = {status:'accepted'} | {status:'inactive'} | {status:'invalid';reason:string};
export type OverlayValue = {id:string;color:string;label?:string} & (
  {type:'bounds';bounds:{left:number;top:number;right:number;bottom:number}} |
  {type:'cursor';position:{x:number;y:number}} |
  {type:'highlight';ids:readonly Id128[]});
export interface OverlayLayer {
  set(value:OverlayValue):OverlayResult;
  remove(id:string):OverlayResult;
  clear():OverlayResult;
  setVisible(visible:boolean):OverlayResult;
  dispose():void;
}
export interface Runtime {
  readonly overlays:{createLayer():OverlayLayer};
  groupObjects(input:{objectIds:Id128[];generation:Revision}):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  orderObjects(input:{objectIds:Id128[];generation:Revision;placement:'front'|'back'}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  styleObjects(input:{objectIds:Id128[];generation:Revision;patch:AppearancePatch}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  updateTableCell(input:{objectId:Id128;rowId:Id128;columnId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  queryObjects(input?:{bounds?:[number,number,number,number];kinds?:ProgrammaticObjectKind[]}):ProgrammaticObjectQueryResult;
  readSceneIndex():SceneIndex;
  readSceneBasis():Promise<SceneBasis>;
  exportSceneJson():Promise<{basis:SceneBasis;generation:Revision;scene:SceneJson}>;
  importSceneJson(scene:SceneJson,options:{basis:SceneBasis}):Promise<SceneImportResult>;
  applyScenePatch(changes:ScenePatch[],options:{basis:SceneBasis}):Promise<SceneImportResult>;
  importSceneJsonAtomic(scene:SceneJson,options:{basis:SceneBasis}):Promise<AtomicSceneResult>;
  applyScenePatchAtomic(changes:ScenePatch[],options:{basis:SceneBasis}):Promise<AtomicSceneResult>;
  deleteObjects(input:{objectIds:Id128[];generation:Revision}):Promise<{changed:true;commit:CommitStamp&{operationId:Id128}}>;
  transformObjects(input:{objectIds:Id128[];matrix:[number,number,number,number,number,number];generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  createTextObject(input:{x:number;y:number;width:number;content:string;objectId?:Id128;generation?:Revision;expectedFont?:Id128}):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  updateTextObject(input:{objectId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  updateStickyText(input:{objectId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;childId:Id128|null;commit?:CommitStamp&{operationId:Id128}}>;
  readTextObject(objectId:Id128):{objectId:Id128;content:string;generation:Revision};
  readPlainText(objectId:Id128):PlainTextSnapshot;
  createShape(input:ProgrammaticShapeInput):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  readShape(objectId:Id128):ShapeSnapshot;
  submitStroke(input:ProgrammaticStrokeInput):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  readRoundStroke(objectId:Id128):RoundStrokeSnapshot;
  insertRoundStroke(input:RoundStrokeInsert):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  erasePath(input:{points:[number,number][];diameter:number}):Promise<{changed:boolean;affectedObjectIds:Id128[];commit?:CommitStamp&{operationId:Id128}}>;
  importLegacyJson(json:LegacyJson,options?:{fontId?:Id128;signal?:AbortSignal;
    onProgress?:(progress:LegacyImportProgress)=>void}):Promise<LegacyImportReport>;
  beginLegacyImport(options?:{fontId?:Id128;onProgress?:(progress:LegacyImportProgress)=>void}):Promise<LegacyImportSession>;
  createVectorPath(options:VectorPathOptions):Promise<{objectId:Id128;generation:Revision}>;
  readVectorPath(objectId?:Id128):VectorPathSnapshot;
  table:TableAPI;
  appearance:AppearanceAPI;
  readonly version:'2.12.7.0'; readonly canvas:HTMLCanvasElement;
  readonly diagnostics:{
    readCacheProfile():CacheProfileState;
    readCacheUsage():CacheUsageState;
    /** Live ink color override. Null follows each stroke's captured brush paint. */
    readInkPreviewColor():Color|null;
    /** Runtime-local Skia hold after the matching canonical presentation, in milliseconds. */
    readInkPreviewHoldMs():number;
    /** Integer 0–1000. Zero retires opaque previews at handoff. Returns the applied value. */
    setInkPreviewHoldMs(ms:number):Promise<number>;
    /** Runtime-local RGBA (each channel in 0–1) or null. Returns the applied setting. */
    setInkPreviewColor(color:Color|null):Promise<Color|null>;
  };
  readBuildInfo():{ok:true;apiVersion:1;features:{interactionMode:1;objectClipboard:1;livePartialErase:1;shellAxis:1;resourceCustody:1;documentBackground:1;paperBackground:1;imageExport:1;table:1;tableBulkEdit:1;sketchStyle:1;patternFill:1;appearancePreview:1;sketchExtended:1;vectorPath:1;roundedCorners:1;fontFallback:2;fontImport:1;managedFonts:1;inkV2:1;compactStroke:1;materialInk:1;simulatedPressure:1;devicePressure:1;laserTransient:1;programmaticInk:1;programmaticShapes:1;scenePatchAtomic:1;programmaticText:1;programmaticTransform:1;programmaticDelete:1;programmaticQuery:1;programmaticGroup:1;programmaticStyle:1;programmaticOrder:1;programmaticCell:1;programmaticImage:1;flowchart:1;shapeTypeChange:1;shapeCreationPreviewOpacity:1;stickyCreationPreviewOpacity:1;textCreationDefaults:1;templateTextDefaults:1;quickConnectorAppearance:1;initialDocumentBackground:1;diagnosticCacheProfiles:1;diagnosticCacheUsage:1;inkPreviewColor:1;inkPreviewHold:1;clearInk:1;boardColorMode:1;panConstraint:1;canvasBounds:1;nearhubLegacyImport:0|1};sdkVersion:string;sdkSemver:string;version:string;buildNumber:number;sourceRevision:string;dirty:boolean;platform:string};
  readState():WebRuntimeState;
  /** Runtime-local input policy. Changes apply to subsequent contacts. */
  getTouchPolicy():TouchPolicy;
  setTouchPolicy(policy:TouchPolicyPatch):Promise<TouchPolicy>;
  resetTouchPolicy():Promise<TouchPolicy>;
  /** Per-view display only. Dark maps HSL lightness L to 1 - L while preserving hue, saturation and alpha. */
  readBoardColorMode():BoardColorMode;
  setBoardColorMode(mode:BoardColorMode):Promise<BoardColorMode>;
  readBackground():DocumentBackground;
  initializeDocumentBackground(value:DocumentBackground):Promise<CommandResult>;
  /** Read-only committed content; owned bytes. Default complete visible content, 16px padding. */
  exportImage(options?:ImageExportOptions):Promise<ImageExportResult>;
  setBackground(value:DocumentBackground):Promise<CommandResult>;
  subscribeOperations(listener:(packet:OperationPacket)=>void):()=>void;
  subscribeState(listener:(state:WebRuntimeState)=>void):()=>void;
  dispatchEvents():Promise<void>;
  data:{attach(options?:{capacity?:number;byteCapacity?:number}):DataStatus;status():DataStatus;
    readNext(after?:OperationMetadata|null):OperationPacket|null;
    release(through:OperationMetadata):CommandResult;
    reportStatus(packet:OperationMetadata,localDurable:DataProgress,cloudSynced:DataProgress):CommandResult;};
  copySelection():{version:1;bytes:Uint8Array;stamp:Stamp;roots:Id128[];objectCount:number};
  cutSelection(stamp:Stamp):Promise<CommandResult>;
  duplicateSelection(options?:{offset?:[number,number]}):Promise<CommandResult>;
  pasteObjects(bytes:Uint8Array,options?:{offset?:[number,number]}):Promise<CommandResult>;
  readSelectedShapeType():SelectedShapeType;
  changeShapeType(kind:ShapeKind,stamp:ShapeChangeStamp):Promise<ShapeChangeResult>;
  readSelection():{count:number;roots:Id128[];primary:Id128;status:number;reason:number;groupScope:Id128|null;groupScopeBounds:[number,number,number,number]|null;bounds:[number,number,number,number]|null;actions:{available:boolean;state:number;reason:number}[];generation:Revision;selectionRevision:Revision;kind:number;width:number;height:number;transform:[number,number,number,number,number,number]|null;appearance:{fill:Color;stroke:Color;strokeWidth:number;opacity:number;fillEnabled:boolean;strokeEnabled:boolean}|null};
  selectTool(name:'ink'|'select'|'objectEraser'|'partialEraser'|'hand'|'text'):Promise<CommandResult>;
  /** Set the session shape click size in board units (default 240 × 160; each 1 to 1,000,000). */
  setShapeClickSize(size:{width:number;height:number}):Promise<void>;
  setStickyCreationPreviewOpacity(value:number|null):Promise<void>;
  setShapeCreationPreviewOpacity(value:{strokeMultiplier:number;fillMultiplier:number}|null):Promise<void>;
  selectShape(name:'rectangle'|'ellipse'|'triangle'|'line'|'arrow'|'sticky'|'table'|'section'|'diamond'|'parallelogram'):Promise<CommandResult>;
  setSelectionMode(name:'point'|'rectangle'|'lasso'):Promise<CommandResult>;
  setInk(options:{size?:number;opacity?:number;color?:[number,number,number,number]}):Promise<CommandResult>;
  setEraser(options:{mode:1|2;diameter?:number}):Promise<CommandResult>;
  brushPresets():{profileId:string;revision:number}[];selectBrush(profileId:string,revision:number):Promise<CommandResult>;
  setBrushConfig(value:InkBrushConfig):Promise<CommandResult>;readBrushConfig():Required<InkBrushConfig>|null;
  setAppearance(options:{selected?:boolean;fill?:Color;stroke?:Color;fillEnabled?:boolean;strokeEnabled?:boolean;strokeWidth?:number;opacity?:number}):Promise<CommandResult>;
  orderSelection(front:boolean):Promise<CommandResult>;
  /** Freeze disabled camera translations at their current logical pixel offsets. */
  setPanConstraint(value:{horizontal:boolean;vertical:boolean}):Promise<CommandResult>;
  /** Replace navigation bounds in world units. Omitted dimensions are unlimited. */
  setCanvasBounds(value:{x?:number;y?:number;width?:number;height?:number}):Promise<CommandResult>;
  undo():Promise<CommandResult>;redo():Promise<CommandResult>;panBy(x:number,y:number):Promise<CommandResult>;zoomAt(x:number,y:number,scale:number):Promise<CommandResult>;
  fitContent():Promise<CommandResult>;fitSelection():Promise<CommandResult>;fitObject(id:Id128):Promise<CommandResult>;
  resizeSelection(width:number,height:number):Promise<CommandResult>;transformSelection(matrix:[number,number,number,number,number,number]):Promise<CommandResult>;
  clearInk():Promise<CommandResult>;
  deleteSelection():Promise<CommandResult>;lockSelection(value:boolean):Promise<CommandResult>;setSelectionVisible(value:boolean):Promise<CommandResult>;unlockSelection():Promise<CommandResult>;
  createSection(options?:SectionOptions):Promise<CommandResult>;wrapInSection(options:SectionOptions):Promise<CommandResult>;releaseSection(id:Id128):Promise<CommandResult>;reparent(options:SectionOptions):Promise<CommandResult>;resizeSection(id:Id128,boundary:[number,number,number,number]):Promise<CommandResult>;renameSection(id:Id128,title:string):Promise<CommandResult>;
  setSectionTitleEditor(id:Id128,mode:"inline"|"panel"|"closed",selectionRevision:Revision):Promise<CommandResult>;
  readBoardOverview():BoardOverview;
  readSection(id?:Id128):{available:boolean;objectId:Id128;children:Id128[];roots:Id128[];groupScope:Id128|null;title:string;titleMaxCharacters:number;titleFrame:SectionTitleFrame|null;boundary:[number,number,number,number];generation:Revision};
  selectSection(id:Id128):Promise<CommandResult>;selectSectionChildren(id:Id128):Promise<CommandResult>;
  group():Promise<CommandResult>;ungroup(id?:Id128):Promise<CommandResult>;enterGroup(id?:Id128):Promise<CommandResult>;leaveGroup():Promise<CommandResult>;
  readonly fonts:RuntimeFonts;
  text:{read():TextSnapshot;fonts():FontCatalog;fontStatus(id:Id128):FontEntry|null;
    importFont(bytes:Uint8Array, options?:FontImportOptions):Promise<ImportedFont>;
    readCreationDefaults():TextCreationDefaults;setCreationDefaults(defaults:TextCreationDefaults):Promise<CommandResult>;
    create(x:number,y:number,width?:number):Promise<TextSnapshot>;edit(id:Id128):Promise<TextSnapshot>;editAtPoint(x:number,y:number):Promise<TextSnapshot>;
    replace(text:string,range?:[number,number]):Promise<CommandResult>;select(start:number,length:number):Promise<CommandResult>;
    selectAll():Promise<TextSnapshot>;backspace():Promise<TextSnapshot>;delete():Promise<TextSnapshot>;moveLeft():Promise<TextSnapshot>;moveRight():Promise<TextSnapshot>;
    escape():Promise<TextSnapshot>;insertParagraph():Promise<TextSnapshot>;setWidth(width:number):Promise<TextSnapshot>;resync():Promise<TextSnapshot>;retry():Promise<TextSnapshot>;
    format(patch:TextFormat):Promise<void>;finish():Promise<boolean>;completeComposition():Promise<boolean>};
  multi:{read():MultiProjection;readValues(field:number,stamp:Stamp,eligible:Id128[]):{objectId:Id128;value:PropertyValue}[];setPermission(mode:'unconfigured'|'localSingleUser'|'contextUnavailable'):Promise<CommandResult>;setProperty(field:number,value:PropertyValue,stamp:Stamp,eligible:Id128[]):Promise<CommandResult>;setStrokeWidth(width:number,stamp:Stamp,eligible:Id128[]):Promise<CommandResult>};
  resources:{list():ResourceCatalog;readBytes(token:ResourceToken):Uint8Array;token(id:Id128):ResourceToken|null;receipt(id:Id128):{token:ResourceToken;state:number;byteLength:number;changed:boolean}|null;publish(token:ResourceToken,bytes:Uint8Array):Promise<CommandResult>};
  importImage(bytes:Uint8Array,mime:'image/png'|'image/jpeg'|'image/webp'):Promise<{objectId:Id128}>;
  replaceImage(bytes:Uint8Array,mime:'image/png'|'image/jpeg'|'image/webp',target?:ImageReplaceTarget):Promise<{objectId:Id128}>;
  replaceImageById(bytes:Uint8Array,mime:'image/png'|'image/jpeg'|'image/webp',target:{objectId:Id128;generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  readSelectedImage():{available:boolean;editable:boolean;objectId:Id128;content:ImageContent};readCrop():{active:boolean;token:Revision;objectId:Id128;scale:number;content:ImageContent};
  resizeImage(id:Id128,width:number,height:number,freeStretch?:boolean):Promise<CommandResult>;
  beginCrop(id:Id128):Promise<{cropToken:Revision}>;updateCrop(options:{token:Revision;sourceRect:[number,number,number,number];width:number;height:number;scale?:number}):Promise<CommandResult>;
  commitCrop(token:Revision):Promise<CommandResult>;cancelCrop(token:Revision):Promise<CommandResult>;
  createConnector(options:{objectId?:Id128;generation?:Revision;transform?:[number,number,number,number,number,number];style?:SimpleConnectorSnapshot['style'];start:Endpoint;end:Endpoint;routing?:ConnectorRoute;bend?:number;startArrow?:boolean;endArrow?:boolean;startMarker?:ConnectorMarker;endMarker?:ConnectorMarker}):Promise<{objectId:Id128;commit?:CommitStamp&{operationId:Id128}}>;
  readSimpleConnector(objectId:Id128):SimpleConnectorSnapshot;
  readConnectorDefaults():ConnectorDefaults;
  captureQuickConnectorAppearance():Promise<void>;
  setConnectorEndpoint(options:{objectId:Id128;side:'start'|'end';endpoint:Endpoint;generation:Revision}):Promise<CommandResult&{changed:boolean;generation:Revision}>;
  setConnectorDecoration(options:ConnectorDecoration):Promise<CommandResult&{changed:boolean;generation:Revision}>;
  setConnectorRouting(options:{objectId?:Id128;routing:ConnectorRoute;bend?:number;generation?:Revision}):Promise<CommandResult>;
  readConnector(id?:Id128):{available:boolean;objectId:Id128;start:Endpoint;end:Endpoint;routing:ConnectorRoute;bend:number;startMarker:ConnectorMarker;endMarker:ConnectorMarker;routeStatus:number;route:[number,number][];worldTransform:[number,number,number,number,number,number]|null;sceneRevision:Revision;displayRoute:[number,number][];endpointEdit:{state:'editing'|'applied'|'unchanged'|'cancelled'|'stale'|'rejected';reason:number}|null;startArrow:boolean;endArrow:boolean;generation:Revision};
  createSticky(options:{objectId?:Id128;size:number;x?:number;y?:number;preserveSelection?:boolean}):Promise<{objectId:Id128}>;readSelectedSticky():{available:boolean;objectId:Id128;width:number;height:number};
  captureSnapshot(metadata:{generation:Revision;documentRevision:Revision;recoveryFrontier:number[]}):Promise<{bytes:Uint8Array;generation:Revision;checkpointDigest:number[];throughCommit:CommitStamp}>;
  applyRemoteOperations(packets:{operationId:Id128;bytes:Uint8Array}[]):Promise<{ok:boolean;code?:string;disposition?:number;operationId?:Id128;commit?:CommitStamp}[]>;
  applyReplayOperation(bytes:Uint8Array):Promise<CommandResult>;
  applyReplayOperations(packets:{operationId:Id128;bytes:Uint8Array}[]):Promise<{ok:boolean;code?:string;disposition?:number;source?:4;operationId?:Id128;commit?:CommitStamp}[]>;
  applyRemoteOperation(bytes:Uint8Array):Promise<CommandResult>;close():Promise<void>;
}
export function createRuntime(options:RuntimeOptions):Promise<Runtime>;
export type WebController = Omit<Controller,'readBuildInfo'|'readState'|'subscribeState'> & Pick<Runtime,'importLegacyJson'|'beginLegacyImport'> & {
  readBuildInfo():Promise<ReturnType<Runtime['readBuildInfo']>>;
  readState():Promise<WebRuntimeState>;
  subscribeState(listener:(state:WebRuntimeState)=>void):()=>void;
};
export function createController(options:RuntimeOptions):Promise<WebController>;

/** Explicit host-owned route to a live board. Names do not grant access. */
export interface WebCommandTarget {sessionId:string;canvasId:string;connectionId:string;}
export type WebCommandPermission = 'read'|'write';
export type WebCommandMethod = 'scene.read'|'scene.import'|'scene.patch'|'scene.patchAtomic'|'scene.screenshot';
export interface WebCommandController {
  readBuildInfo?(): {features?:{scenePatchAtomic?:number}} | Promise<{features?:{scenePatchAtomic?:number}}>;
  exportSceneJson?(): Promise<{basis:SceneBasis;generation:Revision;scene:SceneJson}>;
  importSceneJson?(scene:SceneJson,options:{basis:SceneBasis}):Promise<SceneImportResult>;
  applyScenePatch?(changes:ScenePatch[],options:{basis:SceneBasis}):Promise<SceneImportResult>;
  applyScenePatchAtomic?(changes:ScenePatch[],options:{basis:SceneBasis}):Promise<AtomicSceneResult>;
  exportImage?(options:{format:'png'}):Promise<ImageExportResult>;
}
export interface WebCommandClient {
  register(options:{target:WebCommandTarget;controller:WebCommandController;authorize:(permission:WebCommandPermission,target:WebCommandTarget)=>boolean}):()=>void;
  capabilities(target:WebCommandTarget):Promise<{contractVersion:'0.1.0';target:WebCommandTarget;methods:WebCommandMethod[];permissions:{read:boolean;write:boolean}}>;
  execute(request:{command:'live_read';target:WebCommandTarget}):Promise<{basis:SceneBasis;generation:Revision;scene:SceneJson}>;
  execute(request:{command:'live_import';target:WebCommandTarget;basis:SceneBasis;scene:SceneJson}):Promise<SceneImportResult>;
  execute(request:{command:'live_patch';target:WebCommandTarget;basis:SceneBasis;changes:ScenePatch[]}):Promise<SceneImportResult>;
  execute(request:{command:'live_patch_atomic';target:WebCommandTarget;basis:SceneBasis;changes:ScenePatch[]}):Promise<AtomicSceneResult>;
  execute(request:{command:'live_screenshot';target:WebCommandTarget}):Promise<ImageExportResult>;
  batch(request:{target:WebCommandTarget;basis:SceneBasis;changes:ScenePatch[];atomic?:false}):Promise<SceneImportResult>;
  batch(request:{target:WebCommandTarget;basis:SceneBasis;changes:ScenePatch[];atomic:true}):Promise<AtomicSceneResult>;
}
export function createWebCommandClient():WebCommandClient;

export const SDK_SEMVER: '2.11.0';
export const SDK_BUILD_NUMBER: 0;
export const SDK_VERSION: '2.11.0.0';
export class AxiomError extends Error {code: string; details: Record<string,unknown>; constructor(code:string,message?:string,details?:Record<string,unknown>);}
export type Id128 = string;
export type Revision = string;
export type BoardColorMode = 'light'|'dark';
export interface BoardOverview {
  available:boolean; generation:Revision;
  bounds:[left:number,top:number,right:number,bottom:number]|null;
  sections:{objectId:Id128;title:string}[];
}
export interface ImageExportOptions {
  format?:'png'|'jpg'|'jpeg'; scale?:number; padding?:number; quality?:number;
  background?:'document'|'transparent'|Color; includePattern?:boolean;
  bounds?:[number,number,number,number]; generation?:Revision;
}
export interface ImageExportResult {
  bytes:Uint8Array; mimeType:'image/png'|'image/jpeg'; width:number; height:number;
  bounds:[number,number,number,number]; generation:Revision;
}
export interface CommitStamp {runtimeEpoch:Revision;ordinal:Revision;}
export interface ProgrammaticStrokeInput {
  objectId?:Id128; generation?:Revision;
  brush:{size:number;color:Color;opacity?:number;roundMode?:1|2;pressureSource?:1|2};
  samples:{x:number;y:number;tMs:number;pressure?:number}[];
}
export interface ProgrammaticShapeInput {
  objectId?:Id128; generation?:Revision;
  kind:'rectangle'|'ellipse'|'triangle'|'diamond'|'parallelogram';
  bounds:{x:number;y:number;width:number;height:number};
  style?:{fill?:Color;stroke?:Color;fillEnabled?:boolean;strokeEnabled?:boolean;strokeWidth?:number;opacity?:number};
}
export interface RoundStrokeSnapshot {
  id:Id128; kind:'roundStroke'; generation:Revision;
  transform:[number,number,number,number,number,number];
  brush:{size:number;color:Color;opacity:number;roundMode:1|2;pressureSource:1|2};
  seed:string; knots:[number,number,number][];
}
export interface ShapeSnapshot {
  id:Id128;kind:'shape';generation:Revision;transform:[number,number,number,number,number,number];
  shape:ProgrammaticShapeInput['kind'];width:number;height:number;
  style:Required<NonNullable<ProgrammaticShapeInput['style']>>;
}
export interface PlainTextSnapshot {
  id:Id128;kind:'text';generation:Revision;fontId:Id128;content:string;width:number;
  transform:[number,number,number,number,number,number];
}
export interface SimpleConnectorSnapshot {
  id:Id128;kind:'connector';generation:Revision;transform:[number,number,number,number,number,number];
  start:Endpoint;end:Endpoint;routing:ConnectorRoute;bend:number;startMarker:ConnectorMarker;endMarker:ConnectorMarker;
  style:{stroke:{color:Color;width:number}|null;opacity:number};
}
export type SceneObject = Omit<ShapeSnapshot,'generation'> | Omit<PlainTextSnapshot,'generation'> | Omit<RoundStrokeSnapshot,'generation'> | Omit<SimpleConnectorSnapshot,'generation'>;
export interface SceneJson {version:1;objects:SceneObject[];}
export interface SceneBasis {readonly owner:string;documentId:Id128;target:{runtimeEpoch:Revision;viewId:Revision;viewEpoch:Revision;attachmentEpoch:Revision};generation:Revision;}
export type SceneImportResult = {status:'applied';basis:SceneBasis;generation:Revision;results:SceneImportItem[]} |
  {status:'failed';basis:SceneBasis;generation:Revision;results:SceneImportItem[];failed:{index:number;id:Id128;code:string;outcome:'rejected'|'unknown'};remainingFrom:number};
export type SceneImportItem = {id:Id128;status:'alreadyApplied'|'alreadyAbsent'}|{id:Id128;status:'applied';commit:CommitStamp&{operationId:Id128}};
export type ScenePatch = {action:'add';after:SceneObject}|{action:'remove';before:SceneObject}|{action:'update';before:SceneObject;after:SceneObject};
export interface IntentGroupRequest {groupId:Id128;basis:SceneBasis;}
export interface IntentGroupTransformRequest extends IntentGroupRequest {
  batchId:Id128;objectIds:Id128[];matrix:[number,number,number,number,number,number];
}
export interface IntentGroupShapeRequest extends IntentGroupRequest {
  batchId:Id128;objects:Extract<SceneObject,{kind:'shape'}>[];
}
export interface IntentGroupStatus {
  closed:boolean;historyApplied:boolean;
  batches:{batchId:Id128;commits:{operationId:Id128;runtimeEpoch:Revision;ordinal:Revision;generation:Revision}[]}[];
}
export type AtomicSceneResult = {basis:SceneBasis;generation:Revision;results:{id:Id128;status:'applied'|'alreadyApplied'}[]} &
  ({status:'applied';commit:CommitStamp&{operationId:Id128}} | {status:'noChange';commit?:never});
export type RoundStrokeInsert = Omit<RoundStrokeSnapshot,'id'|'kind'> & {objectId:Id128};
export type ProgrammaticObjectKind='shape'|'image'|'vectorPath'|'text'|'vectorStroke'|'dabStroke'|'connector'|'sticky'|'group'|'section'|'table';
export interface ProgrammaticObjectQueryResult {generation:Revision;objects:{objectId:Id128;kind:ProgrammaticObjectKind;bounds:[number,number,number,number];transform:[number,number,number,number,number,number]}[];}
export interface ObjectHierarchy {generation:Revision;selectionRevision:Revision;objects:{objectId:Id128;parentId:Id128|null;kind:ProgrammaticObjectKind;transform:[number,number,number,number,number,number];selected:boolean}[];}
export interface SceneIndex {generation:Revision;objects:{objectId:Id128;kind:ProgrammaticObjectKind}[];}
export type DataProgress = 0|1|2|3;
export interface OperationMetadata {version:1;owner:string;binding:Revision;operationId:Id128;documentId:Id128;kind:number;source:0|1|2|3;beforeGeneration:Revision;afterGeneration:Revision;commit:CommitStamp;localDurable:DataProgress;cloudSynced:DataProgress;}
export interface OperationPacket extends OperationMetadata {bytes:Uint8Array;}
export interface DataStatus {attached:boolean;closing:boolean;fault:boolean;pending:number;pendingBytes:number;capacity:number;byteCapacity:number;statusCapacity:4096;statusRecords:number;latest:OperationMetadata|null;releasedOrdinal:Revision;}
export interface Stamp {readonly owner:string;readonly token:[Revision,Revision,Revision,Revision,Revision,Revision,Revision,Revision];}
export type Color = [number,number,number,number];
export interface InkBrushConfig {version?:1|2|3;family:1|2|3|4|5|6;roundMode?:1|2;pressureSource?:1|2;size?:number;opacity?:number;color?:Color;markerAngle?:number;markerFlatness?:number;density?:number;textureScale?:number;deposition?:number;wetEdge?:number;laserFadeMs?:number;laserTailLength?:number;thinning?:number;minWidthRatio?:number;maxWidthRatio?:number;streamline?:number;smoothing?:number;easing?:1|2|3|4;pressureModel?:1|2;startTaper?:number;endTaper?:number;startCap?:boolean;endCap?:boolean;}
export interface DocumentBackground {mode:'plain'|'dots'|'grid'|'parchment'|'notebook';color:Color;patternColor:Color;}
export type PropertyValue = {type:'boolean';value:boolean}|{type:'float';value:number}|{type:'color';value:Color}|{type:'fill';value:Color|null}|{type:'patternFill';value:{version:1;color:Color;kind:1|2;angle:number;gap:number;width:number}}|{type:'blend'|'decoration';value:number}|{type:'stroke';value:Stroke|null};
export type ConnectorRoute = 1 | 2 | 3;
export type ConnectorMarker = 1 | 2 | 3 | 4 | 5;
export interface ConnectorDefaults {routing:ConnectorRoute;bend:number;startArrow:boolean;endArrow:boolean;startMarker:ConnectorMarker;endMarker:ConnectorMarker;}
export type ConnectorDecoration = {objectId?:Id128;generation?:Revision} & (
  {startArrow:boolean;endArrow:boolean;startMarker?:never;endMarker?:never} |
  ({startMarker:ConnectorMarker;endMarker?:ConnectorMarker}|{startMarker?:ConnectorMarker;endMarker:ConnectorMarker}) & {startArrow?:never;endArrow?:never}
);
export interface TextCreationDefaults {font:Id128|null;color:Color;}
export interface Stroke {color:Color;width:number;cap:1|2|3;join:{kind:'miter';limit:number}|{kind:'round'|'bevel'};dash:{segments:number[];offset:number}|null;}
export interface MultiProperty {total:number;eligible:Id128[];excluded:{objectId:Id128;reason:number}[];mixed:boolean;partial:boolean;available:boolean;availability:number;strokeWidthAvailable:boolean;uniformValue:PropertyValue|null;}
export interface MultiProjection {available:boolean;stamp:Stamp;roots:Id128[];properties:Record<string,MultiProperty>;}
export interface ResourceToken {readonly owner:string;readonly instance:Revision;resourceId:Id128;documentBinding:Revision;providerEpoch:Revision;resourceVersion:Revision;expectedSha256:string;requestId:Revision;lifetimeGeneration:Revision;}
export interface ResourceCatalog {revision:Revision;binding:Revision;entries:(InitialResources['entries'][number]&{token:ResourceToken|null})[];}
export interface InitialResources {revision:Revision;binding:Revision;entries:{resourceId:Id128;kind:1|2|3;revision:Revision;sha256:string;byteLength:Revision;decodeVersion:number;layoutVersion:number;metadata:number[]}[];}
export interface TextToken {runtime:Revision;attachment:Revision;view:Revision;adapter:Revision;session:Revision;projection:Revision;document:Id128;object:Id128;row:Id128;column:Id128;}
export interface TextSnapshot {phase:0|1|2|3|4;token:TextToken;sequence:Revision;composition:Revision;effect:Revision;projection:number[];preedit:number[];selection:[number,number];replacement:[number,number];width:number;format:TextFormat;formatObject:Id128;mixedFormat:boolean;hasText:boolean;geometry:{available:boolean;caret:number[];selection:number[][];diagnostics:string[]};}
export interface FontEntry {id:Id128;family:string;revision:Revision;contentHash:string;byteLength:number;status:number;diagnostic:string;fallback?:Id128|null;}
export interface FontImportOptions {fallback?:Id128;}
export interface ImportedFont {fontId:Id128;family:string;}
export interface DynamicFont {
  /** Stable SDK asset key. */
  key:string;
  label:string;
  /** The face and its required fallback are ready in this Runtime. */
  loaded:boolean;
}
export interface LoadedFont {
  key:string;
  label:string;
  /** Use with text.format() or text.setCreationDefaults(). */
  fontId:Id128;
}
export interface FontRestoreResult {
  /** Faces newly bound in this call. */
  loaded:readonly LoadedFont[];
  failed:readonly {fontId:Id128;reason:'unsupported'|'download-failed'|'binding-failed'}[];
}
export interface FontLoadOptions {onProgress?:(event:FontLoadProgress)=>void;}
export type FontLoadProgress = LoadedFont & (
  | {phase:'downloading';loadedBytes:number;totalBytes:number|null}
  | {phase:'binding'}
);
export interface RuntimeFonts {
  list():readonly DynamicFont[];
  load(key:string,options?:FontLoadOptions):Promise<LoadedFont>;
  load(options?:FontLoadOptions):Promise<FontRestoreResult>;
}
export interface ControllerFonts extends Omit<RuntimeFonts,'list'> {
  list():Promise<readonly DynamicFont[]>;
}
export interface FontCatalog {entries:FontEntry[];manifestRevision:Revision;bindingGeneration:Revision;}
export type Endpoint = {point:[number,number]}|{objectId:Id128;port:1|2|3|4;hint?:never}|{objectId:Id128;port?:never;hint?:[number,number]};
export interface ImageContent {resourceId:Id128;width:number;height:number;intrinsicWidth:number;intrinsicHeight:number;sourceRect:[number,number,number,number];}
export interface ImageReplaceTarget {objectId:Id128;generation:Revision;selectionRevision:Revision;}
export interface CommandResult {ok:true;requestId?:Revision;revision?:Revision;section?:{objectId:Id128;operationId:Id128;generation:Revision;canonical:number;projection:number;failure:number};}
export interface PendingLocalState {
 readonly revision:Revision;
 readonly intents:readonly {readonly token:{readonly runtimeInstance:Revision;readonly lifetimeGeneration:Revision;readonly serial:Revision};readonly kind:'erase'|'create'|'transform'|'undo'|'redo'|'imageImport';readonly phase:'active'|'queued'|'preparing'|'waiting'|'ready';readonly objectIds:readonly Id128[];readonly dependsOn:readonly Revision[]}[];
 readonly selection:{readonly selected:readonly Id128[];readonly primary:Id128|null;readonly bounds:readonly [number,number,number,number]|null};
}
export interface RuntimeState {pending?:PendingLocalState;documentId:Id128;target:{runtimeEpoch:Revision;viewId:Revision;viewEpoch:Revision;attachmentEpoch:Revision};generation:Revision;selectionRevision:Revision;selectionMode:0|1|2;eraserMode:1|2;eraserDiameter:number;inkStrokeCount:number;tool:number;shape:number;creationMode:boolean;objects:number;activeContacts:number;selected:Id128[];primary:Id128;canUndo:boolean;canRedo:boolean;text:{phase:number;session:Revision;sequence:Revision;composition:Revision;selection:[number,number]};lastCommit:{operationId:Id128;runtimeEpoch:Revision;ordinal:Revision;presentedGeneration:Revision;localDurable:DataProgress;cloudSynced:DataProgress};data:Omit<DataStatus,'latest'>&{latest:Omit<OperationMetadata,'owner'>|null};table:{objectId:Id128;rowId:Id128;columnId:Id128};camera:{scale:number;x:number;y:number};surface:{available:boolean;width:number;height:number};}
/** Title-local units before camera projection. Null titleFrame means no drawable title. */
export interface SectionTitleFrame {toWorld:[number,number,number,number,number,number];width:number;height:number;textWidth:number;textHeight:number;insetX:number;insetY:number;ellipsized:boolean;fontId:Id128;fontSize:number;baseline:number;lineHeight:number;}
export interface SectionOptions {objectId?:Id128;objects?:Id128[];parentId?:Id128|null;title?:string;boundary?:[number,number,number,number];generation?:Revision;selectionRevision?:Revision;}
export interface TextFormat {color?:[number,number,number,number];fontSize?:number;font?:Id128;bold?:boolean;italic?:boolean;underline?:boolean;strikethrough?:boolean;bulleted?:boolean;alignment?:1|2|3;}
export type AppearanceStamp = readonly [Revision,Revision,Revision,Revision,Revision,Revision,Revision,Revision];
export interface AppearanceValues {
 enabled:boolean;roughness:number;seed:Revision|null;styleVersion:1;fillKind:'none'|'solid'|'hachure'|'crosshatch';
 cornerRadius:number;fill:Color;stroke:Color;angle:number;gap:number;hatchWidth:number;strokeWidth:number;strokeEnabled:boolean;strokeCap:1|2|3;opacity:number;dash:number[];dashOffset:number;
}
export type AppearancePatch = Partial<Omit<AppearanceValues,'seed'|'styleVersion'>> & {reseed?:boolean};
export interface AppearanceSnapshot {available:boolean;writable:boolean;stamp:Stamp;eligible:Id128[];excluded:Id128[];fillEligible:Id128[];fillExcluded:Id128[];strokeEligible:Id128[];strokeExcluded:Id128[];radiusEligible:Id128[];radiusExcluded:Id128[];values:AppearanceValues;mixed:(keyof AppearanceValues)[];objects:{objectId:Id128;values:AppearanceValues}[];}
export interface AppearanceToken {readonly owner:string;readonly stamp:AppearanceStamp;readonly serial:Revision;}
export interface AppearanceResult extends CommandResult {applied:true;changed:boolean;generation:Revision;token:AppearanceToken;}
export interface AppearanceAPI {
 read():AppearanceSnapshot;readDefaults():AppearanceSnapshot;
 patch(patch:AppearancePatch,observation?:Pick<AppearanceSnapshot,'stamp'|'eligible'>):Promise<AppearanceResult>;
 setDefaults(patch:AppearancePatch):Promise<AppearanceResult>;
 begin(observation?:Pick<AppearanceSnapshot,'stamp'|'eligible'>):Promise<AppearanceResult>;
 updatePreview(token:AppearanceToken,patch:AppearancePatch):Promise<AppearanceResult>;
 commit(token:AppearanceToken):Promise<AppearanceResult>;cancel(token:AppearanceToken):Promise<AppearanceResult>;
}
export interface TableTarget {objectId:Id128;rowId:Id128;columnId:Id128;generation?:Revision;}
export type TableSnapshot = {available:false}|{available:true;editable:boolean;objectId:Id128;rowId:Id128;columnId:Id128;rows:{id:Id128;size:number}[];columns:{id:Id128;size:number}[];cells:{text:string;fill:Color;format:TextFormat;mixedFormat:boolean}[];grid:{version:1;color:Color;width:number};generation:Revision;};
export interface TableAPI {
 create(options?:{rows?:number;columns?:number;x?:number;y?:number;generation?:Revision}):Promise<CommandResult&{objectId:Id128;generation:Revision}>;
 navigate(direction:1|-1):Promise<CommandResult>;
 read(objectId?:Id128):TableSnapshot;select(target:TableTarget):Promise<CommandResult>;edit(target:TableTarget):Promise<TextSnapshot>;
 insertRow(options:{objectId:Id128;index:number;generation?:Revision}):Promise<CommandResult>;insertColumn(options:{objectId:Id128;index:number;generation?:Revision}):Promise<CommandResult>;
 removeRow(options:{objectId:Id128;rowId:Id128;generation?:Revision}):Promise<CommandResult>;removeColumn(options:{objectId:Id128;columnId:Id128;generation?:Revision}):Promise<CommandResult>;
 setRowHeight(options:{objectId:Id128;rowId:Id128;size:number;generation?:Revision}):Promise<CommandResult>;setColumnWidth(options:{objectId:Id128;columnId:Id128;size:number;generation?:Revision}):Promise<CommandResult>;
 setCellStyle(options:TableTarget&{fill?:Color;format?:Pick<TextFormat,'color'|'fontSize'|'font'|'bold'|'alignment'>}):Promise<CommandResult>;
 setGridStyle(options:{objectId:Id128;color?:Color;width?:number;generation?:Revision}):Promise<CommandResult>;
 setFill(options:{objectId:Id128;generation:Revision;fill:Color}):Promise<CommandResult&{objectId:Id128;generation:Revision}>;
 clearContent(options:{objectId:Id128;generation:Revision}):Promise<CommandResult&{objectId:Id128;generation:Revision}>;
}
export type VectorPathCommand = {op:'move'|'line';point:[number,number]}|{op:'quad';control:[number,number];point:[number,number]}|{op:'cubic';control1:[number,number];control2:[number,number];point:[number,number]}|{op:'close'};
export interface VectorPathOptions {objectId?:Id128;commands:VectorPathCommand[];fillRule?:'nonzero'|'evenodd';x?:number;y?:number;}
export interface VectorPathSnapshot {available:boolean;objectId:Id128;commands:VectorPathCommand[];fillRule:'nonzero'|'evenodd';transform:[number,number,number,number,number,number];appearance:AppearanceValues;generation:Revision;}
export interface RectangleTemplate {kind:'rectangle';width:number;height:number}
export interface TemplateScope {basis:SceneBasis;permissionRevision:Revision}
export interface TemplateIdentity {definitionId:Id128;sourceId:Id128;instanceId:Id128;materializedId:Id128}
export interface TemplateCommit {generation:Revision;commit:CommitStamp & {operationId:Id128}}
export type TemplateCreation = TemplateIdentity & TemplateCommit;
export type TemplateInstruction = {op:'setOpacity';target:Id128;value:number} | {op:'clearOpacity';target:Id128};
export interface TemplateMethods {
  readTemplatePermission(input:{basis:SceneBasis}):Promise<Revision>;
  instantiateTemplate(input:TemplateScope & {template:RectangleTemplate;theme:Color}):Promise<TemplateCreation>;
  readTemplateInstance(input:TemplateScope & {instanceId:Id128}):Promise<TemplateIdentity & {
    generation:Revision;template:RectangleTemplate;theme:Color;sourceOpacity:number;opacity:number;overridden:boolean}>;
  runTemplateScript(input:TemplateScope & {creation:TemplateCreation;budget:number;script:[TemplateInstruction]}):Promise<TemplateCommit>;
}
interface ControlMethods extends TemplateMethods {
  groupObjects(input:{objectIds:Id128[];generation:Revision}):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  orderObjects(input:{objectIds:Id128[];generation:Revision;placement:'front'|'back'}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  styleObjects(input:{objectIds:Id128[];generation:Revision;patch:AppearancePatch}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  updateTableCell(input:{objectId:Id128;rowId:Id128;columnId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  queryObjects(input?:{bounds?:[number,number,number,number];kinds?:ProgrammaticObjectKind[]}):ProgrammaticObjectQueryResult;
  readObjectHierarchy():ObjectHierarchy;
  readSceneIndex():Promise<SceneIndex>;
  readSceneBasis():Promise<SceneBasis>;
  exportSceneJson():Promise<{basis:SceneBasis;generation:Revision;scene:SceneJson}>;
  importSceneJson(scene:SceneJson,options:{basis:SceneBasis;signal?:{readonly aborted:boolean}}):Promise<SceneImportResult>;
  applyScenePatch(changes:ScenePatch[],options:{basis:SceneBasis;signal?:{readonly aborted:boolean}}):Promise<SceneImportResult>;
  importSceneJsonAtomic(scene:SceneJson,options:{basis:SceneBasis}):Promise<AtomicSceneResult>;
  applyScenePatchAtomic(changes:ScenePatch[],options:{basis:SceneBasis}):Promise<AtomicSceneResult>;
  beginIntentGroup(input:IntentGroupRequest):Promise<{ok:true}>;
  readIntentGroup(input:IntentGroupRequest):Promise<IntentGroupStatus>;
  finishIntentGroup(input:IntentGroupRequest):Promise<{ok:true}>;
  transformIntentGroup(input:IntentGroupTransformRequest):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  previewIntentGroupTransform(input:IntentGroupTransformRequest):Promise<{changed:boolean;preview:{objectId:Id128;matrix:[number,number,number,number,number,number]}[]}>;
  insertIntentGroupShapes(input:IntentGroupShapeRequest):Promise<{changed:true;generation:Revision;commit:CommitStamp&{operationId:Id128}}>;
  deleteObjects(input:{objectIds:Id128[];generation:Revision}):Promise<{changed:true;commit:CommitStamp&{operationId:Id128}}>;
  transformObjects(input:{objectIds:Id128[];matrix:[number,number,number,number,number,number];generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  createTextObject(input:{x:number;y:number;width:number;content:string;objectId?:Id128;generation?:Revision;expectedFont?:Id128}):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  updateTextObject(input:{objectId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;commit?:CommitStamp&{operationId:Id128}}>;
  updateStickyText(input:{objectId:Id128;content:string;generation:Revision}):Promise<{changed:boolean;childId:Id128|null;commit?:CommitStamp&{operationId:Id128}}>;
  readTextObject(objectId:Id128):{objectId:Id128;content:string;generation:Revision};
  readPlainText(objectId:Id128):Promise<PlainTextSnapshot>;
  createShape(input:ProgrammaticShapeInput):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  readShape(objectId:Id128):Promise<ShapeSnapshot>;
  submitStroke(input:ProgrammaticStrokeInput):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  readRoundStroke(objectId:Id128):Promise<RoundStrokeSnapshot>;
  insertRoundStroke(input:RoundStrokeInsert):Promise<{objectId:Id128;commit:CommitStamp&{operationId:Id128}}>;
  erasePath(input:{points:[number,number][];diameter:number}):Promise<{changed:boolean;affectedObjectIds:Id128[];commit?:CommitStamp&{operationId:Id128}}>;
  createVectorPath(options:VectorPathOptions):Promise<{objectId:Id128;generation:Revision}>;
  readVectorPath(objectId?:Id128):VectorPathSnapshot;
  table:TableAPI;
  appearance:AppearanceAPI;
  readonly version:'2.11.0.0';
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
  readBuildInfo():{ok:true;apiVersion:1;features:{objectClipboard:1;livePartialErase:1;shellAxis:1;resourceCustody:1;documentBackground:1;paperBackground:1;imageExport:1;table:1;tableBulkEdit:1;sketchStyle:1;patternFill:1;appearancePreview:1;sketchExtended:1;vectorPath:1;roundedCorners:1;fontFallback:2;fontImport:1;managedFonts:1;inkV2:1;compactStroke:1;materialInk:1;simulatedPressure:1;devicePressure:1;laserTransient:1;programmaticInk:1;programmaticShapes:1;scenePatchAtomic:1;sceneIncrementalCancellation:1;programmaticIntentGroup:1;programmaticText:1;programmaticTransform:1;programmaticDelete:1;programmaticQuery:1;objectHierarchy:1;programmaticGroup:1;programmaticStyle:1;programmaticOrder:1;programmaticCell:1;programmaticImage:1;flowchart:1;textCreationDefaults:1;diagnosticCacheProfiles:1;diagnosticCacheUsage:1;inkPreviewColor:1;inkPreviewHold:1;clearInk:1;boardColorMode:1;nearhubLegacyImport:0|1;windowsInkPreview?:1;windowsRoundInk?:0|1;windowsBoardInkPreview?:0|1;windowsAnnotationInkPresenter?:0|1};sdkVersion:string;sdkSemver:string;version:string;buildNumber:number;sourceRevision:string;dirty:boolean;platform:string};
  readState():RuntimeState;
  /** Per-view display only. Dark maps HSL lightness L to 1 - L while preserving hue, saturation and alpha. */
  readBoardColorMode():BoardColorMode;
  setBoardColorMode(mode:BoardColorMode):Promise<BoardColorMode>;
  readBackground():DocumentBackground;
  /** Read-only committed content; owned bytes. Default complete visible content, 16px padding. */
  exportImage(options?:ImageExportOptions):Promise<ImageExportResult>;
  setBackground(value:DocumentBackground):Promise<CommandResult>;
  subscribeOperations(listener:(packet:OperationPacket)=>void):()=>void;
  subscribeState(listener:(state:RuntimeState)=>void):()=>void;
  dispatchEvents():Promise<void>;
  data:{attach(options?:{capacity?:number;byteCapacity?:number}):DataStatus;status():DataStatus;
    readNext(after?:OperationMetadata|null):OperationPacket|null;
    release(through:OperationMetadata):CommandResult;
    reportStatus(packet:OperationMetadata,localDurable:DataProgress,cloudSynced:DataProgress):CommandResult;};
  copySelection():Promise<{version:1;bytes:Uint8Array;stamp:Stamp;roots:Id128[];objectCount:number}>;
  cutSelection(stamp:Stamp):Promise<CommandResult>;
  duplicateSelection(options?:{offset?:[number,number]}):Promise<CommandResult>;
  pasteObjects(bytes:Uint8Array,options?:{offset?:[number,number]}):Promise<CommandResult>;
  readSelection():{count:number;roots:Id128[];primary:Id128;status:number;reason:number;groupScope:Id128|null;groupScopeBounds:[number,number,number,number]|null;bounds:[number,number,number,number]|null;actions:{available:boolean;state:number;reason:number}[];generation:Revision;selectionRevision:Revision;kind:number;width:number;height:number;transform:[number,number,number,number,number,number]|null;appearance:{fill:Color;stroke:Color;strokeWidth:number;opacity:number;fillEnabled:boolean;strokeEnabled:boolean}|null};
  selectTool(name:'ink'|'select'|'objectEraser'|'partialEraser'|'hand'|'text'):Promise<CommandResult>;
  selectShape(name:'rectangle'|'ellipse'|'triangle'|'line'|'arrow'|'sticky'|'table'|'section'|'diamond'|'parallelogram'):Promise<CommandResult>;
  setSelectionMode(name:'point'|'rectangle'|'lasso'):Promise<CommandResult>;
  setInk(options:{size?:number;opacity?:number;color?:[number,number,number,number]}):Promise<CommandResult>;
  setEraser(options:{mode:1|2;diameter?:number}):Promise<CommandResult>;
  brushPresets():{profileId:string;revision:number}[];selectBrush(profileId:string,revision:number):Promise<CommandResult>;
  setBrushConfig(value:InkBrushConfig):Promise<CommandResult>;readBrushConfig():Required<InkBrushConfig>|null;
  setAppearance(options:{selected?:boolean;fill?:Color;stroke?:Color;fillEnabled?:boolean;strokeEnabled?:boolean;strokeWidth?:number;opacity?:number}):Promise<CommandResult>;
  orderSelection(front:boolean):Promise<CommandResult>;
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
  readSimpleConnector(objectId:Id128):Promise<SimpleConnectorSnapshot>;
  readConnectorDefaults():ConnectorDefaults;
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
/** All owner-dependent calls cross an asynchronous platform boundary. */
type AsyncMethods<T> = {readonly [K in keyof T]: T[K] extends (...args:infer A)=>infer R
 ? K extends 'subscribeState'|'subscribeOperations' ? T[K] : (...args:A)=>Promise<Awaited<R>>
 : T[K] extends object ? AsyncMethods<T[K]> : T[K]};
export type Controller = AsyncMethods<Omit<ControlMethods,'fonts'>> & {readonly fonts:ControllerFonts};
export type CacheProfile = 'low' | 'medium' | 'high' | 'higher' | 'extreme' | 'maximum' | 'ultra' | 'unlimited';
export interface DiagnosticsOptions {
 /** Omit to use the packaged platform default. */
 readonly cacheProfile?:CacheProfile;
}
export interface CacheProfileState {
 readonly profile:CacheProfile | 'default';
 readonly supportedProfiles:readonly CacheProfile[];
 /** Effective derived memory budgets in bytes, per renderer. Null means unbounded by the preset. */
 readonly limits:{
  readonly optionalBytes:number | null;
  readonly sharedBytes:number | null;
  readonly entryBytes:number | null;
 };
}
export interface CacheUsageState {
 /** Exact decimal byte counts charged to the SDK renderer budgets. */
 readonly canonicalBytes:string;
 readonly previewBytes:string;
}
export interface ControllerOptions {
 /** Runtime-local diagnostics settings, applied before binding a surface. */
 diagnostics?:DiagnosticsOptions;
 /** Required for restore. Omit to allocate an independent document ID. */
 documentId?:Id128;  initialResources?:InitialResources;
 permission?:'unconfigured'|'localSingleUser'|'contextUnavailable';
 restore?:{bytes:Uint8Array;metadata:{documentRevision:Revision;recoveryFrontier:number[];checkpointDigest:number[];resourceBinding:Revision}};
 onError?:(error:AxiomError)=>void;
}

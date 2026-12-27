import type Long from 'long';
// Generated from the Axiom descriptor; bytes are Uint8Array and 64-bit integers are Long.
export interface Id128 {
  value?: Uint8Array;
}
export interface OrderKey {
  value?: Uint8Array;
}
export type PatternKind = 0 | 1 | 2;
export type StrokeCap = 0 | 1 | 2 | 3;
export type BlendModeValue = 0 | 1;
export type ConnectorDecorationValue = 0 | 1 | 2 | 3 | 4 | 5;
export interface ColorValue {
  r?: number;
  g?: number;
  b?: number;
  a?: number;
}
export interface NoFill {
}
export interface SolidFill {
  color?: ColorValue;
}
export interface PatternFillV1 {
  version?: number;
  color?: ColorValue;
  kind?: PatternKind;
  angle?: number;
  gap?: number;
  width?: number;
}
export interface CornerStyleV1 {
  version?: number;
  radius?: number;
}
export interface SketchStyleV1 {
  version?: number;
  seed?: Long;
  roughness?: number;
  enabled?: boolean;
}
export interface FillStyleValue {
  none?: NoFill;
  solid?: SolidFill;
  pattern?: PatternFillV1;
}
export interface NoStroke {
}
export interface MiterJoin {
  limit?: number;
}
export interface RoundJoin {
}
export interface BevelJoin {
}
export interface StrokeJoin {
  miter?: MiterJoin;
  round?: RoundJoin;
  bevel?: BevelJoin;
}
export interface SolidDash {
}
export interface DashPattern {
  segments?: number[];
  offset?: number;
}
export interface StrokeDash {
  solid?: SolidDash;
  pattern?: DashPattern;
}
export interface SolidStroke {
  color?: ColorValue;
  width?: number;
  cap?: StrokeCap;
  join?: StrokeJoin;
  dash?: StrokeDash;
}
export interface StrokeStyleValue {
  none?: NoStroke;
  solid?: SolidStroke;
}
export type PropertyValueKind = 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9;
export interface PropertyValue {
  boolValue?: boolean;
  f32Value?: number;
  colorValue?: ColorValue;
  fillStyle?: FillStyleValue;
  strokeStyle?: StrokeStyleValue;
  blendMode?: BlendModeValue;
  connectorDecoration?: ConnectorDecorationValue;
  sketchStyle?: SketchStyleV1;
  cornerStyle?: CornerStyleV1;
}
export interface PropertyEntry {
  fieldId?: number;
  value?: PropertyValue;
}
export interface PropertyBag {
  entries?: PropertyEntry[];
}
export type ParagraphAlignment = 0 | 1 | 2 | 3 | 4;
export interface TextStyle {
  fontResourceId?: Id128;
  fontSize?: number;
  weight?: number;
  italic?: boolean;
  underline?: boolean;
  color?: ColorValue;
  strikethrough?: boolean;
}
export interface ParagraphStyle {
  alignment?: ParagraphAlignment;
  lineHeight?: number;
  spacingBefore?: number;
  spacingAfter?: number;
  bulleted?: boolean;
}
export interface TextRun {
  text?: string;
  style?: TextStyle;
}
export interface Paragraph {
  paragraphId?: Id128;
  style?: ParagraphStyle;
  runs?: TextRun[];
}
export interface RichTextDocument {
  paragraphs?: Paragraph[];
}
export interface RichTextLayoutV2 {
  wrapWidth?: number;
}
export interface RichTextContent {
  document?: RichTextDocument;
  layout?: RichTextLayoutV2;
}
export interface RichTextStateV2 {
  kindVersion?: number;
  document?: RichTextDocument;
  layout?: RichTextLayoutV2;
}
export interface SetRichTextLayoutStep {
  targetKindVersion?: number;
  layout?: RichTextLayoutV2;
}
export interface RestoreRichTextStateStep {
  state?: RichTextStateV2;
}
export interface InsertTextStep {
  paragraphId?: Id128;
  scalarOffset?: number;
  text?: string;
  style?: TextStyle;
}
export interface DeleteTextStep {
  paragraphId?: Id128;
  startScalar?: number;
  scalarCount?: number;
}
export interface SetInlineStyleStep {
  paragraphId?: Id128;
  startScalar?: number;
  scalarCount?: number;
  style?: TextStyle;
}
export interface SplitParagraphStep {
  paragraphId?: Id128;
  scalarOffset?: number;
  newParagraphId?: Id128;
}
export interface MergeParagraphStep {
  firstParagraphId?: Id128;
  secondParagraphId?: Id128;
}
export interface SetParagraphStyleStep {
  paragraphId?: Id128;
  style?: ParagraphStyle;
}
export interface RichTextStep {
  insertText?: InsertTextStep;
  deleteText?: DeleteTextStep;
  splitParagraph?: SplitParagraphStep;
  mergeParagraph?: MergeParagraphStep;
  setInlineStyle?: SetInlineStyleStep;
  setParagraphStyle?: SetParagraphStyleStep;
  setLayout?: SetRichTextLayoutStep;
  restoreState?: RestoreRichTextStateStep;
}
export interface RichTextDelta {
  deltaVersion?: number;
  steps?: RichTextStep[];
  expectedStateDigest?: Uint8Array;
}
export type DesignAxis = 0 | 1 | 2;
export type DesignAlign = 0 | 1 | 2 | 3;
export type DesignSizing = 0 | 1 | 2 | 3;
export type InstanceOverrideAction = 0 | 1 | 2;
export type VariableType = 0 | 1 | 2 | 3;
export type EndpointAffinity = 0 | 1 | 2;
export type DesignTargetKind = 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9;
export type TextContainerKind = 0 | 1 | 2 | 3;
export interface DesignDimension {
  sizing?: DesignSizing;
  fixedValue?: number;
}
export interface FrameChildConstraint {
  objectId?: Id128;
  width?: DesignDimension;
  height?: DesignDimension;
}
export interface FrameContentV1 {
  version?: number;
  axis?: DesignAxis;
  width?: DesignDimension;
  height?: DesignDimension;
  paddingLeft?: number;
  paddingTop?: number;
  paddingRight?: number;
  paddingBottom?: number;
  gap?: number;
  mainAlign?: DesignAlign;
  crossAlign?: DesignAlign;
  children?: FrameChildConstraint[];
}
export interface SourcePathElement {
  definitionId?: Id128;
  sourceObjectId?: Id128;
}
export interface SourcePath {
  elements?: SourcePathElement[];
}
export interface InstanceMapping {
  source?: SourcePath;
  materializedId?: Id128;
}
export interface InstanceOverride {
  overrideId?: Id128;
  target?: DesignTarget;
  action?: InstanceOverrideAction;
  propertyValue?: PropertyValue;
  designValue?: DesignValue;
  maskedChild?: SourcePath;
}
export interface ComponentInstanceContentV1 {
  version?: number;
  definitionId?: Id128;
  mappings?: InstanceMapping[];
  overrides?: InstanceOverride[];
}
export interface DesignValue {
  color?: ColorValue;
  spacing?: number;
  textStyle?: TextStyle;
}
export interface TextEndpoint {
  endpointId?: Id128;
  paragraphId?: Id128;
  scalarOffset?: number;
  affinity?: EndpointAffinity;
}
export interface TextRange {
  rangeId?: Id128;
  start?: TextEndpoint;
  end?: TextEndpoint;
}
export interface TextContainer {
  kind?: TextContainerKind;
  rowId?: Id128;
  columnId?: Id128;
}
export interface DesignTarget {
  objectId?: Id128;
  instanceSource?: SourcePath;
  kind?: DesignTargetKind;
  propertyFieldId?: number;
  textRangeId?: Id128;
  textContainer?: TextContainer;
}
export interface Vec2 {
  x?: number;
  y?: number;
}
export interface Rect2 {
  x?: number;
  y?: number;
  width?: number;
  height?: number;
}
export interface NormalizedRect {
  x?: number;
  y?: number;
  width?: number;
  height?: number;
}
export interface Transform2D {
  a?: number;
  b?: number;
  c?: number;
  d?: number;
  tx?: number;
  ty?: number;
}
export type FillRule = 0 | 1 | 2;
export interface MoveTo {
  point?: Vec2;
}
export interface LineTo {
  end?: Vec2;
}
export interface QuadTo {
  control?: Vec2;
  end?: Vec2;
}
export interface CubicTo {
  control1?: Vec2;
  control2?: Vec2;
  end?: Vec2;
}
export interface ClosePath {
}
export interface PathCommand {
  moveTo?: MoveTo;
  lineTo?: LineTo;
  quadTo?: QuadTo;
  cubicTo?: CubicTo;
  closePath?: ClosePath;
}
export interface VectorPathGeometry {
  fillRule?: FillRule;
  commands?: PathCommand[];
}
export interface VectorPathContent {
  geometry?: VectorPathGeometry;
}
export type BrushBlendMode = 0 | 1 | 2;
export interface CurvePoint01 {
  x?: number;
  y?: number;
}
export interface PiecewiseLinearCurve01 {
  points?: CurvePoint01[];
}
export interface PressureMapping {
  enabled?: boolean;
  sizeCurve?: PiecewiseLinearCurve01;
  opacityCurve?: PiecewiseLinearCurve01;
}
export interface TiltMapping {
  enabled?: boolean;
  sizeInfluence?: number;
  angleInfluence?: number;
}
export interface SmoothingSettings {
  amount?: number;
}
export interface SpacingSettings {
  normalizedSpacing?: number;
}
export interface BrushDescriptor {
  brushFamilyId?: number;
  brushVersion?: number;
  color?: ColorValue;
  nominalSize?: number;
  opacity?: number;
  pressure?: PressureMapping;
  tilt?: TiltMapping;
  smoothing?: SmoothingSettings;
  spacing?: SpacingSettings;
  textureResourceId?: Id128;
  blendMode?: BrushBlendMode;
}
export interface StrokeSample {
  position?: Vec2;
  pressure?: number;
  tilt?: Vec2;
}
export interface VectorStrokeData {
  samples?: StrokeSample[];
}
export interface DabInstance {
  center?: Vec2;
  size?: number;
  rotation?: number;
  opacity?: number;
}
export interface DabStrokeData {
  dabs?: DabInstance[];
}
export interface StrokeRecord {
  brush?: BrushDescriptor;
  deterministicSeed?: Long;
  vector?: VectorStrokeData;
  dab?: DabStrokeData;
}
export interface VectorStrokeContent {
  stroke?: StrokeRecord;
}
export interface DabStrokeContent {
  stroke?: StrokeRecord;
}
export interface BrushStageBinding {
  stageId?: number;
  declaredMode?: number;
  active?: boolean;
  nodeId?: number;
  nodeVersion?: number;
}
export interface BrushVectorParameters {
  size?: number;
  thinning?: number;
  smoothing?: number;
  streamline?: number;
  pressureSource?: number;
  missingPressure?: number;
  easingId?: number;
  startCap?: boolean;
  endCap?: boolean;
  startTaper?: number;
  endTaper?: number;
}
export interface BrushSolidPaint {
  red?: number;
  green?: number;
  blue?: number;
  alpha?: number;
  opacity?: number;
  blend?: number;
  colorSpace?: number;
}
export interface BrushResourceBinding {
  resourceId?: Id128;
  contentSha256?: Uint8Array;
  kind?: number;
  decodeVersion?: number;
  channel?: number;
  colorSpace?: number;
  sampling?: number;
  wrap?: number;
}
export interface BrushExecutionSnapshot {
  snapshotVersion?: number;
  packageId?: Id128;
  packageRevision?: number;
  pipelineVersion?: number;
  defaultsVersion?: number;
  profileId?: number;
  stages?: BrushStageBinding[];
  vector?: BrushVectorParameters;
  paint?: BrushSolidPaint;
  resources?: BrushResourceBinding[];
  seed?: Long;
  signalSchemaVersion?: number;
  materialMode?: number;
  markerHeadAngle?: number;
  markerHeadWidth?: number;
}
export interface BrushConfirmedSample {
  position?: Vec2;
  pressure?: number;
}
export interface BrushVectorOutput {
  outline?: Vec2[];
  fillRule?: number;
  closed?: boolean;
}
export interface BrushStrokeRecord {
  snapshot?: BrushExecutionSnapshot;
  confirmedSamples?: BrushConfirmedSample[];
  vectorOutput?: BrushVectorOutput;
}
export interface BrushStrokeContent {
  stroke?: BrushStrokeRecord;
}
export interface DabBrushStrokeRecord {
  snapshot?: BrushExecutionSnapshot;
  confirmedSamples?: BrushConfirmedSample[];
  dabOutput?: DabStrokeData;
  dabDigest?: Long;
}
export interface DabBrushStrokeContent {
  stroke?: DabBrushStrokeRecord;
}
export interface EraseKnot {
  position?: Vec2;
  radius?: number;
}
export interface EraseCubicSegment {
  p0?: EraseKnot;
  p1?: EraseKnot;
  control1?: Vec2;
  control2?: Vec2;
}
export interface SweptCircleMask {
  segments?: EraseCubicSegment[];
}
export interface FilledPathMask {
  path?: VectorPathGeometry;
}
export interface EraseMaskGeometry {
  sweptCircle?: SweptCircleMask;
  filledPath?: FilledPathMask;
}
export interface EraseMaskRecord {
  maskId?: Id128;
  geometry?: EraseMaskGeometry;
}
export type ConnectorRouting = 0 | 1 | 2 | 3;
export interface AutoPerimeterAnchor {
  hint?: Vec2;
}
export interface StablePortAnchor {
  portId?: number;
}
export interface AnchorRef {
  autoPerimeter?: AutoPerimeterAnchor;
  stablePort?: StablePortAnchor;
}
export interface FreePointEndpoint {
  point?: Vec2;
}
export interface AttachedEndpoint {
  targetObjectId?: Id128;
  anchor?: AnchorRef;
}
export interface ConnectorEndpoint {
  freePoint?: FreePointEndpoint;
  attached?: AttachedEndpoint;
}
export interface ConnectorContent {
  start?: ConnectorEndpoint;
  end?: ConnectorEndpoint;
  routing?: ConnectorRouting;
  bend?: number;
}
export interface SectionContent {
  boundary?: Rect2;
  title?: string;
  padding?: number;
  headerHeight?: number;
}
export interface TableAxis {
  id?: Id128;
  size?: number;
}
export interface TableCell {
  text?: RichTextContent;
  fill?: ColorValue;
}
export interface TableGridStyle {
  version?: number;
  color?: ColorValue;
  width?: number;
}
export interface TableContent {
  rows?: TableAxis[];
  columns?: TableAxis[];
  cells?: TableCell[];
  grid?: TableGridStyle;
}
export interface EditTableOp {
  objectId?: Id128;
  action?: number;
  expected?: TableContent;
  replacement?: TableContent;
}
export interface CompactBrushConfig {
  version?: number;
  algorithmVersion?: number;
  signalVersion?: number;
  materialVersion?: number;
  family?: number;
  roundMode?: number;
  pressureSource?: number;
  paint?: number[];
  size?: number;
  opacity?: number;
  markerAngle?: number;
  markerFlatness?: number;
  density?: number;
  textureScale?: number;
  deposition?: number;
  wetEdge?: number;
  materialResourceId?: string;
  materialResourceSha256?: string;
  materialSamplingVersion?: number;
  laserFadeMs?: number;
  laserTailLength?: number;
  thinning?: number;
  streamline?: number;
  smoothing?: number;
  easing?: number;
  pressureModel?: number;
  startTaper?: number;
  endTaper?: number;
  startCap?: boolean;
  endCap?: boolean;
  minWidthRatio?: number;
  maxWidthRatio?: number;
}
export interface CompactStrokeContent {
  config?: CompactBrushConfig;
  seed?: Long;
  knotCount?: number;
  positionsLe?: Uint8Array;
  effectivePressureLe?: Uint8Array;
}
export type ImageContentMode = 0 | 1 | 2 | 3;
export interface Placement {
  parentId?: Id128;
  orderKey?: OrderKey;
}
export interface ShapeContent {
  shapeKind?: number;
  width?: number;
  height?: number;
  label?: RichTextContent;
}
export interface ImageContent {
  resourceId?: Id128;
  intrinsicWidth?: number;
  intrinsicHeight?: number;
  sourceRect?: NormalizedRect;
  contentMode?: ImageContentMode;
  width?: number;
  height?: number;
}
export interface StickyContent {
  width?: number;
  height?: number;
}
export interface GroupContent {
}
export interface ObjectContent {
  shape?: ShapeContent;
  image?: ImageContent;
  vectorPath?: VectorPathContent;
  richText?: RichTextContent;
  vectorStroke?: VectorStrokeContent;
  dabStroke?: DabStrokeContent;
  connector?: ConnectorContent;
  sticky?: StickyContent;
  group?: GroupContent;
  brushStroke?: BrushStrokeContent;
  dabBrushStroke?: DabBrushStrokeContent;
  section?: SectionContent;
  table?: TableContent;
  compactStroke?: CompactStrokeContent;
  frame?: FrameContentV1;
  componentInstance?: ComponentInstanceContentV1;
}
export interface ObjectRecord {
  id?: Id128;
  kindId?: number;
  kindVersion?: number;
  placement?: Placement;
  transform?: Transform2D;
  properties?: PropertyBag;
  content?: ObjectContent;
  eraseMasks?: EraseMaskRecord[];
}
export type DesignIdentityScope = 0 | 1 | 2 | 3 | 4;
export type DesignIdentityRole = 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15;
export type DesignIdentityOriginKind = 0 | 1 | 2;
export type DesignTextRepairAction = 0 | 1 | 2;
export interface ComponentDefinitionV1 {
  definitionId?: Id128;
  revision?: Long;
  rootSourceId?: Id128;
  sourceObjects?: ObjectRecord[];
}
export interface VariableV1 {
  variableId?: Id128;
  type?: VariableType;
  defaultValue?: DesignValue;
}
export interface ModeValueV1 {
  variableId?: Id128;
  value?: DesignValue;
}
export interface ThemeModeV1 {
  modeId?: Id128;
  values?: ModeValueV1[];
}
export interface BindingV1 {
  bindingId?: Id128;
  target?: DesignTarget;
  variableId?: Id128;
}
export interface LocalOverrideV1 {
  overrideId?: Id128;
  target?: DesignTarget;
  value?: DesignValue;
}
export interface DesignIdentityKeyV1 {
  scope?: DesignIdentityScope;
  id?: Id128;
  owner?: Id128;
  textContainer?: TextContainer;
}
export interface DesignIdentityCopySourceV1 {
  source?: DesignIdentityKeyV1;
  outerInstance?: Id128;
  sourcePath?: SourcePath;
  sourcePreimageDigest?: Uint8Array;
}
export interface DesignIdentityOriginV1 {
  kind?: DesignIdentityOriginKind;
  creationOperation?: Id128;
  adoptionBasis?: Uint8Array;
  initialRole?: DesignIdentityRole;
  initialOwner?: Id128;
  initialPath?: SourcePath;
  copySource?: DesignIdentityCopySourceV1;
}
export interface DesignIdentityRecordV1 {
  key?: DesignIdentityKeyV1;
  origin?: DesignIdentityOriginV1;
  role?: DesignIdentityRole;
  currentOwner?: Id128;
  currentPath?: SourcePath;
  retiredBy?: Id128;
}
export interface DesignStateV1 {
  version?: number;
  definitions?: ComponentDefinitionV1[];
  variables?: VariableV1[];
  modes?: ThemeModeV1[];
  activeModeId?: Id128;
  bindings?: BindingV1[];
  localOverrides?: LocalOverrideV1[];
  ranges?: TextRange[];
  documentIdentities?: DesignIdentityRecordV1[];
  scopedIdentities?: DesignIdentityRecordV1[];
}
export interface ObjectTransitionV1 {
  objectId?: Id128;
  before?: ObjectRecord;
  after?: ObjectRecord;
}
export interface DesignTextOwnerV1 {
  objectId?: Id128;
  definitionId?: Id128;
  container?: TextContainer;
}
export interface DesignTextRepairV1 {
  stepIndex?: number;
  rangeId?: Id128;
  action?: DesignTextRepairAction;
  before?: TextRange;
  after?: TextRange;
}
export interface DesignTextTransitionV1 {
  owner?: DesignTextOwnerV1;
  delta?: RichTextDelta;
  repairs?: DesignTextRepairV1[];
}
export interface EditDesignStateOpV1 {
  before?: DesignStateV1;
  after?: DesignStateV1;
  objects?: ObjectTransitionV1[];
  textTransitions?: DesignTextTransitionV1[];
  inverseOfOperationId?: Id128;
}
export interface DocumentBackgroundV1 {
  version?: number;
  mode?: number;
  color?: ColorValue;
  patternColor?: ColorValue;
}
export interface SetDocumentBackgroundOp {
  value?: DocumentBackgroundV1;
}
export interface ImageResourceMetadataV1 {
  schemaVersion?: number;
  pixelWidth?: number;
  pixelHeight?: number;
  colorPolicy?: number;
}
export interface FontResourceMetadataV2 {
  schemaVersion?: number;
  collectionIndex?: number;
  layoutProfile?: number;
  fallbackResourceId?: Uint8Array;
}
export interface FontResourceMetadataV1 {
  schemaVersion?: number;
  collectionIndex?: number;
  layoutProfile?: number;
}
export interface BrushResourceMetadataV1 {
  schemaVersion?: number;
  assetRole?: number;
  pixelWidth?: number;
  pixelHeight?: number;
  colorPolicy?: number;
}
export interface DocumentSnapshot {
  documentId?: Id128;
  schemaVersion?: number;
  objects?: ObjectRecord[];
  manifest?: ResourceManifest;
  documentRevision?: Long;
  recoveryFrontier?: Uint8Array;
  digestAlgorithm?: number;
  documentDigest?: Uint8Array;
  capabilityRequirements?: Uint8Array;
  checkpointDigest?: Uint8Array;
  background?: DocumentBackgroundV1;
  designState?: DesignStateV1;
}
export interface ResourceManifestEntry {
  resourceId?: Id128;
  resourceKind?: number;
  resourceRevision?: Long;
  contentHash?: string;
  byteLength?: Long;
  decodeVersion?: number;
  layoutVersion?: number;
  metadata?: Uint8Array;
}
export interface ResourceManifestTombstone {
  resourceId?: Id128;
  retiredRevision?: Long;
  lastContentHash?: string;
  removalOperationId?: Id128;
  preimage?: ResourceManifestEntry;
  lineageToken?: Uint8Array;
}
export interface ResourceManifest {
  schemaVersion?: number;
  entries?: ResourceManifestEntry[];
  manifestRevision?: Long;
  retiredEntries?: ResourceManifestTombstone[];
}
export interface RecoveryFrontierV1 {
  version?: number;
  kind?: number;
  sequence?: Long;
}
export interface CapabilityRequirementsV1 {
  requiredIds?: string[];
}
export interface ContainerStructuralExpectation {
  objectId?: Id128;
  kindId?: number;
  kindVersion?: number;
  placementBefore?: Placement;
  transformBefore?: Transform2D;
}
export interface ContainerChildExpectation {
  objectId?: Id128;
  orderKey?: OrderKey;
}
export interface ContainerChildrenExpectation {
  parentId?: Id128;
  completeMembers?: ContainerChildExpectation[];
}
export interface ContainerTopologyGuard {
  nodes?: ContainerStructuralExpectation[];
  childSets?: ContainerChildrenExpectation[];
}
export interface ContainerRelocation {
  objectId?: Id128;
  placementAfter?: Placement;
  transformAfter?: Transform2D;
}
export interface ContainerOrderOnlyEdit {
  objectId?: Id128;
  orderKeyAfter?: OrderKey;
}
export interface IntroduceWrappersEffect {
  containers?: ObjectRecord[];
}
export interface ReleaseWrappersEffect {
  containersBefore?: ObjectRecord[];
}
export interface RelocateObjectsEffect {
}
export interface EditContainerTopologyOp {
  guard?: ContainerTopologyGuard;
  relocations?: ContainerRelocation[];
  orderOnlyEdits?: ContainerOrderOnlyEdit[];
  introduceWrappers?: IntroduceWrappersEffect;
  releaseWrappers?: ReleaseWrappersEffect;
  relocateObjects?: RelocateObjectsEffect;
}
export interface SectionContentEdit {
  objectId?: Id128;
  expectedKindVersion?: number;
  expectedContent?: SectionContent;
  replacementContent?: SectionContent;
}
export interface SetSectionContentOp {
  items?: SectionContentEdit[];
  geometryBasis?: ContainerStructuralExpectation[];
}
export type PropertyPatchAction = 0 | 1 | 2;
export interface InsertObjectsOp {
  objects?: ObjectRecord[];
}
export interface DeleteObjectsOp {
  objectIds?: Id128[];
}
export interface RestoreObjectsOp {
  objects?: ObjectRecord[];
}
export interface PlacementItem {
  objectId?: Id128;
  placement?: Placement;
}
export interface SetPlacementsOp {
  items?: PlacementItem[];
}
export interface TransformItem {
  objectId?: Id128;
  transform?: Transform2D;
}
export interface SetTransformsOp {
  items?: TransformItem[];
}
export interface PropertyPatch {
  objectId?: Id128;
  fieldId?: number;
  action?: PropertyPatchAction;
  value?: PropertyValue;
}
export interface PatchPropertiesOp {
  patches?: PropertyPatch[];
}
export interface ObjectSizeItem {
  objectId?: Id128;
  width?: number;
  height?: number;
}
export interface SetObjectSizeOp {
  items?: ObjectSizeItem[];
}
export interface SetVectorPathGeometryOp {
  objectId?: Id128;
  geometry?: VectorPathGeometry;
}
export interface SetImageContentOp {
  objectId?: Id128;
  content?: ImageContent;
}
export interface AddStrokeOp {
  object?: ObjectRecord;
}
export interface StrokeSplit {
  sourceStrokeId?: Id128;
  replacements?: ObjectRecord[];
}
export interface SplitStrokesOp {
  splits?: StrokeSplit[];
}
export interface EraseMaskAddItem {
  objectId?: Id128;
  masks?: EraseMaskRecord[];
}
export interface AddEraseMasksOp {
  items?: EraseMaskAddItem[];
}
export interface EraseMaskRemoveItem {
  objectId?: Id128;
  maskIds?: Id128[];
}
export interface RemoveEraseMasksOp {
  items?: EraseMaskRemoveItem[];
}
export interface EditRichTextOp {
  objectId?: Id128;
  delta?: RichTextDelta;
}
export interface SetConnectorContentOp {
  objectId?: Id128;
  content?: ConnectorContent;
}
export interface ResourceExpectation {
  resourceId?: Id128;
  state?: number;
  revision?: Long;
}
export interface ReactivateResource {
  entry?: ResourceManifestEntry;
  expectedRemovalOperationId?: Id128;
  expectedPreimage?: ResourceManifestEntry;
  expectedLineageToken?: Uint8Array;
}
export interface UpdateResourceManifestOp {
  upserts?: ResourceManifestEntry[];
  removes?: Id128[];
  expectations?: ResourceExpectation[];
  reactivations?: ReactivateResource[];
  expectedManifestRevision?: Long;
}
export interface OperationPayload {
  insertObjects?: InsertObjectsOp;
  deleteObjects?: DeleteObjectsOp;
  restoreObjects?: RestoreObjectsOp;
  setPlacements?: SetPlacementsOp;
  setTransforms?: SetTransformsOp;
  patchProperties?: PatchPropertiesOp;
  setObjectSize?: SetObjectSizeOp;
  setVectorPathGeometry?: SetVectorPathGeometryOp;
  setImageContent?: SetImageContentOp;
  addStroke?: AddStrokeOp;
  splitStrokes?: SplitStrokesOp;
  addEraseMasks?: AddEraseMasksOp;
  removeEraseMasks?: RemoveEraseMasksOp;
  editRichText?: EditRichTextOp;
  setConnectorContent?: SetConnectorContentOp;
  updateResourceManifest?: UpdateResourceManifestOp;
  setSectionContent?: SetSectionContentOp;
  editContainerTopology?: EditContainerTopologyOp;
  setDocumentBackground?: SetDocumentBackgroundOp;
  editTable?: EditTableOp;
  editDesignState?: EditDesignStateOpV1;
}
export interface Operation {
  operationId?: Id128;
  documentId?: Id128;
  schemaVersion?: number;
  payloadVersion?: number;
  payload?: OperationPayload;
}

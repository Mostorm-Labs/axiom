import type Long from 'long';
// Generated from the Axiom descriptor; bytes are Uint8Array and 64-bit integers are Long.
export interface Id128 {
  value?: Uint8Array;
}
export interface OrderKey {
  value?: Uint8Array;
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
  retainedColor?: ColorValue;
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
  retainedColor?: ColorValue;
  retainedWidth?: number;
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
export interface SetShapeKindOp {
  objectId?: Id128;
  expectedKind?: number;
  replacementKind?: number;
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
  setShapeKind?: SetShapeKindOp;
}
export interface Operation {
  operationId?: Id128;
  documentId?: Id128;
  schemaVersion?: number;
  payloadVersion?: number;
  payload?: OperationPayload;
}

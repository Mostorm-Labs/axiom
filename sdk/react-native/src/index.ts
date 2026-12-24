export type {FontAssetLoader} from '../../api/internal/managed-fonts.mjs';
import type {HostComponent} from 'react-native';
import NativeCanvasView, {type NativeProps} from './specs/AxiomCanvasViewNativeComponent';

export {createNativeController} from './controller';
export type {
  LegacyImportProgress, LegacyImportReport, LegacyImportSession,
  AndroidInkPreview, AndroidInkPreviewSettings, AndroidInkPreviewState, NativeController, NativeControllerOptions,
  NativeInkPreview, NativeInkPreviewEvent, NativeInkPreviewSettings, NativeInkPreviewState,
  WindowsInkPreview, WindowsInkPreviewSettings, WindowsInkPreviewState,
} from './controller';
export type AxiomCanvasViewProps = Omit<NativeProps, 'mouseCursorPixels' | 'windowsChromeRegions' |
  'windowsCanvasOnly' | 'onWindowsRestoreChrome' | 'windowsPenOverlay' | 'windowsLiveCursor' | 'windowsPromptOutline' | 'onWindowsDisplayScaleChange'>;
export const AxiomCanvasView = NativeCanvasView as HostComponent<AxiomCanvasViewProps>;
export * from '../../api/axiom.mjs';
// Keep the existing Demo exports compatible. Further Demo controls use the ./demo entry.
export {
  DEMO_BOARD_ACTIONS, DEMO_BRUSHES, DEMO_DRAWING_TOOLS, DEMO_ERASER_MODES,
  DEMO_PAPER_BACKGROUNDS, DEMO_PRESSURE_SOURCES, DEMO_SELECTION_MODES, DEMO_SHAPES,
  createDemoCreationAppearance, describeDemoImage, positionDemoShapeToolbar,
  resolveDemoBrushChoices, resolveDemoSelectionToolbar,
} from '../../../demos/shared/demo-controls.mjs';
export type {DemoBoardAction, DemoBrush, DemoChoice, DemoPressureSource, DemoTool} from '../../../demos/shared/demo-controls.mjs';

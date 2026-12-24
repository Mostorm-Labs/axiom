import type {HostComponent, ViewProps} from 'react-native';
import type {DirectEventHandler, Float, Int32} from 'react-native/Libraries/Types/CodegenTypes';
import codegenNativeComponent from 'react-native/Libraries/Utilities/codegenNativeComponent';
export interface NativeProps extends ViewProps {
  sessionToken: string;
  // Private presentation data: hotspot x,y followed by 32x32 unassociated ARGB pixels.
  mouseCursorPixels?: ReadonlyArray<Int32>;
  // Private HWND exclusions in canvas DIPs followed by two opaque host values.
  windowsChromeRegions?: ReadonlyArray<Float>;
  // Private artwork for the Windows Demo host. The SDK does not render it into the board.
  windowsCanvasOnly?: boolean;
  onWindowsRestoreChrome?: DirectEventHandler<Readonly<{restore: boolean}>>;
  windowsPenOverlay?: string;
  windowsLiveCursor?: ReadonlyArray<Float>;
  windowsPromptOutline?: ReadonlyArray<Float>;
  onWindowsDisplayScaleChange?: DirectEventHandler<Readonly<{scale: Float}>>;
  windowsSelectionMenuOpen?: boolean;
  onWindowsSelectionMenuDismiss?: DirectEventHandler<Readonly<{restoreFocus: boolean}>>;
}
export default codegenNativeComponent<NativeProps>('AxiomCanvasView') as HostComponent<NativeProps>;

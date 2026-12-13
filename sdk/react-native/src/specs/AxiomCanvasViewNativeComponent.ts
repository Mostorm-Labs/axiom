import type {HostComponent, ViewProps} from 'react-native';
import type {DirectEventHandler, Float} from 'react-native/Libraries/Types/CodegenTypes';
import codegenNativeComponent from 'react-native/Libraries/Utilities/codegenNativeComponent';
export interface NativeProps extends ViewProps {
  sessionToken: string;
  // Private HWND exclusions in canvas DIPs followed by two opaque host values.
  windowsChromeRegions?: ReadonlyArray<Float>;
  onWindowsDisplayScaleChange?: DirectEventHandler<Readonly<{scale: Float}>>;
  windowsSelectionMenuOpen?: boolean;
  onWindowsSelectionMenuDismiss?: DirectEventHandler<Readonly<{restoreFocus: boolean}>>;
}
export default codegenNativeComponent<NativeProps>('AxiomCanvasView') as HostComponent<NativeProps>;

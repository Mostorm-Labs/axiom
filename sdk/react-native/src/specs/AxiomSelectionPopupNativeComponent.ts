import type * as React from 'react';
import type {HostComponent, ViewProps} from 'react-native';
import type {DirectEventHandler, Float, Int32} from 'react-native/Libraries/Types/CodegenTypes';
import codegenNativeCommands from 'react-native/Libraries/Utilities/codegenNativeCommands';
import codegenNativeComponent from 'react-native/Libraries/Utilities/codegenNativeComponent';

export interface NativeProps extends ViewProps {
  anchorX: Float;
  anchorY: Float;
  anchorBottom?: boolean;
  maxContentWidth: Float;
  maxContentHeight: Float;
  cornerRadius?: Float;
  shown?: boolean;
  dismissOnEscape?: boolean;
  windowTitle: string;
  onPopupLayout?: DirectEventHandler<Readonly<{width: Float; height: Float}>>;
  onPopupEscape?: DirectEventHandler<Readonly<{}>>;
}

export type SelectionPopupHandle = React.ElementRef<HostComponent<NativeProps>>;

interface NativeCommands {
  focusTrigger: (view: React.ElementRef<HostComponent<NativeProps>>, tag: Int32) => void;
}

export const Commands: NativeCommands = codegenNativeCommands<NativeCommands>({
  supportedCommands: ['focusTrigger'],
});

export default codegenNativeComponent<NativeProps>('AxiomSelectionPopup') as HostComponent<NativeProps>;

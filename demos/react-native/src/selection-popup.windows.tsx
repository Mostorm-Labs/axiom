import {TurboModuleRegistry, type TurboModule} from 'react-native';
import {Commands, type SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

interface DemoWindowHost extends TurboModule {
  getConstants(): {selectionPortal?: boolean};
}

const host = TurboModuleRegistry.get<DemoWindowHost>('AxiomDemoWindowHost');
export const hasNativeChrome = host != null;
// Creating a second island for an object selection can terminate inside
// RNW 0.84 before the host can handle the failure. Use the existing inline
// toolbar and its measured HWND regions unless the host explicitly opts in.
export const hasNativePopup = host?.getConstants?.()?.selectionPortal === true;

export {default as SelectionPopup, type SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

export function focusSelectionTrigger(popup: SelectionPopupHandle, tag: number) {
  Commands.focusTrigger(popup, tag);
}

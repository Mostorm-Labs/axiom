import {TurboModuleRegistry, type TurboModule} from 'react-native';
import {Commands, type SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

// The stock adapter can render the same controls through window cutouts.
export const hasNativePopup = TurboModuleRegistry.get<TurboModule>('AxiomDemoWindowHost') != null;

export {default as SelectionPopup, type SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

export function focusSelectionTrigger(popup: SelectionPopupHandle, tag: number) {
  Commands.focusTrigger(popup, tag);
}

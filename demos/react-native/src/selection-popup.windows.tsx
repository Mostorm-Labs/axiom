import {Commands, type SelectionPopupHandle} from '../../../sdk/react-native/src/specs/AxiomSelectionPopupNativeComponent';

export {default as SelectionPopup, type SelectionPopupHandle} from '../../../sdk/react-native/src/specs/AxiomSelectionPopupNativeComponent';

export function focusSelectionTrigger(popup: SelectionPopupHandle, tag: number) {
  Commands.focusTrigger(popup, tag);
}

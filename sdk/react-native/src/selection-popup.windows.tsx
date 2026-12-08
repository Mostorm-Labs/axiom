import {Commands, type SelectionPopupHandle} from './specs/AxiomSelectionPopupNativeComponent';

export {default as SelectionPopup, type SelectionPopupHandle} from './specs/AxiomSelectionPopupNativeComponent';

export function focusSelectionTrigger(popup: SelectionPopupHandle, tag: number) {
  Commands.focusTrigger(popup, tag);
}

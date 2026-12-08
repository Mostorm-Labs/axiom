import type {RefAttributes} from 'react';
import type {NativeProps, SelectionPopupHandle} from './specs/AxiomSelectionPopupNativeComponent';

export type {SelectionPopupHandle} from './specs/AxiomSelectionPopupNativeComponent';

export function SelectionPopup(_props: NativeProps & RefAttributes<SelectionPopupHandle>) {
  return null;
}

export function focusSelectionTrigger(_popup: SelectionPopupHandle, _tag: number) {}

import type {RefAttributes} from 'react';
import type {NativeProps, SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

export type {SelectionPopupHandle} from './AxiomSelectionPopupNativeComponent';

export const hasNativePopup = false;
export const hasNativeChrome = false;

export function SelectionPopup(_props: NativeProps & RefAttributes<SelectionPopupHandle>) {
  return null;
}

export function focusSelectionTrigger(_popup: SelectionPopupHandle, _tag: number) {}

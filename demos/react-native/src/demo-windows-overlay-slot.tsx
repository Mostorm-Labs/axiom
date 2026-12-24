import React, {type ReactNode} from 'react';
import {View} from 'react-native';
import {ChromePanel} from './demo-windows-chrome';
import {windowsEditorOverlayLayout} from './demo-windows-layout.mjs';

// Internal integration seam: the input owner supplies children here. Empty
// slots mount nothing; ChromePanel registers the eventual native HWND cutout.
export function WindowsEditorOverlaySlot({children, viewportWidth, viewportHeight, topInset, bottomInset, surface, border, suppressed}: {
  children?: ReactNode; viewportWidth:number; viewportHeight:number; topInset:number; bottomInset:number;
  surface:string; border:string; suppressed:boolean;
}) {
  const layout = windowsEditorOverlayLayout(viewportWidth,viewportHeight,topInset,bottomInset,suppressed);
  if (children == null || !layout) return null;
  return <View pointerEvents="box-none" style={{position:'absolute',zIndex:7,left:layout.side,right:layout.side,
    bottom:layout.bottom,alignItems:'center'}}>
    <ChromePanel radius={16} testID="demo-editor-overlay-slot" style={{width:layout.maxWidth,maxHeight:layout.maxHeight,
      overflow:'hidden',backgroundColor:surface,borderColor:border,borderWidth:1}}>{children}</ChromePanel>
  </View>;
}

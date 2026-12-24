import React, {useState, type ReactNode} from 'react';
import {View} from 'react-native';
import {ChromePanel} from './demo-windows-chrome';
import {windowsEditorOverlayLayout} from './demo-windows-layout.mjs';

// Internal integration seam: the input owner supplies children here. Empty
// slots mount nothing; ChromePanel registers the eventual native HWND cutout.
export function WindowsEditorOverlaySlot({children,viewportWidth,viewportHeight,topInset,bottomInset,leftInset=0,rightInset=0,
  railBottom,railHeight,railLeftInset,railRightInset,bottomDock,surface,border,suppressed,outline}: {
  children?:ReactNode;viewportWidth:number;viewportHeight:number;topInset:number;bottomInset:number;
  railBottom:number;railHeight:number;railLeftInset:number;railRightInset:number;bottomDock:boolean;
  leftInset?:number;rightInset?:number;surface:string;border:string;suppressed:boolean;outline?:number;
}) {
  const [inputHeight,setInputHeight]=useState(64);
  const layout = windowsEditorOverlayLayout(viewportWidth,viewportHeight,topInset,bottomInset,suppressed,leftInset,rightInset,
    {bottom:railBottom,height:railHeight,inputHeight,leftInset:railLeftInset,rightInset:railRightInset,bottomDock});
  if (children == null || !layout) return null;
  return <View pointerEvents="box-none" style={{position:'absolute',zIndex:7,left:layout.left,right:layout.right,
    bottom:layout.bottom,alignItems:'center'}}>
    <ChromePanel radius={16} fullRadius outline={outline} testID="demo-editor-overlay-slot" onLayout={({nativeEvent:{layout:measured}})=>{
      if(measured.height>0)setInputHeight(value=>Math.abs(value-measured.height)<.5?value:measured.height);
    }} style={{width:layout.maxWidth,maxHeight:layout.maxHeight,
      overflow:'hidden',backgroundColor:surface,borderColor:border,borderWidth:1}}>{children}</ChromePanel>
  </View>;
}

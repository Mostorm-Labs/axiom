import React, {useState, type ReactNode} from 'react';
import {View} from 'react-native';
import {ChromePanel} from './demo-windows-chrome';
import {windowsEditorOverlayLayout} from './demo-windows-layout.mjs';

// Internal integration seam: the input owner supplies children here. Empty
// slots mount nothing; ChromePanel registers the eventual native HWND cutout.
export function WindowsEditorOverlaySlot({children,viewportWidth,viewportHeight,topInset,bottomInset,leftInset=0,rightInset=0,
  railBottom,railHeight,railLeftInset,railRightInset,bottomDock,surface,border,suppressed,outline,status,compact}: {
  children?:ReactNode;viewportWidth:number;viewportHeight:number;topInset:number;bottomInset:number;
  railBottom:number;railHeight:number;railLeftInset:number;railRightInset:number;bottomDock:boolean;
  leftInset?:number;rightInset?:number;surface:string;border:string;suppressed:boolean;outline?:number;
  compact?:boolean;status?:ReactNode;
}) {
  const [inputHeight,setInputHeight]=useState(compact ? 46 : 50);
  const layout = windowsEditorOverlayLayout(viewportWidth,viewportHeight,topInset,bottomInset,suppressed,leftInset,rightInset,
    {bottom:railBottom,height:railHeight,inputHeight,leftInset:railLeftInset,rightInset:railRightInset,bottomDock});
  if (children == null || !layout) return null;
  const inputWidth=Math.min(layout.maxWidth,compact ? 496 : 560);
  return <View pointerEvents="box-none" style={{position:'absolute',zIndex:7,left:layout.left,right:layout.right,
    bottom:layout.bottom,alignItems:'center'}}>
    {status && <ChromePanel pointerEvents="none" testID="demo-drawing-status" radius={10} fullRadius
      style={{position:'absolute',bottom:inputHeight+6,maxWidth:inputWidth,backgroundColor:surface,borderWidth:1,borderColor:border}}>
      {status}
    </ChromePanel>}
    <ChromePanel radius={compact ? 13 : 16} fullRadius outline={outline} testID="demo-editor-overlay-slot" onLayout={({nativeEvent:{layout:measured}})=>{
      if(measured.height>0)setInputHeight(value=>Math.abs(value-measured.height)<.5?value:measured.height);
    }} style={{width:inputWidth,maxHeight:layout.maxHeight,
      overflow:'hidden',backgroundColor:surface,borderColor:border,borderWidth:1}}>{children}</ChromePanel>
  </View>;
}

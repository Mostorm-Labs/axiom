import React, {useRef, useState} from 'react';
import {Platform, View, type GestureResponderEvent, type StyleProp, type ViewStyle} from 'react-native';

// Only this control captures a drag; the surrounding canvas keeps its input.
export function DockGrip({label, hint, style, color, testID, onTap, onBegin, onMove, onDrop, onCancel, onKey, actions, separator, gripRef, active, horizontalDots=false}: {
  label:string; hint:string; style:StyleProp<ViewStyle>; color:string; testID:string;
  onTap?:()=>void; onBegin?:(x:number,y:number)=>void; onMove?:(dx:number,dy:number)=>void;
  onDrop?:(x:number,y:number,dx:number,dy:number)=>void; onCancel?:()=>void;
  onKey?:(key:string)=>void; actions?:readonly {name:string;label:string}[]; separator?:'horizontal'|'vertical';gripRef?:React.Ref<View>;active?:boolean;horizontalDots?:boolean;
}) {
  const start=useRef<{x:number;y:number;moved:boolean}|null>(null);
  const [hover,setHover]=useState(false);
  const finish=(event:GestureResponderEvent)=>{
    const current=start.current;start.current=null;
    if(!current)return;
    const {pageX,pageY}=event.nativeEvent, dx=pageX-current.x, dy=pageY-current.y;
    if(current.moved || Math.hypot(dx,dy)>=6)onDrop?.(pageX,pageY,dx,dy);
    else onTap?.();
  };
  return <View ref={gripRef} testID={testID} accessible focusable accessibilityRole="button" accessibilityLabel={label} accessibilityHint={hint}
    accessibilityState={{selected:active}}
    accessibilityActions={[...(onTap ? [{name:'activate',label}] : []),...(actions ?? [])]}
    onAccessibilityAction={({nativeEvent:{actionName}})=>actionName==='activate'?onTap?.():onKey?.(actionName)}
    {...(Platform.OS==='web' ? {tabIndex:0} : {})}
    {...{onKeyDown:(event:{key?:string;nativeEvent?:{key?:string};preventDefault:()=>void})=>{
      const key=event.nativeEvent?.key ?? event.key;
      if(!key)return;
      if(key==='Enter'||key===' '){event.preventDefault();onTap?.();}
      else if(onKey && ['ArrowUp','ArrowDown','ArrowLeft','ArrowRight'].includes(key)){event.preventDefault();onKey(key);}
    }}}
    {...{onPointerEnter:()=>setHover(true),onPointerLeave:()=>setHover(false)}}
    onStartShouldSetResponder={()=>true} onResponderGrant={event=>{
      const {pageX,pageY}=event.nativeEvent;start.current={x:pageX,y:pageY,moved:false};onBegin?.(pageX,pageY);
    }} onResponderMove={event=>{
      const current=start.current;if(!current)return;
      const dx=event.nativeEvent.pageX-current.x,dy=event.nativeEvent.pageY-current.y;
      if(Math.hypot(dx,dy)>=6)current.moved=true;
      if(current.moved)onMove?.(dx,dy);
    }} onResponderRelease={finish} onResponderTerminate={()=>{start.current=null;onCancel?.();}}
    onResponderTerminationRequest={()=>false}
    style={[{alignItems:'center',justifyContent:'center',borderRadius:8},(hover || active) && {backgroundColor:color+'20'},style]}>
    {separator ? <View pointerEvents="none" style={{width:separator==='horizontal'?5:30,height:separator==='horizontal'?30:5,
      borderRadius:3,backgroundColor:color}} /> : <View testID={testID+'-dots'} pointerEvents="none" style={{width:horizontalDots?16:12,height:horizontalDots?12:16,flexDirection:'row',flexWrap:'wrap',gap:2}}>
      {Array.from({length:6},(_,i)=><View key={i} style={{width:4,height:4,borderRadius:2,backgroundColor:color}} />)}
    </View>}
  </View>;
}

import React, {useEffect, useRef, useState} from 'react';
import {Animated, Image, Platform, Pressable, StyleSheet, Text, View, type GestureResponderEvent} from 'react-native';
import type {DemoBrush} from '../../shared/demo-controls.mjs';
import {materials, penArt, penOrder} from './pen-art';

type Pen = DemoBrush['id'];
type Preferences = {get:(key:string)=>unknown; set:(values:Record<string,unknown>)=>void};
const preference = 'axiom.demo.rn-pen-order.v1';
function loadOrder(storage:Preferences): Pen[] {
  const saved = storage.get(preference);
  return Array.isArray(saved) && saved.length === penOrder.length && new Set(saved).size === saved.length &&
    saved.every(id => penOrder.includes(id)) ? saved : [...penOrder];
}

function Instrument({id, dark, color, active, held}: {
  id:Pen|'eraser';dark:boolean;color?:string;active:boolean;held?:boolean;
}) {
  const lift = useRef(new Animated.Value(active ? -14 : 0)).current;
  useEffect(()=>{
    const animation=Animated.timing(lift,{toValue:held ? -17 : active ? -14 : 0,duration:165,useNativeDriver:false});
    animation.start();
    return ()=>animation.stop();
  },[active,held,lift]);
  const tintColor=color ?? materials[id][dark?'darkInk':'lightInk'];
  return <Animated.View pointerEvents="none" style={[styles.art,{transform:[{translateY:lift}]}]}>
    {penArt[dark?'dark':'light'][id].map(({uri,ink},i)=>
      <Image key={i} fadeDuration={0} source={{uri}} style={[styles.layer,ink && {tintColor}]} />)}
  </Animated.View>;
}

type Gesture = {
  start:number; y:number; offset:number; index:number; target:number; dx:number;
  mode:'tap'|'pan'|'sort'; timer?:ReturnType<typeof setTimeout>; frame?:number;
};
type Props = {
  brushes:readonly DemoBrush[]; active?:Pen; erasing:boolean; dark:boolean; ready:boolean; width:number;
  size?:number; ink?:string; color:(id:Pen)=>string|undefined; storage:Preferences;
  select:(preset:DemoBrush)=>void; erase:()=>void; settings:()=>void; badge?:React.ReactNode;
};
const clamp=(x:number,max:number)=>Math.max(0,Math.min(x,max));

export function PenRack(props:Props) {
  const [order,setOrder]=useState(()=>loadOrder(props.storage));
  const pens=order.flatMap(id=>props.brushes.filter(p=>p.id===id));
  const cell=Math.min(42,Math.max(34,(props.width-150)/2));
  const slot=Math.min(42,Math.max(1,(props.width-cell*2-12)/4.5));
  const viewport=slot*4.5, limit=Math.max(0,slot*pens.length-viewport);
  const drag=useRef<Gesture|null>(null);
  const scroll=useRef(new Animated.Value(0)).current;
  const offsets=useRef(penOrder.map(()=>new Animated.Value(0))).current;
  const [held,setHeld]=useState<Pen>();
  const left=useRef(0);
  const rail=useRef<View>(null);
  const [edge,setEdge]=useState(0);
  const position=(value:number)=>{
    left.current=clamp(value,limit);
    scroll.setValue(-left.current);
  };
  const settle=(value:number)=>{
    const snap=value>=limit-slot/4 ? limit : Math.round(value/slot)*slot;
    position(snap);
    setEdge(left.current);
  };
  const reveal=(i:number)=>{
    if(i<0)return;
    if(i*slot<left.current-.5)settle(i*slot);
    else if((i+1)*slot>left.current+viewport+.5)settle((i-3)*slot);
  };
  useEffect(()=>{
    settle(left.current);
    reveal(pens.findIndex(p=>p.id===props.active));
  },[slot,limit,props.active]);
  function stop() {
    const d=drag.current;
    if(!d)return;
    clearTimeout(d.timer);
    if(d.frame!==undefined)cancelAnimationFrame(d.frame);
    offsets.forEach(v=>v.setValue(0));
    drag.current=null;
  }
  useEffect(()=>()=>stop(),[]);
  function cancel() {
    if(drag.current)settle(drag.current.offset);
    stop(); setHeld(undefined);
  }
  useEffect(()=>{
    if(Platform.OS!=='web')return;
    const host=rail.current as unknown as HTMLElement;
    let timer:ReturnType<typeof setTimeout>;
    host.style.touchAction='none';
    const wheel=(e:WheelEvent)=>{
      e.preventDefault();e.stopPropagation();
      if(drag.current)return;
      position(left.current+(Math.abs(e.deltaX)>Math.abs(e.deltaY)?e.deltaX:e.deltaY));
      clearTimeout(timer);
      timer=setTimeout(()=>settle(left.current),120);
    };
    const escape=(e:KeyboardEvent)=>{if(e.key==='Escape' && drag.current){e.preventDefault();cancel()}};
    host.addEventListener('wheel',wheel,{passive:false});
    window.addEventListener('keydown',escape);
    window.addEventListener('blur',cancel);
    return ()=>{
      clearTimeout(timer);
      host.removeEventListener('wheel',wheel);
      window.removeEventListener('keydown',escape);
      window.removeEventListener('blur',cancel);
    };
  },[slot,limit]);
  function move(from:number,to:number) {
    if(from===to || !pens[to])return;
    const next=order.slice(), index=order.indexOf(pens[to].id);
    next.splice(index,0,...next.splice(order.indexOf(pens[from].id),1));
    props.storage.set({[preference]:next});
    setOrder(next); reveal(to);
  }
  function arrange(d:Gesture) {
    const center=(d.index+.5)*slot-d.offset+d.dx;
    if(Math.abs(d.dx)>3 && (center<slot/2 || center>viewport-slot/2))
      position(left.current+(center<slot/2?-4:4));
    const x=clamp(d.index*slot+d.dx+left.current-d.offset,slot*(pens.length-1));
    d.target=Math.round(x/slot);
    offsets.forEach((offset,i)=>offset.setValue(i===d.index?x-i*slot:
      i>d.index && i<=d.target ? -slot : i<d.index && i>=d.target ? slot : 0));
    d.frame=requestAnimationFrame(()=>arrange(d));
  }
  function start(event:GestureResponderEvent,index:number) {
    const {pageX,pageY}=event.nativeEvent;
    stop();
    const d:Gesture={start:pageX,y:pageY,offset:left.current,index,target:index,dx:0,mode:'tap'};
    drag.current=d;
    d.timer=setTimeout(()=>{
      d.mode='sort';setHeld(pens[index].id);
      arrange(d);
    },360);
  }
  function update(event:GestureResponderEvent) {
    const d=drag.current;
    if(!d)return;
    d.dx=event.nativeEvent.pageX-d.start;
    if(d.mode==='tap' && Math.hypot(d.dx,event.nativeEvent.pageY-d.y)>=6){
      clearTimeout(d.timer);d.mode='pan';
    }
    if(d.mode==='pan')position(d.offset-d.dx);
  }
  function finish() {
    const d=drag.current;
    if(!d)return;
    stop();setHeld(undefined);
    settle(left.current);
    if(d.mode==='sort') move(d.index,d.target);
    if(d.mode==='tap'){reveal(d.index);props.select(pens[d.index])}
  }
  const tone=props.dark?'#C0C6D4':'#4E5669', edgeColor=props.dark?'#ffffff24':'#17274424';
  return <View style={styles.rack} testID="demo-brush-tools">
    <View ref={rail} style={[styles.clip,{width:viewport}]}>
      <Animated.View style={[styles.row,{width:slot*pens.length,transform:[{translateX:scroll}]}]}>
        {pens.map((p,i)=>{
          const meta=materials[p.id];
          const selected=p.id===props.active;
          const partial=i*slot<edge-.5 || (i+1)*slot>edge+viewport+.5;
          return <Animated.View key={p.id} testID={'rack-'+p.id} accessible accessibilityRole="button"
            accessibilityLabel={'label' in meta ? meta.label : meta.name} accessibilityHint="长按拖动排序"
            accessibilityState={{selected,disabled:!props.ready}}
            {...(Platform.OS==='web' ? {'aria-pressed':selected,tabIndex:props.ready?0:-1,
              onKeyDown:(event:KeyboardEvent)=>{
                if(!props.ready)return;
                if(event.altKey && ['ArrowLeft','ArrowRight'].includes(event.key)){
                  event.preventDefault();move(i,i+(event.key==='ArrowRight'?1:-1));
                } else if(event.key==='Enter'||event.key===' '){event.preventDefault();reveal(i);props.select(p)}
              }} : {})}
            accessibilityActions={[{name:'activate'},{name:'decrement',label:'向左移'},{name:'increment',label:'向右移'}]}
            onAccessibilityAction={({nativeEvent:{actionName}})=>{
              if(!props.ready)return;
              if(actionName==='activate')props.select(p);
              else move(i,i+(actionName==='increment'?1:-1));
            }}
            onStartShouldSetResponder={()=>props.ready}
            onResponderGrant={e=>start(e,i)} onResponderMove={update}
            onResponderRelease={finish} onResponderTerminate={cancel}
            onResponderTerminationRequest={()=>false}
            style={[styles.cell,{width:slot,zIndex:held===p.id?1:0,opacity:partial&&!held ? .65 : 1,
              transform:[{translateX:offsets[i]}]}]}>
            <Instrument id={p.id} dark={props.dark} color={props.color(p.id)} active={selected} held={held===p.id}/>
            {selected && props.badge}
          </Animated.View>;
        })}
      </Animated.View>
    </View>
    <View style={[styles.rule,{backgroundColor:edgeColor}]} />
    <Pressable accessibilityRole="button" accessibilityLabel="橡皮擦" disabled={!props.ready}
      accessibilityState={{selected:props.erasing}} onPress={props.erase} style={[styles.cell,styles.clip,{width:cell}]}>
      <Instrument id="eraser" dark={props.dark} active={props.erasing}/>
    </Pressable>
    <Pressable accessibilityRole="button" accessibilityLabel={props.erasing?'橡皮擦设置':'画笔颜色'}
      disabled={!props.ready} onPress={props.settings} style={[styles.settings,{width:cell}]}>
      {props.erasing?<View style={[styles.cross,{borderColor:tone}]}>
        {['45deg','-45deg'].map(rotate=><View key={rotate} style={[styles.line,{backgroundColor:tone,transform:[{rotate}]}]}/>)}
      </View>:<>
        <View style={[styles.swatch,{borderColor:edgeColor}]}><View style={[styles.dot,{backgroundColor:props.ink??tone}]}/></View>
        <Text style={[styles.width,{borderColor:edgeColor,color:tone,backgroundColor:props.dark?'#1e212a':'white'}]}>
          {props.size===undefined?'':Number(props.size.toPrecision(3))}
        </Text>
      </>}
    </Pressable>
  </View>;
}
const styles=StyleSheet.create({
  rack:{height:68,flexDirection:'row',alignItems:'center'},
  clip:{height:67,overflow:'hidden'},
  row:{height:68,flexDirection:'row'},
  cell:{height:68,alignItems:'center',justifyContent:'flex-start'},
  art:{position:'absolute',top:13,width:48,height:96},
  layer:{position:'absolute',width:48,height:96},
  rule:{height:21,width:1,marginHorizontal:4},
  settings:{marginLeft:3,height:42,justifyContent:'center',alignItems:'center'},
  swatch:{width:29,height:29,borderRadius:15,borderWidth:1,alignItems:'center',justifyContent:'center'},
  dot:{width:23,height:23,borderRadius:12},
  width:{position:'absolute',bottom:1,right:0,borderWidth:1,borderRadius:6,fontSize:10,fontWeight:'600',
    paddingHorizontal:2,textAlign:'center',minWidth:16,lineHeight:14},
  cross:{width:25,height:25,borderRadius:13,borderWidth:1.8,alignItems:'center',justifyContent:'center'},
  line:{position:'absolute',width:12,height:1.8,borderRadius:1},
});

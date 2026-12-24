import React, {useCallback, useContext, useEffect, useLayoutEffect, useRef, useState} from 'react';
import {Animated, Image, Platform, StyleSheet, View, type GestureResponderEvent} from 'react-native';
import type {DemoBrush} from '../../shared/demo-controls.mjs';
import {materials, penArt, penOrder} from './pen-art';
import type {WindowsDockEdge} from './demo-windows-layout.mjs';
import {windowsPenDefaults, windowsPenMatrix, windowsPenOverlayFrame, windowsPenSvg, windowsPenUri} from './windows-pen-art.mjs';
import {WindowsChromeLayout} from './demo-windows-chrome';

type Pen = DemoBrush['id'];
type InstrumentId = Pen | 'eraser';
type RackItem = DemoBrush | {id:'eraser'};
type Preferences = {get:(key:string)=>unknown; set:(values:Record<string,unknown>)=>void};
const preference = 'axiom.demo.rn-pen-order.v1';
function loadOrder(storage:Preferences): InstrumentId[] {
  const value = storage.get(preference);
  const saved = Array.isArray(value) ? value.slice() : [];
  if (saved.length===penOrder.length-1 && !saved.includes('eraser')) saved.splice(penOrder.indexOf('eraser'),0,'eraser');
  return saved.length === penOrder.length && new Set(saved).size === saved.length &&
    saved.every(id => penOrder.includes(id)) ? saved : [...penOrder];
}

function Instrument({id, dark, color, active, held, edge='bottom'}: {
  id:InstrumentId;dark:boolean;color?:string;active:boolean;held?:boolean;edge?:WindowsDockEdge;
}) {
  const lift = useRef(new Animated.Value(active ? -14 : 0)).current;
  useEffect(()=>{
    const animation=Animated.timing(lift,{toValue:held ? -17 : active ? -14 : 0,duration:165,useNativeDriver:false});
    animation.start();
    return ()=>animation.stop();
  },[active,held,lift]);
  const tintColor=color ?? materials[id][dark?'darkInk':'lightInk'];
  const vertical=edge==='left'||edge==='right';
  const reverse=Animated.multiply<number>(lift,-1);
  return <Animated.View pointerEvents="none" style={[styles.art,
    edge==='top' && {top:-41},vertical && {top:-26,left:edge==='left'?-20:40},
    edge==='bottom' && {transform:[{translateY:lift}]},edge==='top' && {transform:[{translateY:reverse},{rotate:'180deg'}]},
    edge==='left' && {transform:[{translateX:reverse},{rotate:'90deg'}]},edge==='right' && {transform:[{translateX:lift},{rotate:'-90deg'}]}]}>
    {penArt[dark?'dark':'light'][id].map(({uri,ink},i)=>
      <Image key={i} fadeDuration={0} source={{uri}} style={[styles.layer,ink && {tintColor}]} />)}
  </Animated.View>;
}

// The Windows tray uses the ED-001 source artwork and a 56×108 clipped cell.
// Its 42 point overhang faces the canvas on every dock edge.
function WindowsInstrument({id,dark,color,active,held,edge,onRaise,scale}: {
  id:InstrumentId;dark:boolean;color?:string;active:boolean;held?:boolean;edge:WindowsDockEdge;
  scale:number;
  onRaise?: (id: InstrumentId, value: number) => void;
}) {
  const initialRaise=useRef(active ? 35 : 0).current;
  const raise=useRef(new Animated.Value(initialRaise)).current;
  useLayoutEffect(() => {
    if (!onRaise) return;
    onRaise(id, initialRaise);
    const subscription = raise.addListener(({value}) => onRaise(id, value));
    return () => raise.removeListener(subscription);
  }, [id, initialRaise, onRaise, raise]);
  useEffect(()=>{
    const animation=Animated.timing(raise,{toValue:held ? 38 : active ? 35 : 0,duration:165,useNativeDriver:false});
    animation.start();return ()=>animation.stop();
  },[active,held,raise]);
  const ink=color ?? windowsPenDefaults[id] ?? materials[id][dark?'darkInk':'lightInk'];
  const uri=windowsPenUri(id,ink,dark,active,Platform.OS==='windows');
  const vertical=edge==='left'||edge==='right';
  // RNW applies transforms about the visual's top-left, while RN Web rotates
  // around its centre. Translate the native matrices to the same cell bounds.
  const original=windowsPenMatrix(edge) ?? [1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1];
  const nativeMatrix=original.map((value,i)=>i===10 || i===15 ? value : value * scale);
  const orientation=Platform.OS==='windows' && nativeMatrix ? {left:0,top:0,transform:[{matrix:nativeMatrix}]}
    : vertical ? {left:26,top:-26,transform:[{rotate:edge==='left'?'90deg':'-90deg'}]}
      : edge==='top' ? {left:0,top:0,transform:[{rotate:'180deg'}]} : {left:0,top:0};
  return <View pointerEvents="none" style={[{position:'absolute',width:56,height:108},orientation]}>
    <Animated.View style={{position:'absolute',left:1,top:Animated.subtract(36,raise),width:54,height:118}}>
      <Image key={uri} source={{uri}} accessible={false} fadeDuration={0} resizeMode="stretch" style={{width:54,height:118}} />
    </Animated.View>
  </View>;
}

type Gesture = {
  start:number; y:number; offset:number; index:number; target:number; dx:number;
  mode:'tap'|'pan'|'sort'; timer?:ReturnType<typeof setTimeout>; frame?:number;
};
type Props = {
  brushes:readonly DemoBrush[]; active?:Pen; erasing:boolean; dark:boolean; ready:boolean; width:number;
  color:(id:Pen)=>string|undefined; storage:Preferences;
  select:(preset:DemoBrush)=>void; erase:()=>void; badge?:React.ReactNode;
  fixedSlotWidth?:boolean;
  penSlot?:number;
  desktopHover?:boolean;
  edge?:WindowsDockEdge;
};
const clamp=(x:number,max:number)=>Math.max(0,Math.min(x,max));

export function PenRack(props:Props) {
  const [order,setOrder]=useState(()=>loadOrder(props.storage));
  const pens=order.flatMap<RackItem>(id=>id==='eraser'?[{id}]:props.brushes.filter(p=>p.id===id));
  const active = props.erasing?'eraser':props.active;
  const vertical=props.edge==='left'||props.edge==='right';
  const select=(p:RackItem)=>p.id==='eraser'?props.erase():props.select(p);
  const slot=props.fixedSlotWidth ? props.penSlot ?? 56 : Math.min(42,Math.max(1,props.width/4.5));
  const scale=props.fixedSlotWidth ? slot/56 : 1;
  const thickness=Math.round(68*scale);
  const depth=props.fixedSlotWidth ? Math.round(108*scale) : 68;
  const viewport=props.fixedSlotWidth ? Math.max(1,props.width) : slot*4.5;
  const limit=Math.max(0,slot*pens.length-viewport);
  const drag=useRef<Gesture|null>(null);
  const scroll=useRef(new Animated.Value(0)).current;
  const offsets=useRef(penOrder.map(()=>new Animated.Value(0))).current;
  const [held,setHeld]=useState<InstrumentId>();
  const [hovered,setHovered]=useState<InstrumentId>();
  const [focused,setFocused]=useState<InstrumentId>();
  const left=useRef(0);
  const rail=useRef<View>(null);
  const [edge,setEdge]=useState(0);
  const chrome=useContext(WindowsChromeLayout);
  const overlay=Platform.OS==='windows' && props.fixedSlotWidth ? chrome : null;
  const paint=useRef(overlay?.refreshPens);
  const raises=useRef<Partial<Record<InstrumentId,number>>>({});
  const translations=useRef(penOrder.map(()=>0));
  const onRaise=useCallback((id:InstrumentId,value:number)=>{
    raises.current[id]=value;
    paint.current?.();
  },[]);
  const artEdge=props.edge ?? 'bottom';
  const renderOverlay=useRef<(bounds:[number,number,number,number])=>string | undefined>(()=>undefined);
  useLayoutEffect(()=>{
    paint.current=overlay?.refreshPens;
    if (!overlay) return;
    const artwork=pens.map(({id})=>{
      const ink=(id==='eraser' ? undefined : props.color(id)) ?? windowsPenDefaults[id] ?? materials[id][props.dark?'darkInk':'lightInk'];
      return windowsPenSvg(id,ink,props.dark,id===active);
    });
    renderOverlay.current=bounds=>{
      const items=pens.map(({id},i)=>({offset:i*slot-left.current+translations.current[i],
        raise:raises.current[id] ?? (id===active ? 35 : 0),svg:artwork[i]}));
      const heldIndex=held ? pens.findIndex(({id})=>id===held) : -1;
      if (heldIndex>=0) items.push(...items.splice(heldIndex,1));
      return windowsPenOverlayFrame(artEdge,bounds,items,slot);
    };
    overlay.refreshPens();
  });
  useLayoutEffect(()=>{
    if (overlay && rail.current) return overlay.addPenRail(rail.current,bounds=>renderOverlay.current(bounds));
  },[overlay,artEdge]);
  const position=(value:number)=>{
    left.current=clamp(value,limit);
    scroll.setValue(-left.current);
    paint.current?.();
  };
  const settle=(value:number)=>{
    const snap=value>=limit-slot/4 ? limit : Math.round(value/slot)*slot;
    position(snap);
    setEdge(left.current);
  };
  const reveal=(i:number)=>{
    if(i<0)return;
    if(i*slot<left.current-.5)settle(i*slot);
    else if((i+1)*slot>left.current+viewport+.5)settle((i+1-Math.max(1,Math.floor(viewport/slot)))*slot);
  };
  useEffect(()=>{
    if(drag.current)cancel();
    settle(left.current);
    reveal(pens.findIndex(p=>p.id===active));
  },[slot,limit,active,vertical]);
  function stop() {
    const d=drag.current;
    if(!d)return;
    clearTimeout(d.timer);
    if(d.frame!==undefined)cancelAnimationFrame(d.frame);
    offsets.forEach(v=>v.setValue(0));
    translations.current.fill(0);
    paint.current?.();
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
  },[slot,limit,vertical]);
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
    offsets.forEach((offset,i)=>{
      const shift=i===d.index?x-i*slot:i>d.index && i<=d.target ? -slot : i<d.index && i>=d.target ? slot : 0;
      translations.current[i]=shift;
      offset.setValue(shift);
    });
    paint.current?.();
    d.frame=requestAnimationFrame(()=>arrange(d));
  }
  function start(event:GestureResponderEvent,index:number) {
    const {pageX,pageY}=event.nativeEvent;
    stop();
    const d:Gesture={start:vertical?pageY:pageX,y:vertical?pageX:pageY,offset:left.current,index,target:index,dx:0,mode:'tap'};
    drag.current=d;
    d.timer=setTimeout(()=>{
      d.mode='sort';setHeld(pens[index].id);
      arrange(d);
    },360);
  }
  function update(event:GestureResponderEvent) {
    const d=drag.current;
    if(!d)return;
    const {pageX,pageY}=event.nativeEvent;
    d.dx=(vertical?pageY:pageX)-d.start;
    if(d.mode==='tap' && Math.hypot(d.dx,(vertical?pageX:pageY)-d.y)>=6){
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
    if(d.mode==='tap'){reveal(d.index);select(pens[d.index])}
  }
  const clipPlacement=props.fixedSlotWidth ? (vertical
    ? {position:'absolute' as const,width:depth,height:viewport,left:artEdge==='right'?thickness-depth:0}
    : {position:'absolute' as const,width:viewport,height:depth,top:artEdge==='bottom'?thickness-depth:0}) : undefined;
  return <View style={[styles.rack,vertical ? {width:thickness,height:viewport,flexDirection:'column'} : {width:viewport,height:thickness}]} testID="demo-brush-tools">
    <View ref={rail} collapsable={overlay ? false : undefined} onLayout={overlay?.refresh}
      style={[styles.clip,vertical ? {width:67,height:viewport} : {width:viewport},clipPlacement]}>
      <Animated.View style={[styles.row,vertical ? {width:depth,height:slot*pens.length,flexDirection:'column',transform:[{translateY:scroll}]}
        : {width:slot*pens.length,height:depth,transform:[{translateX:scroll}]}]}>
        {pens.map((p,i)=>{
          const meta=materials[p.id];
          const selected=p.id===active;
          const partial=i*slot<edge-.5 || (i+1)*slot>edge+viewport+.5;
          return <Animated.View key={p.id} testID={'rack-'+p.id} accessible accessibilityRole="button"
            accessibilityLabel={'label' in meta ? meta.label : meta.name} accessibilityHint="长按拖动排序"
            accessibilityState={{selected,disabled:!props.ready}}
            {...(Platform.OS==='web' ? {'aria-pressed':selected,tabIndex:props.ready?0:-1,
              onKeyDown:(event:KeyboardEvent)=>{
                if(!props.ready)return;
                if(event.altKey && (vertical ? ['ArrowUp','ArrowDown'] : ['ArrowLeft','ArrowRight']).includes(event.key)){
                  event.preventDefault();move(i,i+(['ArrowRight','ArrowDown'].includes(event.key)?1:-1));
                } else if(event.key==='Enter'||event.key===' '){event.preventDefault();reveal(i);select(p)}
              }} : {})}
            {...(Platform.OS==='windows' ? {onKeyDown:(event:{nativeEvent:{key:string;altKey?:boolean};preventDefault:()=>void})=>{
              if(!props.ready)return;
              const {key,altKey}=event.nativeEvent;
              if(altKey && (vertical ? key==='ArrowUp'||key==='ArrowDown' : key==='ArrowLeft'||key==='ArrowRight')){
                event.preventDefault();move(i,i+(key==='ArrowRight'||key==='ArrowDown'?1:-1));
              } else if(key==='Enter' || key===' '){event.preventDefault();reveal(i);select(p)}
            }} : {})}
            {...(props.desktopHover ? {onPointerEnter:()=>setHovered(p.id),onPointerLeave:()=>setHovered(undefined),
              onFocus:()=>setFocused(p.id),onBlur:()=>setFocused(undefined)} : {})}
            accessibilityActions={[{name:'activate'},{name:'decrement',label:vertical?'向上移':'向左移'},
              {name:'increment',label:vertical?'向下移':'向右移'}]}
            onAccessibilityAction={({nativeEvent:{actionName}})=>{
              if(!props.ready)return;
              if(actionName==='activate')select(p);
              else move(i,i+(actionName==='increment'?1:-1));
            }}
            onStartShouldSetResponder={()=>props.ready}
            onResponderGrant={e=>start(e,i)} onResponderMove={update}
            onResponderRelease={finish} onResponderTerminate={cancel}
            onResponderTerminationRequest={()=>false}
            style={[styles.cell,props.desktopHover && (hovered===p.id || focused===p.id) && !held && !selected &&
              {backgroundColor:props.dark?'#ffffff12':'#5e6ad214',borderRadius:10},
              {width:vertical?depth:slot,height:vertical?slot:depth,zIndex:held===p.id?1:0,opacity:partial&&!held ? .65 : 1,
              transform:[vertical?{translateY:offsets[i]}:{translateX:offsets[i]}]}]}>
            {props.fixedSlotWidth ? <WindowsInstrument id={p.id} dark={props.dark} color={p.id==='eraser'?undefined:props.color(p.id)} active={selected} held={held===p.id} edge={artEdge} scale={scale} onRaise={overlay ? onRaise : undefined}/>
              : <Instrument id={p.id} dark={props.dark} color={p.id==='eraser'?undefined:props.color(p.id)} active={selected} held={held===p.id} edge={props.edge}/>}
            {selected && p.id!=='eraser' && props.badge}
          </Animated.View>;
        })}
      </Animated.View>
    </View>
  </View>;
}
const styles=StyleSheet.create({
  rack:{height:68,flexDirection:'row',alignItems:'center'},
  clip:{height:67,overflow:'hidden'},
  row:{height:68,flexDirection:'row'},
  cell:{height:68,alignItems:'center',justifyContent:'flex-start'},
  art:{position:'absolute',top:13,width:48,height:96},
  layer:{position:'absolute',width:48,height:96},
});

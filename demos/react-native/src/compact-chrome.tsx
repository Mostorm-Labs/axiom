import React, {useEffect, useRef, useState, type ReactNode} from 'react';
import {BackHandler, Platform, Pressable, ScrollView, StyleSheet, Text, View} from 'react-native';
import {
  DEMO_ERASER_MODES, DEMO_GEOMETRY_TOOLS,
  type DemoBrush, type DemoChromeIcon, type DemoDrawingPreset,
} from '../../shared/demo-controls.mjs';
import {compactLayout} from './demo-windows-layout.mjs';

// canvas.pen / 03-editor / WK9TF. All values here are presentation choices.
// The parent owns the active panel so that a canvas press also dismisses it.
const titles = {
  settings:'画板设置', appearance:'外观', navigator:'画板页面', history:'视图与历史',
  board:'画板菜单', map:'地图', zoom:'缩放比例', tools:'更多工具', objects:'对象工具',
  shape:'创建图形', insert:'插入文件', more:'其他工具', select:'选择方式',
  pens:'画笔选择', colors:'共享墨色',
};
export type CompactMenu = keyof typeof titles;
export function compactMenu(menu?:string): CompactMenu | undefined {
  return menu && Object.hasOwn(titles,menu) ? menu as CompactMenu : undefined;
}
const parents: Partial<Record<CompactMenu, CompactMenu>> = {
  appearance:'settings', navigator:'settings', history:'settings', board:'settings',
  map:'history', zoom:'history', shape:'tools', insert:'tools', more:'tools', objects:'tools', select:'more',
};
type Brush = DemoBrush['id'];
const penNames = {round:'圆笔', marker:'马克笔'} as Partial<Record<Brush, string>>;
const widths: Record<Brush, number[]> = {
  round:[4,8,12,16,20], marker:[4,8,12,20,32], fountain:[1,2,4,6,10], pencil:[1,2,3,5,8],
  chalk:[2,4,8,14,22], crayon:[2,4,7,12,18], watercolor:[2,4,8,16,28], laser:[1,2,4,6,10],
};
const palettes = {
  clear:['#202b39','#ffffff','#d65345','#e38b30','#e4bf39','#408455','#168e91','#397ecc','#7754ad','#bf5888'],
  mist:['#4a494f','#ffffff','#ac7375','#bc8a68','#c8b068','#85977b','#639993','#718daa','#9181a0','#b47f98'],
};
const inks = ['墨黑','白','红','橙','黄','绿','青','蓝','紫','玫红'];
const light = {text:'#202632',dim:'#535c70',veil:'#f9fafff5',panel:'#f8f9fffa',edge:'#3845811f',
  accent:'#434fac',pick:'#e6eaff',field:'#f0f2f7',shadow:'#343e8018'};
const dark = {text:'#eef0f7',dim:'#b3bacb',veil:'#191b29f5',panel:'#191b26fa',edge:'#b1bcee26',
  accent:'#c0c7ff',pick:'#323858',field:'#252831',shadow:'#05081638'};

// Owned by the board so orientation changes don't reset the palette or shape.
export function useCompactPreferences() {
  const [pill,setPill] = useState(true);
  const [palette,setPalette] = useState<keyof typeof palettes>('clear');
  return {pill,setPill,palette,setPalette};
}

type Props = {
  preferences:ReturnType<typeof useCompactPreferences>;
  width:number; height:number; darkMode:boolean; title:string; menu?:CompactMenu; ready:boolean;
  show:(menu?:CompactMenu) => void; onHome?:() => void; rename:() => void; toggleTheme:() => void;
  drawing:DemoDrawingPreset; applyPreset:(preset:DemoDrawingPreset) => void;
  openConsole:() => void; consoleOpen:boolean;
  icon:(id:DemoChromeIcon, color:string, size?:number, tilted?:boolean, accent?:string) => ReactNode;
  tools:Record<'hand'|'select'|'sticky'|'text', {active:boolean; onPress:() => void}>;
  selected?:string; currentShape?:string; selectShape:(id:(typeof DEMO_GEOMETRY_TOOLS)[number]['id']) => void;
  brush?:DemoBrush; brushes:readonly DemoBrush[]; size?:number; color?:string; ink:boolean; erasing:boolean;
  eraser:'partialEraser'|'objectEraser'; startPen:() => void; pickPen:(pen:DemoBrush) => void;
  setWidth:(width:number) => void; setColor:(hex:string) => void; erase:(id:Props['eraser']) => void;
  badge?:'ready'|'fallback'; colorInput?:ReactNode; children?:ReactNode;
};

// Draw a small width sample with the current tool's profile, without a second drawing surface.
function WidthSample({pen,index,color}: {pen:Brush;index:number;color:string}) {
  const thickness = [1.3,2.1,3.1,4.5,6][index];
  const dry = pen === 'pencil' || pen === 'chalk';
  const wide = pen === 'marker' || pen === 'crayon';
  const path = Array.from({length:17}, (_,i) => {
    const x = i * 2;
    return [x, wide || dry ? 15 - x / 4 : 15 - x / 4 + Math.sin(x * .27) * 1.8];
  });
  return <View pointerEvents="none" style={{width:32,height:22}}>
    {path.slice(1).map(([x,y],i) => {
      const [x0,y0] = path[i];
      const h = pen === 'fountain' ? thickness * (.3 + 1.2 * Math.sin(i / 15 * Math.PI))
        : pen === 'laser' ? 1 + thickness * (i / 15) ** 3 : wide ? thickness + 2 : thickness;
      return <View key={i} style={{position:'absolute',left:x0-h/2,top:(y+y0-h)/2,width:2+h,height:h,
        backgroundColor:color,borderRadius:wide ? 0 : h/2,opacity:dry && i%3===0 ? .38 : pen==='watercolor' ? .45 : 1,
        transform:[{rotate:Math.atan2(y-y0,2)+'rad'}]}} />;
    })}
  </View>;
}

export function CompactChrome(props: Props) {
  const {width,height,darkMode,title,menu,show,ready,icon,brush,erasing,ink,tools} = props;
  const {pill,setPill,palette,setPalette} = props.preferences;
  const strip = useRef<ScrollView>(null);
  const [stripWidth,setStripWidth] = useState(0);
  const c = darkMode ? dark : light;
  const layout = compactLayout(width,height);
  const picking = menu === 'pens' || menu === 'colors';
  const settings = menu === 'settings' || menu === 'zoom' || menu === 'map' || menu && parents[menu] === 'settings';
  const parent = menu && parents[menu];
  const close = () => show();
  const activeIndex = erasing ? props.brushes.length : props.brushes.findIndex(p => p.id === brush?.id);
  const name = erasing ? '橡皮' : brush && (penNames[brush.id] ?? brush.label);
  useEffect(() => {
    if (picking && stripWidth > 0 && activeIndex >= 0) {
      strip.current?.scrollTo({x:Math.max(0,46*activeIndex + 22 - stripWidth/2),animated:false});
    }
  }, [picking,stripWidth,activeIndex]);
  useEffect(() => {
    if (Platform.OS !== 'android' || (!menu && !props.consoleOpen)) return;
    const subscription = BackHandler.addEventListener('hardwareBackPress', () => {show(parent);return true;});
    return () => subscription.remove();
  },[menu,props.consoleOpen,show,parent]);

  if (props.consoleOpen && layout.fullHeightConsole) return null;

  const shell = {backgroundColor:c.veil,borderColor:c.edge,borderRadius:pill ? 28 : 10,
    boxShadow:'0px 2px 6px '+c.shadow+', 0px 8px 24px '+c.shadow};
  const badge = props.badge && <View pointerEvents="none" testID={'ink-badge-'+props.badge}
    style={[s.badge,{backgroundColor:props.badge==='ready' ? '#359980' : '#c78a38'}]} />;
  const button = (label:string, action:()=>void, content:DemoChromeIcon | ((tint:string)=>ReactNode),
    options:{active?:boolean;disabled?:boolean;expanded?:boolean;kind?:'row'|'tile'|'choice'|'width'|'title'|'chip'|'pen';
      key?:string;hint?:string} = {}) => {
    const {active,expanded,disabled,kind} = options;
    const selected = active || expanded;
    const tint = selected ? c.accent : c.text;
    return <Pressable key={options.key ?? label} accessibilityRole="button" accessibilityLabel={label}
      accessibilityHint={options.hint} accessibilityState={{selected:active,expanded,disabled}}
      disabled={disabled} onPress={action} style={({pressed})=>[s.hit,kind && s[kind],
        {borderRadius:kind ? 7 : pill ? 24 : 6,opacity:disabled ? .4 : 1,
          backgroundColor:selected || pressed ? c.pick : kind==='choice' ? c.field : 'transparent'}]}>
      {typeof content==='string' ? icon(content,tint) : content(tint)}
      {(kind==='tile' || kind==='row') && <Text style={{color:tint,fontSize:kind==='tile' ? 12 : 14}}>{label}</Text>}
    </Pressable>;
  };
  const row = (label:string, glyph:DemoChromeIcon, action:()=>void, disabled=false) =>
    button(label,action,glyph,{kind:'row',disabled});
  const heading = (value:string) => <Text style={[s.label,{color:c.dim}]}>{value}</Text>;
  const tool = (label:string, id:keyof Props['tools']) =>
    button(label,tools[id].onPress,id,{active:tools[id].active,disabled:!ready,kind:'tile'});
  const menuTile = (label:string, glyph:DemoChromeIcon, target:CompactMenu) =>
    button(label,()=>show(target),glyph,{kind:'tile',disabled:!ready});
  const color = props.color ?? c.text;
  const brushIcon = erasing ? 'eraser' : brush?.id ?? 'ink';
  const tab = (label:string,action:()=>void,active:boolean,sample:ReactNode) =>
    button(label,action,tint=><>{sample}<Text style={{color:tint,fontWeight:active?'600':'400',fontSize:13}}>{label}</Text></>,
      {kind:'choice',active});
  const picker = picking && <>
    {menu==='colors' ? <>
      <View style={s.grid}>{palettes[palette].map((hex,i) =>
        button('墨色 · '+inks[i],()=>props.setColor(hex),tint=>
          <View style={[s.chipRing,{borderColor:props.color?.toLowerCase()===hex ? tint : 'transparent'}]}>
            <View style={[s.color,{backgroundColor:hex,borderColor:c.edge}]} />
          </View>,{kind:'chip',active:props.color?.toLowerCase()===hex}))}</View>
      {props.colorInput}
    </> : erasing ? <View style={s.options}>
      {DEMO_ERASER_MODES.map(mode=>tab(mode.label,()=>props.erase(mode.id as Props['eraser']),props.eraser===mode.id,null))}
    </View> : brush && <View style={s.widths} testID="compact-widths">
      {widths[brush.id].map((v,i)=>button(name+' · '+['极细','细','适中','粗','极粗'][i],()=>props.setWidth(v),
        tint=><WidthSample pen={brush.id} index={i} color={tint}/>,{kind:'width',active:props.size===v,hint:v+' 画板单位'}))}
    </View>}
    <View style={[s.strip,{borderTopColor:c.edge}]} testID="demo-brush-tools">
      <ScrollView horizontal ref={strip} showsHorizontalScrollIndicator={false} style={s.scroller}
        onLayout={e=>setStripWidth(e.nativeEvent.layout.width)} contentContainerStyle={s.nibs}
        keyboardShouldPersistTaps="handled">
        {props.brushes.map((pen,index)=>button(penNames[pen.id] ?? pen.label,()=>props.pickPen(pen),
          tint=><>{icon(pen.id,tint,23,false,color)}{activeIndex===index && badge}</>,
          {kind:'pen',active:ink && pen.id===brush?.id,key:pen.id}))}
        {button('橡皮',()=>props.erase(props.eraser),'eraser',{kind:'pen',active:erasing})}
      </ScrollView>
      <View style={[s.divider,{backgroundColor:c.edge}]} />
      {button('选择共享墨色',()=>show(menu==='colors'?'pens':'colors'),()=>
        <View style={[s.color,{backgroundColor:color,borderColor:c.edge}]} />,
        {expanded:menu==='colors',disabled:erasing})}
    </View>
  </>;
  const content = () => {
    switch (menu) {
      case 'settings': return <>
        {row('外观','sun',()=>show('appearance'),!ready)}
        {row('页面','pages',()=>show('navigator'),!ready)}
        {row('视图与历史','map',()=>show('history'),!ready)}
        {row('控制台','parameters',props.openConsole,!ready)}
        {row('画板菜单','menu',()=>show('board'))}
      </>;
      case 'appearance': return <>
        {heading('画板默认风格')}
        <View style={s.options}>
          {tab('标准绘图',()=>props.applyPreset('standard'),props.drawing==='standard',icon('line',c.text,21))}
          {tab('手绘草图',()=>props.applyPreset(props.drawing==='blackWhite'?'blackWhite':'warm'),
            props.drawing!=='standard',icon('round',c.text,20,true))}
        </View>
        {props.drawing!=='standard' && <View style={s.options}>
          {tab('暖色',()=>props.applyPreset('warm'),props.drawing==='warm',null)}
          {tab('黑白',()=>props.applyPreset('blackWhite'),props.drawing==='blackWhite',null)}
        </View>}
        <Text style={[s.note,{color:c.dim}]}>只影响后续绘制，已有内容保持不变。</Text>
        {heading('UI 风格')}
        <View style={s.options}>{[false,true].map(rounded=>tab(rounded?'胶囊型':'短圆角',()=>setPill(rounded),pill===rounded,
          <View style={[s.outline,{borderRadius:rounded?9:2,borderColor:c.dim}]}>
            {[0,1].map(i=><View key={i} style={{width:6,height:6,borderRadius:rounded?3:1,backgroundColor:c.dim}} />)}
          </View>))}</View>
        {heading('画笔配色方案')}
        <View style={s.options}>{(['clear','mist'] as const).map(id=>{
          const label = id==='clear' ? '清晰标记' : '雾调莫兰迪';
          return button(label,()=>setPalette(id),tint=><View style={s.ribbonWrap}>
            <Text style={{color:tint,fontSize:13}}>{label}</Text>
            <View style={s.ribbon}>{palettes[id].map(hex=><View key={hex} style={{backgroundColor:hex,flex:1}} />)}</View>
          </View>,{kind:'choice',active:palette===id});
        })}</View>
        <Text style={[s.note,{color:c.dim}]}>十个默认墨色，供各笔种共用。</Text>
        {row(darkMode?'切换为浅色':'切换为深色',darkMode?'sun':'moon',props.toggleTheme)}
      </>;
      case 'tools': return <>
        {props.selected && <View style={[s.selection,{borderBottomColor:c.edge}]}>
          {heading('当前选区')}
          {row(props.selected,'parameters',()=>show('objects'))}
        </View>}
        {heading('工具')}
        <View style={s.grid}>
          {tool('平移','hand')}{tool('选择','select')}{menuTile('图形','shape','shape')}
          {tool('文字','text')}{tool('便签','sticky')}{menuTile('插入文件','insert','insert')}
          {menuTile('其他工具','more','more')}
        </View>
      </>;
      case 'shape': return <View style={s.grid}>{DEMO_GEOMETRY_TOOLS.map(item=>
        button(item.label,()=>props.selectShape(item.id),item.id,{kind:'tile',active:props.currentShape===item.id}))}</View>;
      case 'more': return <>{props.children}{row('选择方式','selectBox',()=>show('select'))}</>;
      default: return props.children;
    }
  };

  return <>
    <View pointerEvents="box-none" style={s.header}>
      <View testID="demo-board-identity" style={[s.shell,s.document,shell,{height:layout.header}]}>
        {props.onHome && button('返回画板列表',props.onHome,'home',{disabled:!ready})}
        {button('重命名画板（'+title+'）',props.rename,tint=>
          <Text numberOfLines={1} ellipsizeMode="tail" style={[s.name,{color:tint}]}>{title}</Text>,{kind:'title'})}
      </View>
      <View style={[s.shell,shell,{height:layout.header}]} testID="demo-parameters-entry">
        {button('分享',()=>{},'share',{disabled:true,hint:'当前宿主未接入画板分享'})}
        {button('画板设置',()=>show(settings||props.consoleOpen?undefined:'settings'),'parameters',
          {expanded:Boolean(settings||props.consoleOpen)})}
      </View>
    </View>
    {!picking && <View pointerEvents="box-none" style={s.footer}>
      <View testID="demo-dock" style={[s.shell,s.bottom,shell,{height:layout.dock}]}>
        {button('选择画笔，当前：'+(name ?? '画笔'),props.startPen,tint=>
          <>{icon(brushIcon,tint,20,true)}{badge}</>,{active:ink || erasing,disabled:!ready || !brush})}
        <View style={[s.divider,{backgroundColor:c.edge}]} />
        {button('更多工具',()=>show(menu==='tools'?undefined:'tools'),'more',
          {expanded:!!menu&&!settings,disabled:!ready})}
      </View>
    </View>}
    {menu && <View pointerEvents="box-none" style={[s.sheetFrame,settings ? {top:layout.top,alignItems:'flex-end'}
      : {bottom:picking ? 12 : layout.bottom}]}>
      <View testID="demo-dock-panel" onAccessibilityEscape={close}
        style={[s.sheet,{width:picking?layout.penWidth:settings?layout.settingsWidth:layout.sheetWidth,
          maxHeight:layout.heightLimit+(picking?layout.bottom-12:0),
          backgroundColor:c.panel,borderColor:c.edge,boxShadow:'0px 6px 24px '+c.shadow}]}>
        <View style={s.sheetHeader}>
          {parent && button('返回'+titles[parent],()=>show(parent),'chevronLeft')}
          <Text numberOfLines={1} style={[s.heading,{color:c.text}]}>
            {menu==='pens' ? name+(erasing?' · 擦除方式':' · 笔宽') : titles[menu]}
          </Text>
          {picking && button('收起选笔，继续绘制',close,'chevron')}
          {picking ? button('结束绘制，返回浏览',tools.hand.onPress,'check') : button('关闭面板',close,'close')}
        </View>
        <ScrollView key={picking?'picker':menu} style={s.body} nestedScrollEnabled keyboardShouldPersistTaps="handled"
          contentContainerStyle={picking?s.pickerContent:s.content}>
          {picking ? picker : content()}
        </ScrollView>
      </View>
    </View>}
  </>;
}

const s = StyleSheet.create({
  header:{position:'absolute',top:8,left:8,right:8,flexDirection:'row',justifyContent:'space-between',gap:12,zIndex:6},
  shell:{flexDirection:'row',alignItems:'center',borderWidth:1,padding:1,flexShrink:0},
  document:{flexShrink:1,minWidth:0,paddingRight:10},
  name:{fontSize:14,fontWeight:'600',flexShrink:1},
  hit:{minWidth:44,minHeight:44,alignItems:'center',justifyContent:'center',flexShrink:0,flexDirection:'row'},
  title:{flexShrink:1,paddingHorizontal:4},
  footer:{position:'absolute',bottom:16,left:0,right:0,alignItems:'center',zIndex:6},
  bottom:{paddingHorizontal:4,gap:3},
  divider:{height:19,width:1},
  sheetFrame:{position:'absolute',left:8,right:8,alignItems:'center',zIndex:7},
  sheet:{borderWidth:1,borderRadius:15,overflow:'hidden'},
  sheetHeader:{flexDirection:'row',alignItems:'center',paddingHorizontal:8,minHeight:48},
  heading:{flex:1,fontSize:15,fontWeight:'600',paddingHorizontal:7},
  body:{flexGrow:0,flexShrink:1},
  content:{paddingHorizontal:14,paddingBottom:12},
  pickerContent:{paddingHorizontal:9,paddingBottom:6},
  widths:{flexDirection:'row',justifyContent:'center',gap:1},
  width:{flex:1,maxWidth:76},
  strip:{marginTop:6,paddingTop:6,borderTopWidth:1,flexDirection:'row',alignItems:'center',gap:4},
  scroller:{flex:1,minWidth:0},
  nibs:{gap:2},
  pen:{width:44,height:44},
  color:{width:22,height:22,borderRadius:12,borderWidth:1},
  chip:{width:'20%'},
  chipRing:{padding:3,borderWidth:2,borderRadius:17},
  badge:{position:'absolute',right:6,bottom:6,width:6,height:6,borderRadius:3},
  row:{justifyContent:'flex-start',gap:10,paddingHorizontal:4},
  tile:{flexDirection:'column',width:'33.33%',minHeight:55,gap:3},
  label:{fontSize:12,fontWeight:'600',marginTop:9,marginBottom:6},
  note:{fontSize:12,lineHeight:18,marginVertical:5},
  selection:{borderBottomWidth:1,paddingBottom:5},
  grid:{flexDirection:'row',flexWrap:'wrap'},
  options:{flexDirection:'row',gap:6,marginBottom:3},
  choice:{flex:1,minHeight:48,gap:6,padding:5},
  outline:{width:25,height:15,borderWidth:1,flexDirection:'row',alignItems:'center',padding:2,gap:2},
  ribbonWrap:{width:'100%',gap:6},
  ribbon:{flexDirection:'row',height:9,borderRadius:3,overflow:'hidden'},
});

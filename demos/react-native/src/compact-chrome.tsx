import React, {useEffect, type ReactNode} from 'react';
import {BackHandler, Platform, Pressable, ScrollView, StyleSheet, Text, View} from 'react-native';
import {
  DEMO_GEOMETRY_TOOLS, DEMO_LANDSCAPE_BRUSH_WIDTHS,
  type DemoBrush, type DemoChromeIcon,
} from '../../shared/demo-controls.mjs';
import {compactLayout} from './demo-windows-layout.mjs';
import type {useEditorPreferences} from './editor-appearance';

// canvas.pen / 03-editor / WK9TF. All values here are presentation choices.
// The parent owns the active panel so that a canvas press also dismisses it.
const titles = {
  navigator:'画板页面', history:'视图与历史',
  board:'画板菜单', map:'地图', zoom:'缩放比例', tools:'更多工具', objects:'对象工具',
  shape:'创建图形', insert:'插入文件',
  pens:'画笔选择', colors:'画笔颜色',
};
export type CompactMenu = keyof typeof titles;
export function compactMenu(menu?:string): CompactMenu | undefined {
  return menu && Object.hasOwn(titles,menu) ? menu as CompactMenu : undefined;
}
const parents: Partial<Record<CompactMenu, CompactMenu>> = {
  navigator:'board', history:'board',
  map:'history', zoom:'history', insert:'tools', objects:'board',
};
type Brush = DemoBrush['id'];
export const penNames = {round:'圆笔', marker:'马克笔'} as Partial<Record<Brush, string>>;

const light = {text:'#202632',dim:'#535c70',veil:'#f9fafff5',panel:'#f8f9fffa',edge:'#3845811f',
  accent:'#434fac',pick:'#e6eaff',field:'#f0f2f7',shadow:'#343e8018'};
const dark = {text:'#eef0f7',dim:'#b3bacb',veil:'#191b29f5',panel:'#191b26fa',edge:'#b1bcee26',
  accent:'#c0c7ff',pick:'#323858',field:'#252831',shadow:'#05081638'};

type Props = {
  preferences:ReturnType<typeof useEditorPreferences>;
  width:number; height:number; darkMode:boolean; title:string; menu?:CompactMenu; ready:boolean;
  show:(menu?:CompactMenu) => void; rename:() => void;
  openConsole:() => void; consoleOpen:boolean;
  icon:(id:DemoChromeIcon, color:string, size?:number, tilted?:boolean, accent?:string) => ReactNode;
  tools:Record<'hand'|'select'|'sticky'|'text'|'shape'|'table'|'section'|'comment', {active:boolean; onPress:() => void}>;
  navigation:ReactNode; history:ReactNode;
  shapeSwatch:ReactNode; shapePalette:ReactNode;
  selected?:string; currentShape?:string; selectShape:(id:(typeof DEMO_GEOMETRY_TOOLS)[number]['id']) => void;
  rack:ReactNode; brush?:DemoBrush; size?:number; erasing:boolean;
  eraserPanel:ReactNode;
  setWidth:(width:number) => void;
  penPalette?:ReactNode; children?:ReactNode;
};

export function WidthSample({index,color}: {index:number;color:string}) {
  const height = [1.35,2.2,3.2,4.6,6][index];
  return <View pointerEvents="none" style={{width:26,height,backgroundColor:color,borderRadius:height/2}}/>;
}

export function CompactChrome(props: Props) {
  const {width,height,darkMode,title,menu,show,ready,icon,brush,erasing,tools} = props;
  const {pill} = props.preferences;
  const c = darkMode ? dark : light;
  const layout = compactLayout(width,height);
  const picking = menu === 'pens' || menu === 'colors';
  const settings = menu === 'board' || menu === 'zoom' || menu === 'map' || menu && parents[menu] === 'board';
  const parent = menu && parents[menu];
  const close = () => show();
  const name = erasing ? '橡皮' : brush && (penNames[brush.id] ?? brush.label);
  useEffect(() => {
    if (Platform.OS !== 'android' || (!menu && !props.consoleOpen)) return;
    const subscription = BackHandler.addEventListener('hardwareBackPress', () => {show(parent);return true;});
    return () => subscription.remove();
  },[menu,props.consoleOpen,show,parent]);

  if (props.consoleOpen && layout.fullHeightConsole) return null;

  const shell = {backgroundColor:c.veil,borderColor:c.edge,borderRadius:pill ? 28 : 10,
    boxShadow:'0px 2px 6px '+c.shadow+', 0px 8px 24px '+c.shadow};
  const button = (label:string, action:()=>void, content:DemoChromeIcon | ((tint:string)=>ReactNode),
    options:{active?:boolean;disabled?:boolean;expanded?:boolean;kind?:'row'|'tile'|'choice'|'width'|'title'|'side';
      key?:string;hint?:string} = {}) => {
    const {active,expanded,disabled,kind} = options;
    const selected = active || expanded;
    const primary = kind==='side' && selected;
    const tint = primary ? '#fff' : selected ? c.accent : c.text;
    return <Pressable key={options.key ?? label} accessibilityRole="button" accessibilityLabel={label}
      accessibilityHint={options.hint} accessibilityState={{selected:active,expanded,disabled}}
      disabled={disabled} onPress={action} style={({pressed})=>[s.hit,kind && s[kind],
        {borderRadius:kind==='side' ? 22 : kind ? 7 : pill ? 24 : 6,opacity:disabled ? .4 : 1,
          backgroundColor:primary ? '#5e6ad2' : selected || pressed ? c.pick : kind==='choice' ? c.field : 'transparent'}]}>
      {typeof content==='string' ? icon(content,tint) : content(tint)}
      {(kind==='tile' || kind==='row') && <Text style={{color:tint,fontSize:kind==='tile' ? 12 : 14}}>{label}</Text>}
    </Pressable>;
  };
  const row = (label:string, glyph:DemoChromeIcon, action:()=>void, disabled=false) =>
    button(label,action,glyph,{kind:'row',disabled});
  const picker = picking && <>
    {erasing ? props.eraserPanel : brush && <>
      <View style={s.widths} testID="compact-widths">
        {DEMO_LANDSCAPE_BRUSH_WIDTHS[brush.id].map(({id:v},i)=>button(name+' · '+['极细','细','适中','粗','极粗'][i],()=>props.setWidth(v),
          tint=><WidthSample index={i} color={tint}/>,{kind:'width',active:props.size===v,hint:v+' 画板单位'}))}
      </View>
      <View style={{height:1,marginVertical:5,backgroundColor:c.edge}}/>
      {props.penPalette}
    </>}
  </>;
  const content = () => {
    switch (menu) {
      case 'board': return <>
        {props.selected && row(props.selected,'parameters',()=>show('objects'))}
        {row('页面','pages',()=>show('navigator'),!ready)}
        {row('视图与历史','map',()=>show('history'),!ready)}
        {props.children}
      </>;
      case 'tools': return <>
        {row('Comment','comment',tools.comment.onPress,!ready)}
        {row('Table','table',tools.table.onPress,!ready)}
        {row('Section','section',tools.section.onPress,!ready)}
        {row('Text','text',tools.text.onPress,!ready)}
        {row('Insert','insertFile',()=>show('insert'),!ready)}
      </>;
      case 'shape': return <>{props.shapePalette}<View style={s.grid}>{DEMO_GEOMETRY_TOOLS.map(item=>
        button(item.label,()=>props.selectShape(item.id),item.id,{kind:'tile',active:props.currentShape===item.id}))}{props.shapeSwatch}</View></>;
      default: return props.children;
    }
  };

  return <>
    <View pointerEvents="box-none" style={s.header}>
      <View testID="demo-board-identity" style={[s.shell,s.document,shell,{height:layout.header}]}>
        {button('重命名画板（'+title+'）',props.rename,tint=>
          <Text numberOfLines={1} ellipsizeMode="tail" style={[s.name,{color:tint}]}>{title}</Text>,{kind:'title'})}
        {button('菜单',()=>show(settings?undefined:'board'),'more',{expanded:Boolean(settings)})}
      </View>
      <View style={[s.shell,shell,{height:layout.header}]} testID="demo-parameters-entry">
        {button('分享',()=>{},'share',{disabled:true,hint:'当前宿主未接入画板分享'})}
        {button('参数',()=>props.consoleOpen?show():props.openConsole(),'parameters',
          {expanded:props.consoleOpen,disabled:!ready})}
      </View>
    </View>
    <View pointerEvents="box-none" style={s.footer}>
      <View pointerEvents="box-none" style={s.actions}>
        <View testID="demo-board-navigation" style={[s.shell,shell]}>
          {props.navigation}
          <View style={[s.divider,{backgroundColor:c.edge,marginHorizontal:3}]} />
          <View testID="demo-history" style={s.history}>{props.history}</View>
        </View>
        <View style={[s.shell,shell]}>
          {button('平移',tools.hand.onPress,'hand',{active:tools.hand.active && !menu,disabled:!ready,kind:'side'})}
          {button('点选',tools.select.onPress,'select',{active:tools.select.active && !menu,disabled:!ready,kind:'side'})}
        </View>
      </View>
      <View testID="demo-dock" style={[s.shell,shell,{height:68,paddingHorizontal:3,borderRadius:21}]}>
        {props.rack}
        <View style={[s.divider,{backgroundColor:c.edge,marginHorizontal:3}]}/>
        {button('便签',tools.sticky.onPress,'sticky',{active:tools.sticky.active && menu!=='tools',disabled:!ready,kind:'side'})}
        {button('图形',tools.shape.onPress,'shape',{active:tools.shape.active && menu!=='tools',disabled:!ready,kind:'side'})}
        {button('更多工具',()=>show(menu==='tools'||menu==='insert'?undefined:'tools'),menu==='tools'||menu==='insert'?'close':'insert',
          {expanded:menu==='tools'||menu==='insert',disabled:!ready,kind:'side'})}
      </View>
    </View>
    {menu && <View pointerEvents="box-none" style={[s.sheetFrame,settings ? {top:layout.top,alignItems:'flex-start'}
      : menu==='tools'?{bottom:layout.bottom,alignItems:'flex-end'}:{bottom:layout.bottom}]}>
      <View testID="demo-dock-panel" onAccessibilityEscape={close}
        style={[s.sheet,{width:menu==='tools'?174:picking?layout.penWidth:settings?layout.settingsWidth:layout.sheetWidth,
          maxHeight:menu==='tools'?Math.min(layout.heightLimit,height-210):layout.heightLimit,
          backgroundColor:c.panel,borderColor:c.edge,boxShadow:'0px 6px 24px '+c.shadow}]}>
        {menu!=='tools' && <View style={s.sheetHeader}>
          {parent && button('返回'+titles[parent],()=>show(parent),'chevronLeft')}
          <Text numberOfLines={1} style={[s.heading,{color:c.text}]}>
            {menu==='pens' ? (erasing?'橡皮 · 擦除方式':'笔宽与颜色') : titles[menu]}
          </Text>
          {picking && button('收起选笔，继续绘制',close,'chevron')}
          {picking ? button('结束绘制，返回浏览',tools.hand.onPress,'check') : button('关闭面板',close,'close')}
        </View>}
        <ScrollView key={picking?'picker':menu} style={s.body} nestedScrollEnabled keyboardShouldPersistTaps="handled"
          contentContainerStyle={menu==='tools'?{gap:2,padding:6}:picking?s.pickerContent:s.content}>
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
  footer:{position:'absolute',bottom:16,left:0,right:0,flexDirection:'column-reverse',gap:8,justifyContent:'center',alignItems:'center',zIndex:6},
  history:{flexDirection:'row',alignItems:'center'},
  actions:{flexDirection:'row',alignSelf:'stretch',justifyContent:'space-between',paddingHorizontal:8},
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
  width:{flex:1,maxWidth:44},
  strip:{marginTop:6,paddingTop:6,borderTopWidth:1,flexDirection:'row',alignItems:'center',gap:4},
  scroller:{flex:1,minWidth:0},
  nibs:{gap:2},
  side:{width:34,minWidth:34,height:34,minHeight:34},
  badge:{position:'absolute',right:6,bottom:6,width:6,height:6,borderRadius:3},
  row:{justifyContent:'flex-start',gap:10,paddingHorizontal:4},
  tile:{flexDirection:'column',width:'33.33%',minHeight:55,gap:3},
  label:{fontSize:12,fontWeight:'600',marginTop:9,marginBottom:6},
  selection:{borderBottomWidth:1,paddingBottom:5},
  grid:{flexDirection:'row',flexWrap:'wrap'},
  options:{flexDirection:'row',gap:6,marginBottom:3},
  choice:{flex:1,minHeight:48,gap:6,padding:5},
});

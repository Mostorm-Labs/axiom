import React, {useState, type ReactNode} from 'react';
import {Modal, Platform, Pressable, ScrollView, StyleSheet, Text, useWindowDimensions, View} from 'react-native';
import {DEMO_LANDSCAPE_THEME, DEMO_SETTINGS_TABS, demoEditorPreferences, demoBuildRows,
  type DemoSettingsTab, type DemoBuildDetails, type DemoDrawingPreset, type DemoAppearance, type DemoChromeColors} from '../../shared/demo-controls.mjs';

// NearHub canvas.pen / 03-editor / m5I3dp and WK9TF. Both layouts use the same ink slots.
export const palettes = {
  clear:['#202b39','#ffffff','#d65345','#e38b30','#e4bf39','#408455','#168e91','#397ecc','#7754ad','#bf5888'],
  mist:['#4a494f','#ffffff','#ac7375','#bc8a68','#c8b068','#85977b','#639993','#718daa','#9181a0','#b47f98'],
} as const;
export type InkScheme = keyof typeof palettes;
export const inks = ['墨黑','白','红','橙','黄','绿','青','蓝','紫','玫红'];
export const inkOptions = (scheme: InkScheme) => palettes[scheme].map((id,i) => ({id,label:inks[i]}));

export const editorColors: Record<DemoAppearance,DemoChromeColors> = {
  light:{...DEMO_LANDSCAPE_THEME.light, edge:'#3845811f',rule:'#3845811f',control:'#f0f2f7',
    icon:'#535c70',muted:'#535c70',tint:'#e6eaff',tintEdge:'#c5ccf3',tintInk:'#434fac',
    active:'#5e6ad2',selection:'#5e6ad2',shade:'#343e800f'},
  dark:{...DEMO_LANDSCAPE_THEME.dark, edge:'#b1bcee26',rule:'#b1bcee26',control:'#252831',
    icon:'#b3bacb',muted:'#b3bacb',tint:'#323858',tintEdge:'#485176',tintInk:'#c0c7ff',
    active:'#5e6ad2',selection:'#a8b2ff',shade:'#05081626'},
};

// The host owns defaults across boards. An explicit create preset overrides them once.
export function useEditorPreferences(storage:{get:(key:string)=>unknown;set:(values:Record<string,unknown>)=>void}, defaultPill=false) {
  const key = 'axiom.demo.editor';
  const [prefs,setPrefs] = useState(()=>demoEditorPreferences(storage.get(key),defaultPill));
  return React.useMemo(()=>{
    const change = (patch:Partial<typeof prefs>) => {
      const next = {...prefs,...patch};
      storage.set({[key]:next});
      setPrefs(next);
    };
    return {...prefs,setPill:(pill:boolean)=>change({pill}),setPalette:(palette:InkScheme)=>change({palette}),
      setPreset:(preset:DemoDrawingPreset)=>change({preset})};
  },[prefs,storage]);
}

// Compact editor controls from 01-workspace (view switcher) and 02-editor (snap switch).
export function EditorSettings({touch,compact,dark,glass,preferences,build,toggleTheme,setGlass,icon,close}: {
  touch:boolean;
  compact:boolean;
  dark:boolean;
  glass?:boolean;
  preferences:ReturnType<typeof useEditorPreferences>;
  build?:DemoBuildDetails;
  toggleTheme:()=>void;
  setGlass:(enabled:boolean)=>void;
  icon:(name:'sun'|'moon'|'close',color:string)=>ReactNode;
  close:()=>void;
}) {
  const [tab,setTab] = useState<DemoSettingsTab>('preferences');
  const {width,height} = useWindowDimensions();
  const windows=Platform.OS==='windows', phone=compact && width<460;
  const c=dark?darkPanel:lightPanel;
  const large=touch || compact;
  const {pill,setPill,palette,setPalette,preset,setPreset}=preferences;
  const sketch=preset!=='standard';
  const rowStyle=[s.row,{minHeight:large?52:46}];
  const labelStyle=[s.label,{color:c.ink,fontSize:large?14:13}];
  function pair(label:string,names:[string,string],value:boolean,change:(next:boolean)=>void,labels=names) {
    return <View style={rowStyle}>
      <Text style={labelStyle}>{label}</Text>
      <View style={s.pair}>
        <View style={[s.rail,{backgroundColor:c.field}]} />
        {names.map((name,i)=>{
          const selected=value===(i===1);
          return <Pressable key={name} accessibilityLabel={labels[i]} accessibilityRole="button"
            accessibilityState={{selected}} {...{'aria-pressed':selected}} onPress={()=>change(i===1)}
            style={[s.choice,{minHeight:large?44:28}]}>
            {({pressed})=><View style={[s.choiceFace,
              (selected||pressed)&&{backgroundColor:c.chip,boxShadow:'0px 1px 3px #1213291c'}]}>
              <Text style={{fontSize:large?13:12,fontWeight:selected?'600':'400',color:selected?c.ink:c.muted}}>{name}</Text>
            </View>}
          </Pressable>;
        })}
      </View>
    </View>;
  }
  function toggle(label:string,checked:boolean,change:(next:boolean)=>void,theme=false) {
    // RN Web handles Enter on a switch, but reserves Space for button roles.
    const webKeys=String(Platform.OS)==='web' ? {
      onKeyDown:(event:{key:string;repeat:boolean;preventDefault():void})=>{
        if(event.key!==' ') return;
        event.preventDefault();
        if(!event.repeat)change(!checked);
      },
    } : {};
    return <Pressable {...webKeys} accessibilityRole="switch" accessibilityLabel={theme?'深色模式':label}
      accessibilityState={{checked}} aria-checked={checked} onPress={()=>change(!checked)}
      style={({pressed})=>[...rowStyle,pressed&&{opacity:0.76}]}>
      <Text style={labelStyle}>{label}</Text>
      {theme ? <View style={[s.pair,{backgroundColor:c.field}]}>
        {(['sun','moon'] as const).map((name,i)=>{
          const active=checked===(i===1);
          return <View key={name} style={[s.symbol,active&&{backgroundColor:c.chip,boxShadow:'0px 1px 3px #1213291c'}]}>
            {icon(name,active?c.ink:c.muted)}
          </View>;
        })}
      </View> : <View style={[s.track,{backgroundColor:checked?c.on:c.off,alignItems:checked?'flex-end':'flex-start'}]}>
        <View style={[s.thumb,{backgroundColor:checked?c.thumb:c.ink}]}/>
      </View>}
    </Pressable>;
  }
  const panel=<View testID="demo-settings" style={[s.panel,{backgroundColor:c.panel,borderColor:c.edge,
    maxHeight:Math.max(120,height-(compact?70:24)),boxShadow:dark?'0px 12px 36px #05081638':'0px 12px 36px #343e801a'},
    compact&&s.compact,phone&&s.phone,windows&&{height:'100%',maxHeight:'100%'}]}>
    <View style={s.header}>
      <Text style={[s.title,{color:c.ink}]}>设置</Text>
      <Pressable accessibilityRole="button" accessibilityLabel="关闭设置" onPress={close}
        style={({pressed})=>[s.close,large&&s.touchClose,pressed&&{backgroundColor:c.field}]}>
        {icon('close',c.muted)}
      </Pressable>
    </View>
    <ScrollView style={s.scroll} keyboardShouldPersistTaps="handled">
      <View style={[s.tabs,{borderColor:c.edge}]}>
        {DEMO_SETTINGS_TABS.map(({id,label})=>{
          const selected=tab===id;
          return <Pressable key={id} accessibilityRole="button" accessibilityLabel={label}
            accessibilityState={{selected}} {...{'aria-pressed':selected}} onPress={()=>setTab(id)}
            style={[s.tab,large&&s.touchTab,{borderBottomColor:selected?c.ink:'transparent'}]}>
            <Text style={{fontSize:13,fontWeight:selected?'600':'400',color:selected?c.ink:c.muted}}>{label}</Text>
          </Pressable>;
        })}
      </View>
      {tab==='preferences' ? <>
        {pair('启动风格',['标准','手绘'],sketch,
          next=>{if(next!==sketch)setPreset(next?'warm':'standard');},['标准绘图','手绘草图'])}
        {sketch&&pair('手绘色调',['暖色','黑白'],preset==='blackWhite',mono=>setPreset(mono?'blackWhite':'warm'))}
        {pair('画笔配色',['清晰','雾调'],palette==='mist',mist=>setPalette(mist?'mist':'clear'),['清晰标记','雾调莫兰迪'])}
      </> : tab==='appearance' ? <>
        {toggle('主题',dark,toggleTheme,true)}
        {toggle('胶囊工具栏',pill,setPill)}
        {glass!==undefined&&toggle('毛玻璃浮层',glass,setGlass)}
      </> : [['核心 SDK','Axiom'],...demoBuildRows(build)].map(([label,value])=>
        <View key={label} style={rowStyle}>
          <Text style={[labelStyle,{color:c.muted,fontWeight:'400'}]}>{label}</Text>
          <Text selectable style={labelStyle}>{value}</Text>
        </View>)}
    </ScrollView>
  </View>;
  return <Modal transparent={!windows} visible onRequestClose={close}
    supportedOrientations={Platform.OS==='ios'&&Platform.isPad?['portrait','portrait-upside-down','landscape']:undefined}>
    {windows?<View style={{width:Math.min(width,344),height:Math.min(height,260)}}>{panel}</View>:
      <View style={[s.backdrop,compact&&s.compactBackdrop,phone&&s.phoneBackdrop]}>{panel}</View>}
  </Modal>;
}

const lightPanel={...DEMO_LANDSCAPE_THEME.light,field:'#f0f1f5',chip:'#fff',panel:'#fff',edge:'#e2e4ea',off:'#f0f1f5',on:'#5e6ad2',thumb:'#fff'};
const darkPanel={...DEMO_LANDSCAPE_THEME.dark,field:'#121316',chip:'#292b32',panel:'#18191d',edge:'#30323a',off:'#22242a',on:'#fff',thumb:'#000'};
const s=StyleSheet.create({
  backdrop:{flex:1,alignItems:'center',justifyContent:'center',paddingHorizontal:12,backgroundColor:'#101a3033'},
  compactBackdrop:{alignItems:'flex-end',justifyContent:'flex-start',paddingTop:62,paddingHorizontal:10},
  phoneBackdrop:{justifyContent:'flex-end',paddingHorizontal:6,paddingBottom:6,paddingTop:0},
  panel:{width:'100%',maxWidth:344,paddingTop:10,paddingHorizontal:18,paddingBottom:12,borderRadius:12,borderWidth:1},
  compact:{paddingHorizontal:16,paddingTop:5},
  phone:{maxWidth:'100%',borderTopLeftRadius:16,borderTopRightRadius:16,borderBottomLeftRadius:6,borderBottomRightRadius:6},
  header:{flexDirection:'row',alignItems:'center',justifyContent:'space-between'},
  title:{fontSize:16,fontWeight:'600'},
  close:{alignItems:'center',justifyContent:'center',borderRadius:5,width:32,height:32,marginRight:-8},
  touchClose:{width:44,height:44,marginRight:-12},
  scroll:{flexShrink:1,flexGrow:0},
  tabs:{flexDirection:'row',gap:24,borderBottomWidth:1,marginBottom:6},
  tab:{height:39,marginBottom:-1,borderBottomWidth:2,alignItems:'center',justifyContent:'center'},
  touchTab:{minWidth:44,height:45},
  row:{flexDirection:'row',alignItems:'center',justifyContent:'space-between',gap:12},
  label:{fontWeight:'500',lineHeight:18},
  pair:{flexDirection:'row',padding:2,borderRadius:7},
  rail:{position:'absolute',height:32,borderRadius:7,left:0,right:0,top:'50%',marginTop:-16},
  choice:{minWidth:54,justifyContent:'center'},
  choiceFace:{height:28,borderRadius:5,alignItems:'center',justifyContent:'center'},
  symbol:{width:30,height:26,borderRadius:5,alignItems:'center',justifyContent:'center'},
  track:{width:32,height:18,padding:2,borderRadius:10},
  thumb:{width:14,height:14,borderRadius:7,boxShadow:'0px 1px 2px #0002'},
});

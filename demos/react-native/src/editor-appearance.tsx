import React, {useState, type ReactNode} from 'react';
import {Pressable, StyleSheet, Text, View} from 'react-native';
import {DEMO_LANDSCAPE_THEME, type DemoAppearance, type DemoChromeColors} from '../../shared/demo-controls.mjs';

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

// These preferences belong to the Demo board and survive layout changes.
export function useEditorPreferences() {
  const [pill,setPill] = useState(false);
  const [palette,setPalette] = useState<InkScheme>('clear');
  return {pill,setPill,palette,setPalette:(value:InkScheme)=>setPalette(value)};
}

export function AppearanceSettings({colors:c,touch,dark,glass,sketch,preferences,changeFirstPen,toggleTheme,setGlass,icon,close}: {
  colors: DemoChromeColors;
  touch: boolean;
  dark: boolean;
  glass?: boolean;
  sketch: boolean;
  preferences: ReturnType<typeof useEditorPreferences>;
  changeFirstPen: (sketch:boolean) => void;
  toggleTheme: () => void;
  setGlass: (enabled:boolean) => void;
  icon: (name:'roughnessRegular'|'roughnessLight'|'close',color:string) => ReactNode;
  close: () => void;
}) {
  const {pill,setPill,palette,setPalette} = preferences;
  const pair = (label:string, options:[string,string], value:boolean, change:(next:boolean)=>void,
    mark?:(second:boolean,color:string)=>ReactNode, hint?:string, ribbon=false) =>
    <View style={s.section}>
      <Text style={[s.heading,{color:c.ink}]}>{label}</Text>
      <View style={s.row}>
        {options.map((name,index)=>{
          const second = index===1, selected = value===second;
          const color = selected ? c.tintInk : c.ink;
          return <Pressable key={name} accessibilityRole="button" accessibilityLabel={name}
            accessibilityState={{selected}} onPress={()=>change(second)}
            style={({pressed})=>[s.option,{height:ribbon?52:touch?44:38,backgroundColor:selected||pressed?c.tint:c.control},
              ribbon && s.stack]}>
            {mark?.(second,color)}
            <Text style={[s.label,{color},selected && s.bold]}>{name}</Text>
            {ribbon && <View style={s.ribbon}>{palettes[second?'mist':'clear'].map(hex=>
              <View key={hex} style={{backgroundColor:hex,flex:1}} />)}</View>}
          </Pressable>;
        })}
      </View>
      {hint && <Text style={[s.hint,{color:c.muted}]}>{hint}</Text>}
    </View>;
  return <View testID="demo-appearance" style={s.body}>
    <View style={s.header}>
      <Text style={[s.title,{color:c.ink}]}>画板设置</Text>
      <Pressable accessibilityLabel="关闭设置" accessibilityRole="button" onPress={close}
        style={[s.close,touch && s.touch]}>{icon('close',c.ink)}</Pressable>
    </View>
    <Text style={[s.heading,{color:c.muted}]}>外观</Text>
    {pair('画板默认风格',['Architect','手绘'],sketch,changeFirstPen,
      (second,color)=>icon(second?'roughnessLight':'roughnessRegular',color),'Architect：圆笔 4　/　手绘：铅笔 2')}
    {pair('UI 风格',['短圆角','胶囊型'],pill,setPill,
      (second,color)=><View style={[s.outline,{borderRadius:second?8:3,borderColor:color}]} />)}
    {pair('界面主题',['亮色','暗色'],dark,next=>{if (next!==dark) toggleTheme();})}
    {glass!==undefined && pair('浮层材质',['常规','毛玻璃'],glass,setGlass)}
    {pair('画笔配色方案',['清晰标记','雾调莫兰迪'],palette==='mist',
      second=>setPalette(second?'mist':'clear'),undefined,undefined,true)}
  </View>;
}

const s=StyleSheet.create({
  body:{gap:16},
  header:{height:32,flexDirection:'row',alignItems:'center',justifyContent:'space-between'},
  title:{fontWeight:'700',fontSize:17},
  close:{width:32,height:32,alignItems:'center',justifyContent:'center'},
  touch:{width:44,height:44},
  section:{gap:8},
  heading:{fontSize:13,lineHeight:17,fontWeight:'600'},
  hint:{fontSize:12,lineHeight:17},
  row:{flexDirection:'row',gap:8},
  option:{flex:1,flexDirection:'row',alignItems:'center',justifyContent:'center',gap:7,borderRadius:6},
  label:{fontSize:13},
  bold:{fontWeight:'600'},
  outline:{width:23,height:14,borderWidth:1.4},
  stack:{flexDirection:'column',gap:5,paddingHorizontal:10},
  ribbon:{height:8,width:'100%',flexDirection:'row',borderRadius:2,overflow:'hidden'},
});

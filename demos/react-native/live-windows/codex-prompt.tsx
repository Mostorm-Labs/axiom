import React, {useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {StyleSheet, Text, TextInput, View} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {ChromePanel} from '../src/demo-windows-chrome';
import {createCodexDrawing, promptLimit, type DrawingStatus, type NativeCodexDrawing} from './codex-drawing.mjs';

const native = demoLiveTransport as (NonNullable<typeof demoLiveTransport> & NativeCodexDrawing) | null;
const statusText: Record<DrawingStatus, string> = {
  starting:'正在连接本机 Codex…', drawing:'Codex 正在绘图…', stopped:'已停止绘图。', done:'绘图完成。',
  noChanges:'未确认 Codex 提交，请查看画板。', partial:'绘图中断或提交结果待确认，请查看画板。',
  codex:'请打开 Windows Codex，确认已安装并登录。', unavailable:'本机 Codex 画板连接未就绪。',
  busy:'本机 Live 正忙，请稍后再试。', failed:'Codex 绘图失败。',
};

export function WindowsCodexPrompt({controller, isCurrentBoard, visible, width, bottom, colors, Button}: {
  controller: DemoController;
  isCurrentBoard?: () => boolean;
  visible: boolean;
  width: number;
  bottom: number;
  colors: {surface:string; edge:string; ink:string; muted:string; selection:string};
  Button: ComponentType<{label: string; accessibilityLabel?: string; disabled?: boolean; onPress: () => void}>;
}) {
  const [prompt, setPrompt] = useState('');
  const [status, setStatus] = useState<DrawingStatus>();
  const [focused, setFocused] = useState(false);
  const lifetime = useRef(false);
  const current = useRef(isCurrentBoard);
  useLayoutEffect(() => { current.current = isCurrentBoard; }, [isCurrentBoard]);
  const drawing = useMemo(() => native && typeof native.startPrompt === 'function' ? createCodexDrawing({
    controller, native, isCurrent: () => lifetime.current && (current.current?.() ?? true),
    onState: next => {
      if (!lifetime.current) return;
      setStatus(next);
      if (next === 'done') setPrompt('');
    },
  }) : undefined, [controller]);
  useLayoutEffect(() => {
    lifetime.current = true;
    return () => { lifetime.current = false; drawing?.cancel(); };
  }, [drawing]);
  if (!drawing || !visible) return null;

  const working = status === 'starting' || status === 'drawing';
  return <View pointerEvents="box-none" style={[styles.position, {bottom}]}>
    <ChromePanel testID="demo-codex-prompt" style={[styles.panel, {width, backgroundColor:colors.surface, borderColor:colors.edge}]}>
      <View style={styles.row}>
        <TextInput testID="demo-codex-input" accessibilityLabel="描述要绘制的内容"
          multiline submitBehavior="newline" placeholder="让 Codex 绘图…" placeholderTextColor={colors.muted}
          value={prompt} onChangeText={setPrompt} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
          autoCorrect={false} maxLength={promptLimit} editable={!working}
          style={[styles.input, {color:colors.ink, borderColor:focused ? colors.selection : colors.edge}]} />
        <Button label={working ? '停止' : '发送'} accessibilityLabel={working ? '停止 Codex 并撤销本次授权' : '发送给 Codex 绘图'}
          disabled={!working && !prompt.trim()} onPress={working ? drawing.cancel : () => { void drawing.send(prompt); }} />
      </View>
      {status && <Text accessibilityLiveRegion="polite" numberOfLines={2}
        style={[styles.status, {color:colors.muted}]}>{statusText[status]}</Text>}
    </ChromePanel>
  </View>;
}

const styles = StyleSheet.create({
  position: {position:'absolute', left:0, right:0, alignItems:'center'},
  panel: {borderWidth:1, padding:6},
  row: {flexDirection:'row', alignItems:'center', gap:6},
  input: {flex:1, height:40, borderWidth:1, borderRadius:5, paddingHorizontal:8, paddingVertical:8, fontSize:15},
  status: {fontSize:12, paddingTop:4, paddingHorizontal:2},
});

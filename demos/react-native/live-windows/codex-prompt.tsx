import React, {useEffect, useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {StyleSheet, Text, TextInput, TurboModuleRegistry, View, type TurboModule} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {ChromePanel} from '../src/demo-windows-chrome';
import {createCodexDrawing, promptLimit, type DrawingStatus, type NativeCodexDrawing} from './codex-drawing.mjs';

const native = demoLiveTransport as (NonNullable<typeof demoLiveTransport> & NativeCodexDrawing) | null;
interface InputPane extends TurboModule {
  readTop(): Promise<number>;
}
const inputPane = TurboModuleRegistry.get<InputPane>('AxiomDemoInputPane');
const statusText: Record<DrawingStatus, string> = {
  starting:'正在连接本机 Codex…', drawing:'Codex 正在绘图…', stopped:'已停止绘图。', done:'绘图完成。',
  noChanges:'未确认 Codex 提交，请查看画板。', partial:'绘图中断或提交结果待确认，请查看画板。',
  codex:'请打开 Windows Codex，确认已安装并登录。', unavailable:'本机 Codex 画板连接未就绪。',
  busy:'本机 Live 正忙，请稍后再试。', failed:'Codex 绘图失败。',
};

export function WindowsCodexPrompt({controller, isCurrentBoard, mount, visible, width, viewportHeight, bottom, colors, Button}: {
  controller: DemoController;
  isCurrentBoard?: () => boolean;
  mount?: string;
  visible: boolean;
  width: number;
  viewportHeight: number;
  bottom: number;
  colors: {surface:string; edge:string; ink:string; muted:string; selection:string};
  Button: ComponentType<{label: string; accessibilityLabel?: string; disabled?: boolean; onPress: () => void}>;
}) {
  const [prompt, setPrompt] = useState('');
  const [status, setStatus] = useState<DrawingStatus>();
  const [focused, setFocused] = useState(false);
  const [keyboardTop, setKeyboardTop] = useState(0);
  const lifetime = useRef(false);
  const current = useRef(isCurrentBoard);
  useLayoutEffect(() => { current.current = isCurrentBoard; }, [isCurrentBoard]);
  // A surface reattachment invalidates the grant while the unsent draft stays with the board.
  const drawing = useMemo(() => mount && native && typeof native.startPrompt === 'function' ? createCodexDrawing({
    controller, native, isCurrent: () => lifetime.current && (current.current?.() ?? true),
    onState: next => {
      if (!lifetime.current) return;
      setStatus(next);
      if (next === 'done') setPrompt('');
    },
  }) : undefined, [controller, mount]);
  useLayoutEffect(() => {
    lifetime.current = true;
    setStatus(undefined);
    return () => { lifetime.current = false; drawing?.cancel(); };
  }, [drawing]);
  const watchKeyboard = visible && (focused || keyboardTop > 0);
  useEffect(() => {
    if (!watchKeyboard || !inputPane) { setKeyboardTop(0); return; }
    let active = true;
    let timer: ReturnType<typeof setTimeout> | undefined;
    const read = async () => {
      const top = await inputPane.readTop().catch(() => 0);
      if (!active) return;
      setKeyboardTop(top);
      timer = setTimeout(read, 180);
    };
    void read();
    return () => { active = false; clearTimeout(timer); };
  }, [watchKeyboard]);
  if (!drawing || !visible) return null;

  const working = status === 'starting' || status === 'drawing';
  const aboveKeyboard = keyboardTop > 0 && keyboardTop < viewportHeight ? viewportHeight - keyboardTop + 8 : 0;
  return <View pointerEvents="box-none" style={[styles.position, {bottom:Math.max(bottom, aboveKeyboard)}]}>
    <ChromePanel testID="demo-codex-prompt" style={[styles.panel, {width, backgroundColor:colors.surface, borderColor:colors.edge}]}>
      <View style={styles.row}>
        <TextInput testID="demo-codex-input" accessibilityLabel="描述要绘制的内容"
          multiline scrollEnabled submitBehavior="newline" placeholder="让 NearHub AI Agent 绘图…" placeholderTextColor={colors.muted}
          value={prompt} onChangeText={setPrompt} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
          autoCorrect={false} spellCheck={false} maxLength={promptLimit} editable={!working}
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
  // RNW RichEdit's default face displayed missing glyphs for Chinese input on Windows.
  input: {flex:1, minWidth:0, height:58, borderWidth:1, borderRadius:5, paddingHorizontal:8, paddingVertical:6,
    fontFamily:'Microsoft YaHei UI', fontSize:16},
  status: {fontSize:12, paddingTop:4, paddingHorizontal:2},
});

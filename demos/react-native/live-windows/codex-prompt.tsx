import React, {useEffect, useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {StyleSheet, Text, TextInput, TurboModuleRegistry, View, type TurboModule} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {WindowsEditorOverlaySlot} from '../src/demo-windows-overlay-slot';
import {createCodexDrawing, promptLimit, type DrawingStatus, type NativeCodexDrawing} from './codex-drawing.mjs';

const native = demoLiveTransport as (NonNullable<typeof demoLiveTransport> & NativeCodexDrawing) | null;
interface InputPane extends TurboModule {
  readTop(): Promise<number>;
}
const inputPane = TurboModuleRegistry.get<InputPane>('AxiomDemoInputPane');
const statusText: Record<DrawingStatus, string> = {
  starting:'Preparing Codex…', drawing:'Codex is drawing…', stopped:'Drawing canceled.', done:'Drawing complete.',
  noChanges:'No confirmed changes. Check the board.', partial:'Drawing was interrupted. Check the board for changes.',
  codex:'Open Codex for Windows and sign in.', unavailable:'Could not connect Codex to this board.',
  busy:'This board already has an active Codex connection.', failed:'Could not finish drawing.',
};
export function WindowsCodexPrompt({controller, isCurrentBoard, mount, visible, viewportWidth, viewportHeight, bottomInset,
  topInset, leftInset, rightInset, railBottom, railHeight, railLeftInset, railRightInset, bottomDock,
  externalState, externalStatus, colors, Button}: {
  controller: DemoController;
  isCurrentBoard?: () => boolean;
  mount?: string;
  visible: boolean;
  viewportWidth: number;
  viewportHeight: number;
  topInset: number;
  bottomInset: number;
  leftInset: number;
  rightInset: number;
  railBottom: number;
  railHeight: number;
  railLeftInset: number;
  railRightInset: number;
  bottomDock: boolean;
  externalState?: string;
  externalStatus?: string;
  colors: {surface:string; edge:string; ink:string; muted:string; selection:string; mode?:string};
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
  const externalBusy = externalState === 'connecting' || externalState === 'connected';
  const message = externalStatus || (externalBusy ? 'External Codex is connected.' : status && statusText[status]);
  const aboveKeyboard = keyboardTop > 0 && keyboardTop < viewportHeight ? viewportHeight - keyboardTop + 8 : 0;
  return <WindowsEditorOverlaySlot viewportWidth={viewportWidth} viewportHeight={viewportHeight} topInset={topInset}
      bottomInset={Math.max(bottomInset, aboveKeyboard)} leftInset={leftInset} rightInset={rightInset}
      railBottom={railBottom} railHeight={railHeight} railLeftInset={railLeftInset} railRightInset={railRightInset}
      bottomDock={bottomDock || aboveKeyboard > 0}
      surface={colors.surface} border={colors.edge} suppressed={false} outline={working || externalBusy ? 2 : focused ? 1 : 0}>
    <View testID="demo-codex-prompt" style={styles.panel}>
      {message && <Text accessibilityLiveRegion="polite" numberOfLines={2}
        style={[styles.status, {color:colors.muted}]}>{message}</Text>}
      <View style={styles.row}>
        <TextInput testID="demo-codex-input" accessibilityLabel="描述要绘制的内容"
          multiline scrollEnabled submitBehavior="newline" placeholder="让 Codex 绘图…" placeholderTextColor={colors.muted}
          value={prompt} onChangeText={setPrompt} onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
          autoCorrect={false} spellCheck={false} maxLength={promptLimit} editable={!working}
          style={[styles.input, {color:colors.ink, borderColor:focused ? colors.selection : colors.edge}]} />
        <Button label={working ? 'Cancel' : '发送'} accessibilityLabel={working ? 'Cancel drawing and revoke Codex access' : '发送给 Codex 绘图'}
          disabled={!working && (externalBusy || !prompt.trim())} onPress={working ? drawing.cancel : () => { void drawing.send(prompt); }} />
      </View>
    </View>
  </WindowsEditorOverlaySlot>;
}

const styles = StyleSheet.create({
  panel: {padding:6},
  row: {flexDirection:'row', alignItems:'center', gap:6},
  // RNW RichEdit's default face displayed missing glyphs for Chinese input on Windows.
  input: {flex:1, minWidth:0, height:50, borderWidth:1, borderRadius:5, paddingHorizontal:8, paddingVertical:6,
    fontFamily:'Microsoft YaHei UI', fontSize:16},
  status: {fontSize:12, paddingBottom:4, paddingHorizontal:2},
});

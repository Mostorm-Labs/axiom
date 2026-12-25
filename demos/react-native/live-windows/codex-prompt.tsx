import React, {useEffect, useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {findNodeHandle, StyleSheet, Text, TextInput, TurboModuleRegistry, UIManager, View, type TurboModule} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {WindowsEditorOverlaySlot} from '../src/demo-windows-overlay-slot';
import {createCodexDrawing, promptLimit, type DrawingCommit, type DrawingPreparation, type DrawingStatus, type NativeCodexDrawing} from './codex-drawing.mjs';

const native = demoLiveTransport as (NonNullable<typeof demoLiveTransport> & NativeCodexDrawing) | null;
interface InputPane extends TurboModule {
  readTop(): Promise<number>;
}
const inputPane = TurboModuleRegistry.get<InputPane>('AxiomDemoInputPane');
const statusText: Record<DrawingStatus, string> = {
  starting:'Preparing the board…', connecting:'Connecting to NearHub AI…', waiting:'Waiting for NearHub AI to read the board…',
  planning:'Waiting for the first edit…', drawing:'NearHub AI is drawing…', finishing:'Checking the drawing…', stopped:'Drawing canceled.', done:'Drawing complete.',
  noChanges:'No confirmed changes. Check the board.', partial:'Drawing was interrupted. Check the board for changes.',
  codex:'Open NearHub AI for Windows and sign in.', unavailable:'Could not connect NearHub AI to this board.',
  busy:'Release the other NearHub AI connection first.', failed:'Could not finish drawing. Check the board.',
  missing:'Drawing tools are missing. Open the complete Windows Demo.',
  timeout:'NearHub AI timed out. Check the board before trying again.',
  network:'NearHub AI lost its connection. Check the network and try again.',
  context:'The request is too large. Try a smaller drawing.',
  limit:'NearHub AI reached a usage limit. Try again later.',
  launch:'NearHub AI could not start. Check the Windows installation.',
  request:'NearHub AI could not finish the request. Try a smaller step.',
  unmounted:'The board changed. Send from the current board.',
  disconnected:'Board connection lost. Check the board before trying again.',
  rejected:'The board rejected the edit. Try a simpler shape.',
};
export function WindowsCodexPrompt({controller, isCurrentBoard, mount, visible, viewportWidth, viewportHeight, bottomInset,
  topInset, leftInset, rightInset, railBottom, railHeight, railLeftInset, railRightInset, bottomDock,
  externalState, externalStatus, onPreparing, onCommitted, onDrawingState, onDisplay, compact, colors, Button, liveOpen, canvasOnly}: {
  controller: DemoController;
  isCurrentBoard?: () => boolean;
  mount?: string;
  visible: boolean;
  liveOpen: boolean;
  canvasOnly: boolean;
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
  onCommitted: DrawingCommit;
  onPreparing: DrawingPreparation;
  onDrawingState: (status: DrawingStatus) => void;
  onDisplay: (request:string, drawing:boolean) => void;
  compact: boolean;
  colors: {surface:string; edge:string; ink:string; muted:string; selection:string; mode?:string};
  Button: ComponentType<{label: string; accessibilityLabel?: string; controlHeight?:number; disabled?: boolean; onPress: () => void}>;
}) {
  const [prompt, setPrompt] = useState('');
  const [status, setStatus] = useState<DrawingStatus>();
  const [focused, setFocused] = useState(false);
  const input = useRef<TextInput>(null);
  const panelWasOpen = useRef(false);
  useLayoutEffect(() => {
    const restore = panelWasOpen.current && !liveOpen && visible && !canvasOnly;
    panelWasOpen.current = liveOpen;
    if (!restore) return;
    // Wait for the modal's native focus scope to be removed. Keep the same
    // RichEdit instance and selection across a board grant or revocation.
    const frame = requestAnimationFrame(() => input.current?.focus());
    return () => cancelAnimationFrame(frame);
  }, [liveOpen, visible, canvasOnly]);
  const sent = useRef('');
  const editing = useRef(false);
  // Windows RichEdit advances its revision on endEditing as well as change.
  // TextInput.clear() only knows about changes, so clicking Send can cause
  // its command to be discarded as stale after focus moves to the button.
  const revision = useRef<{tag:number; count:number} | null>(null);
  function observeEdit(count?:number) {
    const tag = findNodeHandle(input.current);
    if (tag == null || count == null || !Number.isSafeInteger(count)) return false;
    const last = revision.current;
    if (last?.tag === tag && count < last.count) return false;
    revision.current = {tag, count};
    return true;
  }
  function replaceDraft(value:string) {
    const last = revision.current;
    if (last && last.tag === findNodeHandle(input.current)) {
      // The native count check also protects any text typed since this event.
      UIManager.dispatchViewManagerCommand(last.tag, 'setTextAndSelection',
        [last.count, value, value.length, value.length]);
    } else if (!value) {
      input.current?.clear();
    }
    setPrompt(value);
  }
  const [keyboardTop, setKeyboardTop] = useState(0);
  const lifetime = useRef(false);
  const current = useRef(isCurrentBoard);
  const insets = useRef({top:0,bottom:0,left:0,right:0});
  useLayoutEffect(() => {
    insets.current = {top:topInset + 12, bottom:Math.max(bottomInset + (bottomDock ? 130 : 0), railBottom + railHeight + 80),
      left:Math.max(leftInset, 20), right:Math.max(rightInset, 20)};
  }, [topInset, bottomInset, leftInset, rightInset, railBottom, railHeight, bottomDock]);
  useLayoutEffect(() => { current.current = isCurrentBoard; }, [isCurrentBoard]);
  // A surface reattachment invalidates the grant while the unsent draft stays with the board.
  const drawing = useMemo(() => mount && native && typeof native.startPrompt === 'function' ? createCodexDrawing({
    controller, native, isCurrent: () => lifetime.current && (current.current?.() ?? true),
    drawingInsets: () => insets.current,
    onPreparing, onCommitted, onDisplay,
    onState: next => {
      if (!lifetime.current) return;
      setStatus(next);
      onDrawingState(next);
      if (next === 'starting') {
        // Clear the submitted text once. Keep this same editable RichEdit,
        // selection owner and IME through all presentation transitions.
        editing.current = false;
        replaceDraft('');
      } else if (!['connecting','waiting','planning','drawing','finishing'].includes(next)) {
        if (next !== 'done' && !editing.current) {
          replaceDraft(sent.current);
        }
        sent.current = '';
      }
    },
  }) : undefined, [controller, mount, onPreparing, onCommitted, onDrawingState, onDisplay]);
  useLayoutEffect(() => {
    lifetime.current = true;
    setStatus(undefined);
    return () => { lifetime.current = false; drawing?.cancel(); };
  }, [drawing]);
  const watchKeyboard = visible && !canvasOnly && (focused || keyboardTop > 0);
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
  if (!drawing || !visible || canvasOnly) return null;

  const working = status === 'starting' || status === 'connecting' || status === 'waiting' || status === 'planning' ||
    status === 'drawing' || status === 'finishing';
  const externalBusy = externalState === 'connecting' || externalState === 'connected';
  const controlHeight = compact ? 36 : 40;
  const message = externalStatus || (externalState === 'connecting' ? 'Connecting to external NearHub AI…' :
    externalBusy ? 'External NearHub AI is connected. Revoke board access to send here.' :
    status === 'done' && prompt ? undefined : status && statusText[status]);
  const aboveKeyboard = keyboardTop > 0 && keyboardTop < viewportHeight ? viewportHeight - keyboardTop + 8 : 0;
  return <WindowsEditorOverlaySlot viewportWidth={viewportWidth} viewportHeight={viewportHeight} topInset={topInset}
      bottomInset={Math.max(bottomInset, aboveKeyboard)} leftInset={leftInset} rightInset={rightInset}
      railBottom={railBottom} railHeight={railHeight} railLeftInset={railLeftInset} railRightInset={railRightInset}
      bottomDock={bottomDock || aboveKeyboard > 0}
      surface={colors.surface} border={colors.edge} suppressed={false} compact={compact} outline={working || externalBusy ? 2 : focused ? 1 : 0}
      status={message && <Text accessibilityLiveRegion="polite" numberOfLines={2}
        style={[styles.status, {color:colors.ink}]}>{message}</Text>}>
    <View testID="demo-codex-prompt" style={styles.panel}>
      <View style={styles.row}>
        <TextInput ref={input} testID="demo-codex-input" accessibilityLabel="描述要绘制的内容"
          multiline scrollEnabled submitBehavior="newline" placeholder="让 Codex 绘图…" placeholderTextColor={colors.muted}
          value={prompt} onChange={({nativeEvent}) => {
            observeEdit(nativeEvent.eventCount);
            editing.current = true;
            setPrompt(nativeEvent.text);
          }}
          onEndEditing={({nativeEvent}) => {
            const {eventCount, text} = nativeEvent as {eventCount?:number; text:string};
            if (observeEdit(eventCount) && sent.current && !editing.current && text === sent.current) {
              // The button may already have started the turn before this blur arrived.
              replaceDraft('');
            }
          }}
          onFocus={() => setFocused(true)} onBlur={() => setFocused(false)}
          autoCorrect={false} spellCheck={false} maxLength={promptLimit}
          hitSlop={{top:4,bottom:4,left:0,right:0}}
          style={[styles.input,{height:controlHeight,paddingTop:compact ? 8 : 10,fontSize:compact ? 15 : 16,color:colors.ink,
            borderColor:focused ? colors.selection : colors.edge}]} />
        <View style={{width:72}}>
          <Button controlHeight={controlHeight} label={working ? 'Stop' : '发送'}
            accessibilityLabel={working ? 'Stop drawing and revoke Codex access' : '发送给 Codex 绘图'}
            disabled={!working && (externalBusy || !prompt.trim())} onPress={working ? drawing.cancel : () => {
              sent.current=prompt;
              void drawing.send(prompt);
            }} />
        </View>
      </View>
    </View>
  </WindowsEditorOverlaySlot>;
}

const styles = StyleSheet.create({
  panel: {padding:4},
  row: {flexDirection:'row', alignItems:'center', gap:6},
  // RNW RichEdit's default face displayed missing glyphs for Chinese input on Windows.
  input: {flex:1, minWidth:0, borderWidth:1, borderRadius:5, paddingHorizontal:8, paddingBottom:2,
    fontFamily:'Microsoft YaHei UI', fontSize:16},
  status: {fontSize:13, textAlign:'center', paddingHorizontal:10, paddingVertical:5},
});

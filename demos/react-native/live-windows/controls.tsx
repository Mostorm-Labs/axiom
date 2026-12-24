import React, {useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {Text, type StyleProp, type TextStyle} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {createMountedLocalLive, type LocalLiveState} from './mounted-local.mjs';

const native = demoLiveTransport;
const port = native?.getConstants?.().localPort ?? 0;

export function useWindowsLoopbackLive(controller: DemoController, mounted: boolean, isCurrentBoard?: () => boolean,
  onWrite?: () => ((success:boolean) => void) | undefined) {
  const [state, setState] = useState<LocalLiveState>('stopped');
  const current = useRef({mounted, isCurrentBoard});
  useLayoutEffect(() => { current.current = {mounted, isCurrentBoard}; }, [mounted, isCurrentBoard]);
  const live = useMemo(() => {
    if (!native || !port) return undefined;
    return createMountedLocalLive({native, port, controller, onState:setState, onWrite,
      isCurrent: () => current.current.mounted && (current.current.isCurrentBoard?.() ?? true)});
  }, [controller, onWrite]);
  useLayoutEffect(() => {
    if (mounted && live) return live.revoke;
  }, [mounted, live]);
  return live && {state, target: live.target, grant: live.grant, revoke: live.revoke};
}

const text: Record<LocalLiveState, string> = {
  stopped:'当前画板未授权。授权后，同机 Codex 可以读取和编辑此画板。',
  connecting:'Connecting to external Codex…',
  connected:'External Codex is connected to this board.',
  disconnected:'Connection lost. Check Axiom MCP in Codex, then grant access again.',
};

export function WindowsLoopbackLiveControls({live, Button, textStyle, onClose, cursorEnabled, onToggleCursor, busy}: {
  live: NonNullable<ReturnType<typeof useWindowsLoopbackLive>>;
  Button: ComponentType<{label:string; onPress:()=>void; disabled?:boolean}>;
  textStyle?: StyleProp<TextStyle>;
  onClose: () => void;
  cursorEnabled?: boolean;
  onToggleCursor?: () => void;
  busy?: boolean;
}) {
  const pending = live.state === 'connecting';
  const active = live.state === 'connected';
  return <>
    <Text accessibilityLiveRegion="polite" style={textStyle}>{busy ? 'Finish or cancel the current drawing first.' : text[live.state]}</Text>
    <Button label="授权当前画板读写" disabled={pending || active || busy} onPress={() => {void live.grant();}} />
    <Button label="撤销画板授权" disabled={!active && !pending} onPress={live.revoke} />
    {onToggleCursor && <Button label={cursorEnabled ? 'Hide drawing cursor' : 'Show drawing cursor'} onPress={onToggleCursor} />}
    <Button label="关闭" onPress={onClose} />
  </>;
}

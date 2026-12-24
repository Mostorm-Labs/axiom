import React, {useLayoutEffect, useMemo, useRef, useState, type ComponentType} from 'react';
import {Text, type StyleProp, type TextStyle} from 'react-native';
import {demoLiveTransport, type DemoController} from '../src/demo-platform';
import {createMountedLocalLive, type LocalLiveState} from './mounted-local.mjs';

const native = demoLiveTransport;
const port = native?.getConstants?.().localPort ?? 0;

export function useWindowsLoopbackLive(controller: DemoController, mounted: boolean, isCurrentBoard?: () => boolean) {
  const [state, setState] = useState<LocalLiveState>('stopped');
  const current = useRef({mounted, isCurrentBoard});
  useLayoutEffect(() => { current.current = {mounted, isCurrentBoard}; }, [mounted, isCurrentBoard]);
  const live = useMemo(() => {
    if (!native || !port) return undefined;
    return createMountedLocalLive({native, port, controller, onState:setState,
      isCurrent: () => current.current.mounted && (current.current.isCurrentBoard?.() ?? true)});
  }, [controller]);
  useLayoutEffect(() => {
    if (mounted && live) return live.revoke;
  }, [mounted, live]);
  return live && {state, grant: live.grant, revoke: live.revoke};
}

const text: Record<LocalLiveState, string> = {
  stopped:'当前画板未授权。授权后，同机 Codex 可以读取和编辑此画板。',
  connecting:'正在验证本机 Codex 连接并注册画板…',
  connected:'已连接。同机 Codex 可以读取和编辑当前画板。',
  disconnected:'本机连接已断开。检查 Codex 的 Axiom MCP 状态后，重新授权当前画板。',
};

export function WindowsLoopbackLiveControls({live, Button, textStyle, onClose}: {
  live: NonNullable<ReturnType<typeof useWindowsLoopbackLive>>;
  Button: ComponentType<{label:string; onPress:()=>void; disabled?:boolean}>;
  textStyle?: StyleProp<TextStyle>;
  onClose: () => void;
}) {
  const pending = live.state === 'connecting';
  const active = live.state === 'connected';
  return <>
    <Text accessibilityLiveRegion="polite" style={textStyle}>{text[live.state]}</Text>
    <Button label="授权当前画板读写" disabled={pending || active} onPress={() => {void live.grant();}} />
    <Button label="撤销画板授权" disabled={!active && !pending} onPress={live.revoke} />
    <Button label="关闭" onPress={onClose} />
  </>;
}

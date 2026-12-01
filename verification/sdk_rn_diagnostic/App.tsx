import React, {useEffect, useRef, useState} from 'react';
import {Modal, PixelRatio, Pressable, SafeAreaView, ScrollView, StyleSheet, Text, TurboModuleRegistry, View,
  type TurboModule} from 'react-native';
import {createNativeController, type NativeController} from '@mostorm/axiom-react-native';
import {AxiomDemo} from '@mostorm/axiom-react-native/demo';
import {captureBoardBytes, readBoardBytes, readSettledBoard, restoreBoardResources, restoreBoardView,
  type DiagnosticBoard} from '../sdk_web_diagnostic/board-file.mjs';

const profiles = {
  low: {id: 1, label: '低', limits: [32, 96, 8]},
  medium: {id: 2, label: '中', limits: [128, 256, 32]},
  high: {id: 3, label: '高', limits: [256, 512, 64]},
} as const;
type Profile = keyof typeof profiles;
type Session = {controller: NativeController; profile: Profile};

interface DiagnosticFiles extends TurboModule {
  pickDiagnostic(): Promise<string | null>;
  shareDiagnostic(base64: string): Promise<void>;
}
const files = TurboModuleRegistry.get<DiagnosticFiles>('AxiomDemoFiles');
const base64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

function decodeFile(value: string): Uint8Array {
  const padding = value.endsWith('==') ? 2 : value.endsWith('=') ? 1 : 0;
  const bytes = new Uint8Array(value.length / 4 * 3 - padding);
  for (let i = 0, j = 0; j < bytes.length; i += 4) {
    const a = base64.indexOf(value[i]), b = base64.indexOf(value[i + 1]);
    const c = base64.indexOf(value[i + 2]), d = base64.indexOf(value[i + 3]);
    bytes[j++] = (a << 2) | (b >> 4);
    if (j < bytes.length) bytes[j++] = (b << 4) | (c >> 2);
    if (j < bytes.length) bytes[j++] = (c << 6) | d;
  }
  return bytes;
}

function encodeFile(bytes: Uint8Array): string {
  const chunks: string[] = [];
  for (let offset = 0; offset < bytes.length; offset += 12288) {
    let chunk = '';
    for (let i = offset; i < Math.min(offset + 12288, bytes.length); i += 3) {
      const a = bytes[i], b = bytes[i + 1] ?? 0, c = bytes[i + 2] ?? 0;
      chunk += base64[a >> 2] + base64[((a & 3) << 4) | (b >> 4)] +
        (i + 1 < bytes.length ? base64[((b & 15) << 2) | (c >> 6)] : '=') +
        (i + 2 < bytes.length ? base64[c & 63] : '=');
    }
    chunks.push(chunk);
  }
  return chunks.join('');
}

const message = (error: unknown) => error instanceof Error ? error.message : String(error);

async function openSession(profile: Profile, board?: DiagnosticBoard): Promise<Session> {
  const header = board?.header;
  const options = {
    documentId: header?.documentId ?? '0123456789abcdef0123456789abcdef',
    permission: 'localSingleUser' as const,
    diagnosticCacheProfile: profiles[profile].id,
    restore: board && header ? {
      bytes: new Uint8Array(await board.snapshot.arrayBuffer()),
      metadata: {
        documentRevision: header.documentRevision, recoveryFrontier: header.recoveryFrontier,
        checkpointDigest: header.checkpointDigest, resourceBinding: '1',
      },
    } : undefined,
  };
  return {controller: await createNativeController(options), profile};
}

async function waitForSurface(controller: NativeController) {
  const deadline = Date.now() + 10000;
  while (Date.now() < deadline) {
    try {
      if ((await controller.readState()).surface.available) return;
    } catch (error) {
      if (!(error instanceof Error) || !('code' in error) || error.code !== 'NOT_ATTACHED') throw error;
    }
    await new Promise<void>(resolve => setTimeout(resolve, 50));
  }
  throw new Error('诊断画板初始化失败。请检查文件版本或快照内容。');
}

function Action({label, disabled, selected, onPress}: {
  label: string; disabled?: boolean; selected?: boolean; onPress: () => void;
}) {
  return <Pressable accessibilityRole="button" accessibilityLabel={label} disabled={disabled}
    accessibilityState={{disabled: !!disabled, selected}} onPress={onPress}
    style={[styles.button, selected && styles.selected, disabled && styles.disabled]}>
    <Text style={styles.text}>{label}</Text>
  </Pressable>;
}

function Diagnostics({session, onClose, replace}: {
  session: Session;
  onClose: () => void;
  replace: (profile: Profile, board: DiagnosticBoard) => Promise<void>;
}) {
  const [draft, setDraft] = useState(session.profile);
  const [status, setStatus] = useState('画板已就绪。');
  const [busy, setBusy] = useState(false);
  const running = useRef(false);
  const [optional, shared, entry] = profiles[session.profile].limits;

  const run = (waiting: string, action: () => Promise<string>) => {
    if (running.current) return;
    running.current = true;
    setBusy(true);
    setStatus(waiting);
    void action().then(setStatus, error => setStatus(message(error))).finally(() => {
      running.current = false;
      setBusy(false);
    });
  };
  const close = () => {if (!running.current) onClose();};

  return <Modal visible transparent onRequestClose={close}>
    <View style={styles.backdrop}>
      <View accessibilityViewIsModal testID="demo-diagnostics" style={styles.panel}>
        <Text accessibilityRole="header" style={styles.title}>画板诊断</Text>
        <ScrollView keyboardShouldPersistTaps="handled" contentContainerStyle={styles.content} style={styles.scroll}>
          <View style={styles.row}>
            <Action label="导出诊断文件" disabled={busy || !files} onPress={() => run('正在读取快照和资源…', async () => {
              const bytes = await captureBoardBytes(session.controller, session.profile, PixelRatio.get());
              await files!.shareDiagnostic(encodeFile(bytes));
              return '诊断文件分享已结束。';
            })} />
            <Action label="导入诊断文件" disabled={busy || !files} onPress={() => run('请选择诊断文件…', async () => {
              const value = await files!.pickDiagnostic();
              if (value === null) return '已取消导入。';
              setStatus('正在校验诊断文件…');
              await replace(draft, await readBoardBytes(decodeFile(value)));
              return '画板已恢复，撤销历史重新开始。';
            })} />
          </View>
          <View style={styles.row}>
            <Text style={styles.text}>缓存档位</Text>
            {(Object.keys(profiles) as Profile[]).map(key => <Action key={key} label={profiles[key].label}
              selected={key === draft} disabled={busy} onPress={() => setDraft(key)} />)}
            <Action label="应用并重开" disabled={busy || draft === session.profile}
              onPress={() => run('正在用当前画板重开…', async () => {
                const bytes = await captureBoardBytes(session.controller, session.profile, PixelRatio.get());
                await replace(draft, await readBoardBytes(bytes));
                return '已应用缓存档位，撤销历史重新开始。';
              })} />
          </View>
          <Text style={styles.text}>{`缓存 ${optional} MiB · 共享上限 ${shared} MiB · 单项 ${entry} MiB`}</Text>
          <Text accessibilityLiveRegion="polite" style={styles.text}>{status}</Text>
        </ScrollView>
        <View style={styles.actions}><Action label="关闭" disabled={busy} onPress={close} /></View>
      </View>
    </View>
  </Modal>;
}

export default function App() {
  const [sessions, setSessions] = useState<{current?: Session; staging?: Session}>({});
  const [showDiagnostics, setShowDiagnostics] = useState(false);
  const [error, setError] = useState('');
  const mounted = useRef(false);
  const owned = useRef(new Set<NativeController>()).current;
  const current = sessions.current;

  useEffect(() => {
    let active = true;
    mounted.current = true;
    void openSession('high').then(async next => {
      if (!active) {await next.controller.close(); return;}
      owned.add(next.controller);
      setSessions({current: next});
    }).catch(error => {if (active) setError(message(error));});
    return () => {
      active = false;
      mounted.current = false;
      for (const controller of owned) void controller.close().catch(console.error);
      owned.clear();
    };
  }, [owned]);

  const replace = async (profile: Profile, board: DiagnosticBoard) => {
    if (!current) throw new Error('画板尚未就绪。');
    await readSettledBoard(current.controller);
    const next = await openSession(profile, board);
    owned.add(next.controller);
    try {
      if (!mounted.current) throw new Error('画板已关闭。');
      setSessions({current, staging: next});
      await waitForSurface(next.controller);
      await restoreBoardResources(next.controller, board);
      await restoreBoardView(next.controller, board.header);
      await readSettledBoard(current.controller);
      await current.controller.close();
      owned.delete(current.controller);
      if (mounted.current) {
        setError('');
        setSessions({current: next});
      }
    } catch (error) {
      if (mounted.current) setSessions({current});
      await next.controller.close();
      owned.delete(next.controller);
      throw error;
    }
  };

  return <SafeAreaView style={styles.root}>
    <View style={styles.root}>
      {[current, sessions.staging].map(session => session && (
        <View key={session.controller.sessionToken} accessibilityElementsHidden={session !== current}
          pointerEvents={session === current ? 'auto' : 'none'}
          style={[StyleSheet.absoluteFill, session !== current && styles.staging]}>
          <AxiomDemo controller={session.controller} error={session === current ? error : ''} setError={setError}
            onOpenDiagnostics={() => setShowDiagnostics(true)} />
        </View>
      ))}
      {!current && <Text style={styles.text}>{error || '正在创建诊断画板…'}</Text>}
    </View>
    {current && showDiagnostics && <Diagnostics session={current} onClose={() => setShowDiagnostics(false)} replace={replace} />}
  </SafeAreaView>;
}

const styles = StyleSheet.create({
  root: {flex: 1, backgroundColor: '#fff'},
  staging: {opacity: 0},
  backdrop: {flex: 1, padding: 16, alignItems: 'center', justifyContent: 'center', backgroundColor: '#15243a35'},
  panel: {width: '100%', maxWidth: 420, maxHeight: '90%', padding: 18, gap: 12, borderRadius: 12,
    borderWidth: 1, borderColor: '#d7dee8', backgroundColor: '#fff'},
  title: {fontSize: 17, fontWeight: '600', color: '#243246'},
  scroll: {flexGrow: 0},
  content: {gap: 12},
  row: {flexDirection: 'row', alignItems: 'center', flexWrap: 'wrap', gap: 8},
  actions: {flexDirection: 'row', justifyContent: 'flex-end'},
  button: {minHeight: 32, paddingHorizontal: 10, borderWidth: 1, borderRadius: 6, borderColor: '#d7dee8', justifyContent: 'center'},
  selected: {backgroundColor: '#e7f0ff', borderColor: '#8bb1eb'},
  disabled: {opacity: .4},
  text: {fontSize: 13, color: '#243246'},
});

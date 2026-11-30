import React, {useEffect, useRef, useState, type ReactNode} from 'react';
import {
  Modal,
  Platform,
  Pressable,
  ScrollView,
  StyleSheet,
  Text,
  TextInput,
  TurboModuleRegistry,
  View,
  type GestureResponderEvent,
  type TurboModule,
} from 'react-native';
import {
  AxiomCanvasView,
  createDemoCreationAppearance,
  createNativeController,
  DEMO_BOARD_ACTIONS,
  DEMO_DRAWING_TOOLS,
  DEMO_ERASER_MODES,
  DEMO_PRESSURE_SOURCES,
  DEMO_SELECTION_MODES,
  DEMO_SHAPES,
  resolveDemoBrushChoices,
  type AppearancePatch,
  type AppearanceSnapshot,
  type AppearanceValues,
  type Color,
  type DemoBrush,
  type DocumentBackground,
  type InkBrushConfig,
  type NativeController,
  type RuntimeState,
} from '@mostorm/axiom-react-native';

const DOCUMENT_ID = '0123456789abcdef0123456789abcdef';
const windowsUiScale = Platform.OS === 'windows' ? 1.2 : 1;
// RNW lays out in device-independent units and applies the monitor DPI itself.
const ui = (size: number) => Math.round(size * windowsUiScale);
const tools = Object.fromEntries(DEMO_DRAWING_TOOLS.map(tool => [tool.id, tool]));
const board = Object.fromEntries(DEMO_BOARD_ACTIONS.map(action => [action.id, action.label]));
const shapes = [...DEMO_SHAPES, {id: 'table', label: '表格'}, {id: 'section', label: '分区'}];
const shapeChoices = DEMO_SHAPES.filter(shape => shape.id !== 'sticky');
const brushFamilies = {round: 1, marker: 2, chalk: 3, crayon: 4, watercolor: 5, laser: 6};
const brushHints = [
  '', '平滑圆头 · 速度模拟粗细', '斜切扁头 · 半透明叠色', '粉笔颗粒 · 压力控制纸纹覆盖',
  '柔边蜡笔 · 压力控制出墨与纸纹', '柔和色洗 · 压力控制浓淡与纸纹', '临时光迹 · 自动消退',
];
const backgroundModes = [
  {id: 'plain', label: '纯色'},
  {id: 'dots', label: '点阵'},
  {id: 'grid', label: '方格线'},
] as const;
const fillModes = [
  {id: 'none', label: '无'},
  {id: 'solid', label: '纯色'},
  {id: 'hachure', label: '斜线'},
  {id: 'crosshatch', label: '交叉线'},
] as const;

const brushRanges = {
  size: ['笔宽', 1, 128, 1],
  opacity: ['透明度', 0, 1, .05],
  thinning: ['粗细变化 Thinning', -1, 1, .01],
  streamline: ['轨迹稳定 Streamline', 0, 1, .01],
  smoothing: ['曲线平滑 Smoothing', 0, 1, .01],
  startTaper: ['起笔收尖', 0, 128, 1],
  endTaper: ['收笔收尖', 0, 128, 1],
  markerAngle: ['笔头角度', -3.14, 3.14, .05],
  markerFlatness: ['扁率', .05, 1, .05],
  density: ['粉笔覆盖率', 0, 1, .05],
  textureScale: ['纸纹尺度', .25, 32, .25],
  deposition: ['蜡笔沉积', 0, 1, .05],
  wetEdge: ['水彩湿边', 0, 1, .05],
} as const;
type BrushRange = keyof typeof brushRanges;
const taperFields = ['thinning', 'streamline', 'startTaper', 'endTaper'] as const;
const vectorFields = ['thinning', 'streamline', 'smoothing', 'startTaper', 'endTaper'] as const;
const detailFields: Record<InkBrushConfig['family'], readonly BrushRange[]> = {
  1: vectorFields,
  2: ['markerAngle', 'markerFlatness', ...vectorFields],
  3: ['density', 'textureScale', ...taperFields],
  4: ['deposition', 'textureScale', ...taperFields],
  5: ['wetEdge', 'textureScale', ...taperFields],
  6: [],
};

type Tool = Parameters<NativeController['selectTool']>[0];
type Shape = Parameters<NativeController['selectShape']>[0];
type SelectionMode = Parameters<NativeController['setSelectionMode']>[0];
type BrushConfig = Required<InkBrushConfig>;
type ImageMime = Parameters<NativeController['importImage']>[1];
type SelectedImage = Awaited<ReturnType<NativeController['readSelectedImage']>>;
type ImageCrop = Awaited<ReturnType<NativeController['readCrop']>>;

interface DemoImagePicker extends TurboModule {
  pickImage(): Promise<{base64: string; mime: ImageMime} | null>;
}

const imagePicker = Platform.OS === 'windows'
  ? TurboModuleRegistry.get<DemoImagePicker>('AxiomDemoImagePicker')
  : null;

function decodeImageBytes(base64: string): Uint8Array {
  const alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  const padding = base64.endsWith('==') ? 2 : base64.endsWith('=') ? 1 : 0;
  const bytes = new Uint8Array(base64.length / 4 * 3 - padding);
  for (let source = 0, target = 0; target < bytes.length; source += 4) {
    const a = alphabet.indexOf(base64[source]);
    const b = alphabet.indexOf(base64[source + 1]);
    const c = alphabet.indexOf(base64[source + 2]);
    const d = alphabet.indexOf(base64[source + 3]);
    bytes[target++] = (a << 2) | (b >> 4);
    if (target < bytes.length) bytes[target++] = (b << 4) | (c >> 2);
    if (target < bytes.length) bytes[target++] = (c << 6) | d;
  }
  return bytes;
}

function errorMessage(error: unknown) {
  return error instanceof Error ? error.message : String(error);
}

function hexColor(value: Color) {
  return '#' + value.slice(0, 3).map(part => Math.round(part * 255).toString(16).padStart(2, '0')).join('');
}

function parseColor(value: string, alpha: number): Color {
  const hex = value.trim().replace(/^#/, '');
  if (!/^[\da-f]{6}$/i.test(hex)) throw new Error('请输入六位十六进制颜色');
  return [
    parseInt(hex.slice(0, 2), 16) / 255,
    parseInt(hex.slice(2, 4), 16) / 255,
    parseInt(hex.slice(4, 6), 16) / 255,
    alpha,
  ];
}

function DemoButton({label, active, disabled, primary, onPress}: {
  label: string;
  active?: boolean;
  disabled?: boolean;
  primary?: boolean;
  onPress?: () => void;
}) {
  const [hovered, setHovered] = useState(false);
  const [focused, setFocused] = useState(false);
  return (
    <Pressable
      accessibilityRole="button"
      accessibilityLabel={label}
      accessibilityState={{selected: active, disabled}}
      disabled={disabled}
      onPress={onPress}
      onHoverIn={() => setHovered(true)}
      onHoverOut={() => setHovered(false)}
      onFocus={() => setFocused(true)}
      onBlur={() => setFocused(false)}
      style={({pressed}) => [
        styles.button,
        !disabled && (hovered || pressed) && styles.buttonHover,
        active && styles.buttonActive,
        primary && styles.buttonPrimary,
        focused && styles.buttonFocus,
        disabled && styles.disabled,
      ]}>
      <Text style={[styles.text, active && styles.activeText, primary && styles.primaryText]}>{label}</Text>
    </Pressable>
  );
}

function ToolbarRow({label, compact, last, properties, children}: {
  label: string;
  compact: boolean;
  last?: boolean;
  properties?: boolean;
  children?: ReactNode;
}) {
  const height = ui(properties ? (compact ? 36 : 48) : (compact ? 38 : 52));
  return (
    <View style={[styles.row, compact && styles.compactRow, last && styles.lastRow, {height}]}>
      <Text style={[styles.rowLabel, compact && styles.compactLabel]}>{label}</Text>
      <ScrollView
        horizontal
        keyboardShouldPersistTaps="handled"
        style={styles.rowScroll}
        contentContainerStyle={[styles.rowContent, (compact || properties) && styles.compactContent]}>
        {children}
      </ScrollView>
    </View>
  );
}

function Field({label, children}: {label: string; children: ReactNode}) {
  return <View style={styles.group}><Text style={styles.text}>{label}</Text>{children}</View>;
}

function ValueInput({label, value, onCommit, numeric, color, disabled}: {
  label: string;
  value: string;
  onCommit: (value: string) => void;
  numeric?: boolean;
  color?: boolean;
  disabled?: boolean;
}) {
  const [draft, setDraft] = useState<string>();
  return (
    <TextInput
      accessibilityLabel={label}
      value={draft ?? value}
      editable={!disabled}
      maxLength={color ? 7 : 14}
      autoCorrect={false}
      autoCapitalize="none"
      keyboardType={numeric ? 'numbers-and-punctuation' : 'default'}
      selectTextOnFocus
      onChangeText={setDraft}
      onEndEditing={event => {
        const next = event.nativeEvent.text.trim();
        setDraft(undefined);
        if (next !== value) onCommit(next);
      }}
      style={[styles.input, color && styles.colorInput, disabled && styles.disabled]}
    />
  );
}

function ColorField({label, value, onCommit, disabled}: {
  label: string;
  value: Color;
  onCommit: (value: string) => void;
  disabled?: boolean;
}) {
  const hex = hexColor(value);
  return (
    <Field label={label}>
      <View style={[styles.swatch, {backgroundColor: hex}]} />
      <ValueInput label={label} value={hex} onCommit={onCommit} color disabled={disabled} />
    </Field>
  );
}

const TRACK_WIDTH = ui(100);

function RangeField({range, value, onCommit, disabled}: {
  range: readonly [string, number, number, number];
  value: number;
  onCommit: (value: number) => void;
  disabled?: boolean;
}) {
  const [label, min, max, step] = range;
  const [draft, setDraft] = useState<number>();
  const rounded = (value: number) => Number(value.toFixed(3));
  const normalize = (value: number) => Math.max(min, Math.min(max, rounded(value)));
  const atPointer = (event: GestureResponderEvent) => {
    const offset = (event.nativeEvent.locationX / TRACK_WIDTH) * (max - min);
    return normalize(min + Math.round(offset / step) * step);
  };
  const fillWidth = Math.max(0, Math.min(TRACK_WIDTH, TRACK_WIDTH * ((draft ?? value) - min) / (max - min || 1)));
  const commit = (next: number) => {
    setDraft(undefined);
    if (next !== value) onCommit(next);
  };
  return (
    <Field label={label}>
      <View
        accessible
        accessibilityRole="adjustable"
        accessibilityLabel={label}
        accessibilityState={{disabled}}
        // Fabric's Windows accessibility range fields accept only integers.
        accessibilityValue={{text: String(rounded(draft ?? value))}}
        accessibilityActions={[{name: 'increment'}, {name: 'decrement'}]}
        onAccessibilityAction={event => {
          if (disabled) return;
          const {actionName} = event.nativeEvent;
          if (actionName === 'increment') commit(normalize(value + step));
          if (actionName === 'decrement') commit(normalize(value - step));
        }}
        onStartShouldSetResponder={() => !disabled}
        onResponderGrant={event => setDraft(atPointer(event))}
        onResponderMove={event => setDraft(atPointer(event))}
        onResponderRelease={event => commit(atPointer(event))}
        onResponderTerminate={() => setDraft(undefined)}
        style={[styles.rangeHitArea, disabled && styles.disabled]}>
        <View pointerEvents="none" style={styles.rangeTrack}>
          <View style={[styles.rangeFill, {width: fillWidth}]} />
          <View style={[styles.rangeThumb, {left: fillWidth - ui(6)}]} />
        </View>
      </View>
      <ValueInput
        label={`${label}数值`}
        value={String(rounded(value))}
        numeric
        disabled={disabled}
        onCommit={text => {
          const number = Number(text);
          if (text && Number.isFinite(number)) commit(normalize(number));
        }}
      />
    </Field>
  );
}

function BackgroundDialog({value, onCancel, onApply}: {
  value: DocumentBackground;
  onCancel: () => void;
  onApply: (value: DocumentBackground) => Promise<void>;
}) {
  const [draft, setDraft] = useState(value);
  const [error, setError] = useState('');
  const [saving, setSaving] = useState(false);
  const apply = async () => {
    setSaving(true);
    try {
      await onApply(draft);
    } catch (error) {
      setError(errorMessage(error));
      setSaving(false);
    }
  };
  const changeColor = (key: 'color' | 'patternColor', value: string) => {
    try {
      const color = parseColor(value, draft[key][3]);
      setDraft(previous => ({...previous, [key]: color}));
      setError('');
    } catch (error) {
      setError(errorMessage(error));
    }
  };
  const patternColor = hexColor(draft.patternColor);
  return (
    <Modal transparent onRequestClose={onCancel} visible>
      <View style={styles.dialogBackdrop}>
        <View style={[styles.panel, styles.dialog]}>
          <Text style={styles.dialogTitle}>画板背景</Text>
          <Field label="背景样式">
            {backgroundModes.map(mode => (
              <DemoButton key={mode.id} label={mode.label} active={mode.id === draft.mode}
                onPress={() => setDraft(previous => ({...previous, mode: mode.id}))} />
            ))}
          </Field>
          <ColorField label="底色" value={draft.color} onCommit={value => changeColor('color', value)} />
          <ColorField label="点线颜色" value={draft.patternColor} onCommit={value => changeColor('patternColor', value)} />
          <View style={[styles.backgroundPreview, {backgroundColor: hexColor(draft.color)}]}>
            {draft.mode !== 'plain' && Array.from({length: 6}, (_, row) => (
              <View key={row} style={[styles.patternRow, draft.mode === 'grid' && {borderBottomWidth: 1, borderColor: patternColor}]}>
                {Array.from({length: 30}, (_, column) => (
                  <View key={column} style={draft.mode === 'dots'
                    ? [styles.patternDot, {backgroundColor: patternColor}]
                    : [styles.patternLine, {borderColor: patternColor}]} />
                ))}
              </View>
            ))}
          </View>
          {error ? <Text style={styles.errorText}>{error}</Text> : null}
          <View style={styles.dialogActions}>
            <DemoButton label="取消更改" disabled={saving} onPress={onCancel} />
            <DemoButton label="应用背景" primary disabled={saving || !!error} onPress={() => {void apply();}} />
          </View>
        </View>
      </View>
    </Modal>
  );
}

export default function App() {
  const [controller, setController] = useState<NativeController>();
  const [error, setError] = useState('');

  useEffect(() => {
    let mounted = true;
    let session: NativeController | undefined;
    void createNativeController({
      documentId: DOCUMENT_ID,
      permission: 'localSingleUser',
      onError: error => {if (mounted) setError(errorMessage(error));},
    }).then(async next => {
      if (mounted) {
        session = next;
        setController(next);
      } else {
        await next.close();
      }
    }).catch(error => {if (mounted) setError(errorMessage(error));});
    return () => {
      mounted = false;
      void session?.close().catch(console.error);
    };
  }, []);

  return controller
    ? <CanvasDemo controller={controller} error={error} setError={setError} />
    : <View style={styles.root}><Status text="正在创建会话…" error={error} /></View>;
}

function CanvasDemo({controller, error, setError}: {
  controller: NativeController;
  error: string;
  setError: (error: string) => void;
}) {
  const [compact, setCompact] = useState(true);
  const [state, setState] = useState<RuntimeState>();
  const [viewMounted, setViewMounted] = useState(true);
  const [importing, setImporting] = useState(false);
  const [brushes, setBrushes] = useState<readonly DemoBrush[]>([]);
  const [brush, setBrush] = useState<BrushConfig | null>(null);
  const [preferredShape, setPreferredShape] = useState<Shape>('rectangle');
  const [background, setBackground] = useState<DocumentBackground>();
  const [appearance, setAppearance] = useState<{key: string; value: AppearanceSnapshot}>();
  const [appearanceRefresh, setAppearanceRefresh] = useState(0);
  const [imageContext, setImageContext] = useState<{key: string; image: SelectedImage; crop?: ImageCrop}>();
  const [imageRefresh, setImageRefresh] = useState(0);
  const [creationAppearance] = useState(() => createDemoCreationAppearance(controller.appearance));
  const actions = useRef(Promise.resolve());
  const imageImportInProgress = useRef(false);

  useEffect(() => controller.subscribeState(setState), [controller]);

  const initialized = state !== undefined;
  useEffect(() => {
    if (!initialized) return;
    let mounted = true;
    void (async () => {
      try {
        const available = await controller.brushPresets();
        if (!mounted) return;
        const choices = resolveDemoBrushChoices(available);
        let config = await controller.readBrushConfig();
        if (!config && choices[0] && mounted) {
          await controller.selectBrush(choices[0].profileId, choices[0].revision);
          config = await controller.readBrushConfig();
        }
        if (mounted) {
          setBrushes(choices);
          setBrush(config);
        }
      } catch (error) {
        if (mounted) setError(errorMessage(error));
      }
    })();
    return () => {mounted = false;};
  }, [controller, initialized, setError]);

  const ready = viewMounted && state?.surface.available === true;
  const creating = state?.creationMode === true;
  const tool = state?.tool ?? tools.ink.toolCode;
  const ink = !creating && tool === tools.ink.toolCode;
  const selecting = !creating && tool === tools.select.toolCode;
  const erasing = !creating && tool === tools.partialEraser.toolCode;
  const shapeOptions = creating && shapeChoices[state.shape] !== undefined;
  const eraser = state?.eraserMode === 1 ? 'objectEraser' : 'partialEraser';
  const selectedCount = state?.selected.length ?? 0;
  const selectionMode = DEMO_SELECTION_MODES[state?.selectionMode ?? 0]?.id;
  const appearanceKey = ready && state && (creating || (selecting && selectedCount > 0))
    ? (creating ? `shape:${state.shape}` : `selection:${state.selectionRevision}:${state.generation}`)
    : undefined;
  const imageKey = ready && state && selecting && selectedCount === 1
    ? `${state.primary}:${state.selectionRevision}:${state.generation}:${state.target.attachmentEpoch}`
    : undefined;
  const activeContacts = state?.activeContacts;
  const selectedImage = imageKey && imageContext?.key === imageKey ? imageContext.image : undefined;
  const crop = imageKey && imageContext?.key === imageKey && imageContext.crop?.active ? imageContext.crop : undefined;

  useEffect(() => {
    if (!appearanceKey) return;
    let active = true;
    const read = creating ? controller.appearance.readDefaults : controller.appearance.read;
    void read().then(value => {
      if (active) setAppearance({key: appearanceKey, value});
    }).catch(error => {
      if (active) setError(errorMessage(error));
    });
    return () => {active = false;};
  }, [appearanceKey, appearanceRefresh, controller, creating, setError]);

  useEffect(() => {
    if (!imageKey) return;
    let active = true;
    void (async () => {
      try {
        const image = await controller.readSelectedImage();
        const crop = image.available ? await controller.readCrop() : undefined;
        if (active) setImageContext({key: imageKey, image, crop});
      } catch (error) {
        if (active) setError(errorMessage(error));
      }
    })();
    return () => {active = false;};
  }, [imageKey, imageRefresh, activeContacts, controller, setError]);

  const run = (action: () => Promise<unknown>) => {
    actions.current = actions.current.then(async () => {
      try {
        await action();
        setError('');
      } catch (error) {
        setError(errorMessage(error));
      }
    });
  };
  const selectTool = (name: Tool) => run(() => controller.selectTool(name));
  const selectShape = (name: Shape) => run(async () => {
    await controller.selectShape(name);
    await creationAppearance.select(name);
    setAppearanceRefresh(revision => revision + 1);
    if (shapeChoices.some(shape => shape.id === name)) setPreferredShape(name);
  });
  const selectBrush = (preset: DemoBrush) => run(async () => {
    await controller.selectBrush(preset.profileId, preset.revision);
    await controller.selectTool('ink');
    setBrush(await controller.readBrushConfig());
  });
  const changeBrush = (patch: (config: BrushConfig) => Partial<InkBrushConfig>) => run(async () => {
    const config = await controller.readBrushConfig();
    if (!config) return;
    await controller.setBrushConfig({...config, ...patch(config)});
    setBrush(await controller.readBrushConfig());
  });
  const zoom = (factor: number) => run(async () => {
    const {camera, surface} = await controller.readState();
    await controller.zoomAt(surface.width / 2, surface.height / 2, camera.scale * factor);
  });
  const importImage = () => {
    if (!imagePicker || imageImportInProgress.current) return;
    imageImportInProgress.current = true;
    setImporting(true);
    run(async () => {
      try {
        const image = await imagePicker.pickImage();
        if (image) await controller.importImage(decodeImageBytes(image.base64), image.mime);
      } finally {
        imageImportInProgress.current = false;
        setImporting(false);
      }
    });
  };
  const runCropAction = (action: () => Promise<unknown>) => run(async () => {
    try {
      await action();
    } finally {
      setImageRefresh(revision => revision + 1);
    }
  });
  const startCrop = (objectId: SelectedImage['objectId']) => runCropAction(async () => {
    const image = await controller.readSelectedImage();
    if (image.editable && image.objectId === objectId) await controller.beginCrop(objectId);
  });
  const zoomCrop = (token: ImageCrop['token'], percent: number) => runCropAction(async () => {
    const current = await controller.readCrop();
    if (!current.active || current.token !== token) return;
    const {sourceRect, width, height} = current.content;
    await controller.updateCrop({token, sourceRect, width, height, scale: percent / 100});
  });

  const style = appearance?.key === appearanceKey ? appearance?.value : undefined;
  const changeAppearance = (change: AppearancePatch | ((values: AppearanceValues) => AppearancePatch)) => run(async () => {
    if (!style?.writable) return;
    if (creating) {
      const current = await controller.readState();
      if (!current.creationMode || current.shape !== state?.shape) return;
      const {values} = await controller.appearance.readDefaults();
      await creationAppearance.patch(typeof change === 'function' ? change(values) : change);
    } else {
      await controller.appearance.patch(typeof change === 'function' ? change(style.values) : change, style);
    }
    setAppearanceRefresh(revision => revision + 1);
  });
  const brushField = (field: BrushRange) => brush && (
    <RangeField key={field} range={brushRanges[field]} value={brush[field]} disabled={!ready}
      onCommit={value => changeBrush(() => ({[field]: value}))} />
  );
  const toolName = creating
    ? shapes[state?.shape ?? -1]?.label
    : erasing ? '橡皮擦' : DEMO_DRAWING_TOOLS.find(choice => choice.toolCode === tool)?.label;
  const fillAvailable = style?.writable && (creating || style.fillEligible.length > 0);
  const strokeAvailable = style?.writable && (creating || style.strokeEligible.length > 0);
  const cropMinimum = crop ? Math.max(25, Math.ceil(100 * crop.scale * Math.max(crop.content.sourceRect[2], crop.content.sourceRect[3]) - 1e-8)) : 25;
  const contextTitle = crop ? '图片裁剪' : creating ? `新建默认 · ${toolName}`
    : selecting && selectedCount > 0 ? `已选 ${selectedCount} 个对象` : toolName;
  const status = !viewMounted ? '画布已分离，会话保留'
    : ready && state ? `${state.objects} objects · ${selectedCount} selected · 缩放 ${Math.round(state.camera.scale * 100)}%`
      : '正在连接画布…';

  return (
    <View style={styles.root} onLayout={({nativeEvent: {layout}}) => setCompact(layout.width <= 600 || layout.height < 480)}>
      <View style={[styles.panel, compact && styles.compactPanel, styles.tools]}>
        <ToolbarRow label="工具" compact={compact}>
          <View style={styles.group}>
            <DemoButton label={tools.select.label} active={selecting} disabled={!ready} onPress={() => selectTool('select')} />
            <DemoButton label={tools.ink.label} active={ink} disabled={!ready} onPress={() => selectTool('ink')} />
            <DemoButton label="橡皮擦" active={erasing} disabled={!ready} onPress={() => selectTool(eraser)} />
            <DemoButton label="图形" active={shapeOptions} disabled={!ready} onPress={() => selectShape(preferredShape)} />
            <DemoButton label={tools.text.label} active={!creating && tool === tools.text.toolCode} disabled={!ready} onPress={() => selectTool('text')} />
            {shapes.slice(5, 7).map((shape, index) => (
              <DemoButton key={shape.id} label={shape.label} active={creating && state?.shape === index + 5}
                disabled={!ready} onPress={() => selectShape(shape.id as Shape)} />
            ))}
            <DemoButton label="图片" disabled={!ready || !imagePicker || importing} onPress={importImage} />
            <DemoButton label="分区" active={creating && state?.shape === 7} disabled={!ready} onPress={() => selectShape('section')} />
            <DemoButton label={tools.hand.label} active={!creating && tool === tools.hand.toolCode} disabled={!ready} onPress={() => selectTool('hand')} />
          </View>
        </ToolbarRow>
        {/* A fixed options row keeps tool switches from resizing the native canvas. */}
        <ToolbarRow label="选项" compact={compact}>
          <View style={styles.group}>
            {ink && brushes.map(preset => (
              <DemoButton key={preset.id} label={preset.label} active={brush?.family === brushFamilies[preset.id]}
                disabled={!ready} onPress={() => selectBrush(preset)} />
            ))}
            {ink && brush && (
              <Text style={styles.hint}>
                {brush.family === 1 && brush.thinning === 0 ? '平滑圆头 · 固定笔宽' : brushHints[brush.family]}
              </Text>
            )}
            {selecting && DEMO_SELECTION_MODES.map(mode => (
              <DemoButton key={mode.id} label={mode.label} active={selectionMode === mode.id} disabled={!ready}
                onPress={() => run(() => controller.setSelectionMode(mode.id as SelectionMode))} />
            ))}
            {erasing && DEMO_ERASER_MODES.map(mode => (
              <DemoButton key={mode.id} label={mode.label} active={eraser === mode.id} disabled={!ready}
                onPress={() => selectTool(mode.id as Tool)} />
            ))}
            {shapeOptions && shapeChoices.map((shape, index) => (
              <DemoButton key={shape.id} label={shape.label} active={state?.shape === index} disabled={!ready}
                onPress={() => selectShape(shape.id as Shape)} />
            ))}
          </View>
        </ToolbarRow>
        <ToolbarRow label="画板" compact={compact} last>
          <View style={styles.group}>
            <DemoButton label={board.undo} disabled={!ready || !state?.canUndo} onPress={() => run(() => controller.undo())} />
            <DemoButton label={board.redo} disabled={!ready || !state?.canRedo} onPress={() => run(() => controller.redo())} />
            <DemoButton label={board.fit} disabled={!ready} onPress={() => run(() => controller.fitContent())} />
          </View>
          <View style={styles.dividedGroup}>
            <DemoButton label="缩小" disabled={!ready} onPress={() => zoom(.8)} />
            <DemoButton label="放大" disabled={!ready} onPress={() => zoom(1.25)} />
          </View>
          <View style={styles.dividedGroup}>
            <DemoButton label={board.background} disabled={!ready} onPress={() => run(async () => setBackground(await controller.readBackground()))} />
            <DemoButton label={board.export} disabled />
            <DemoButton label={viewMounted ? board.detach : '重新挂载'} onPress={() => setViewMounted(current => !current)} />
          </View>
        </ToolbarRow>
      </View>

      <View style={styles.workspace}>
        {viewMounted && <AxiomCanvasView style={styles.canvas} sessionToken={controller.sessionToken} />}
      </View>

      <View style={[styles.panel, compact && styles.compactPanel]}>
        <ToolbarRow label="参数" compact={compact} properties>
          <Text style={styles.contextTitle}>{contextTitle}</Text>
          {crop ? (
            <View style={styles.group}>
              <RangeField key={crop.token} range={['图片缩放 (%)', cropMinimum, 400, 1]} value={Math.round(crop.scale * 100)}
                disabled={cropMinimum >= 400} onCommit={percent => zoomCrop(crop.token, percent)} />
              <Text style={styles.hint}>拖动图片或裁剪框边缘</Text>
            </View>
          ) : ink && brush ? (
            <View style={styles.group}>
              {brush.family !== 6 && (
                <Field label="压力来源">
                  {DEMO_PRESSURE_SOURCES.map(source => (
                    <DemoButton key={source.id} label={source.label} active={brush.pressureSource === source.id} disabled={!ready}
                      onPress={() => changeBrush(() => ({pressureSource: source.id}))} />
                  ))}
                </Field>
              )}
              <ColorField label="笔迹颜色" value={brush.color} disabled={!ready}
                onCommit={value => changeBrush(config => ({color: parseColor(value, config.color[3])}))} />
              {brushField('size')}
              {brushField('opacity')}
            </View>
          ) : style?.writable ? (
            <View style={styles.group}>
              <DemoButton label="手绘" active={style.values.enabled} onPress={() => changeAppearance({enabled: !style.values.enabled})} />
              <RangeField range={['程度', 0, 3, .01]} value={style.values.roughness}
                onCommit={roughness => changeAppearance({enabled: true, roughness})} />
              {fillAvailable && (
                <>
                  <Field label="填充">
                    {fillModes.map(mode => (
                      <DemoButton key={mode.id} label={mode.label} active={style.values.fillKind === mode.id}
                        onPress={() => changeAppearance({fillKind: mode.id})} />
                    ))}
                  </Field>
                  <ColorField label="填充色" value={style.values.fill} disabled={style.values.fillKind === 'none'}
                    onCommit={value => changeAppearance(({fill}) => ({fill: parseColor(value, fill[3])}))} />
                </>
              )}
              {strokeAvailable && (
                <>
                  <DemoButton label="描边" active={style.values.strokeEnabled}
                    onPress={() => changeAppearance({strokeEnabled: !style.values.strokeEnabled})} />
                  <ColorField label="描边色" value={style.values.stroke}
                    onCommit={value => changeAppearance(({stroke}) => ({stroke: parseColor(value, stroke[3]), strokeEnabled: true}))} />
                </>
              )}
            </View>
          ) : (
            <Text style={styles.hint}>{creating ? '点击按默认大小创建，拖动可自定范围' : tool === tools.hand.toolCode ? '拖动画板移动视角' : '选择工具或对象以调整参数'}</Text>
          )}
        </ToolbarRow>
        <ToolbarRow label="属性" compact={compact} properties last>
          {crop && (
            <View style={styles.group}>
              <DemoButton label="完成裁剪" primary onPress={() => runCropAction(() => controller.commitCrop(crop.token))} />
              <DemoButton label="取消裁剪" onPress={() => runCropAction(() => controller.cancelCrop(crop.token))} />
            </View>
          )}
          {!crop && selectedImage?.available && (
            <DemoButton label="裁剪" disabled={!selectedImage.editable} onPress={() => startCrop(selectedImage.objectId)} />
          )}
          {ink && brush && <View style={styles.group}>{detailFields[brush.family].map(brushField)}</View>}
          {!crop && !ink && style?.writable && (
            <View style={styles.group}>
              {strokeAvailable && (
                <RangeField range={['线宽', .1, 1024, .5]} value={style.values.strokeWidth}
                  onCommit={strokeWidth => changeAppearance({strokeWidth, strokeEnabled: true})} />
              )}
              <RangeField range={['透明度', 0, 1, .05]} value={style.values.opacity}
                onCommit={opacity => changeAppearance({opacity})} />
              {(creating ? state.shape !== 1 && state.shape !== 5 : style.radiusEligible.length > 0) && (
                <RangeField range={['圆角', 0, Math.max(128, style.values.cornerRadius), .5]} value={style.values.cornerRadius}
                  onCommit={cornerRadius => changeAppearance({cornerRadius})} />
              )}
            </View>
          )}
        </ToolbarRow>
      </View>
      <Status text={status} error={error} compact={compact} />
      {background && (
        <BackgroundDialog value={background} onCancel={() => setBackground(undefined)}
          onApply={async value => {
            await controller.setBackground(value);
            setBackground(undefined);
          }} />
      )}
    </View>
  );
}

function Status({text, error, compact}: {text: string; error: string; compact?: boolean}) {
  return (
    <View pointerEvents="none" style={[styles.status, compact && styles.compactStatus, !!error && styles.errorStatus]}>
      <Text accessibilityLiveRegion="polite" style={[styles.statusText, !!error && styles.errorText]} numberOfLines={1}>
        {error || text}
      </Text>
    </View>
  );
}

const styles = StyleSheet.create({
  root: {flex: 1, backgroundColor: '#fff'},
  workspace: {flex: 1, minHeight: 0, marginVertical: 8},
  canvas: {flex: 1},
  panel: {
    flexShrink: 0, marginHorizontal: 16, borderWidth: 1, borderColor: '#d7dee8',
    borderRadius: 12, backgroundColor: '#fff', overflow: 'hidden',
    boxShadow: '0px 5px 24px rgba(23, 44, 76, 0.10)',
  },
  compactPanel: {marginHorizontal: 8},
  tools: {marginTop: 12},
  row: {
    flexDirection: 'row', alignItems: 'center', flexShrink: 0,
    paddingHorizontal: ui(16), borderBottomWidth: 1, borderColor: '#edf0f5',
  },
  compactRow: {paddingHorizontal: 8},
  lastRow: {borderBottomWidth: 0, backgroundColor: '#f8fafc'},
  rowLabel: {width: ui(44), flexShrink: 0, color: '#7b8798', fontSize: ui(12)},
  compactLabel: {width: ui(34)},
  rowScroll: {flex: 1, minWidth: 0, alignSelf: 'stretch'},
  rowContent: {alignItems: 'center', gap: 16, paddingHorizontal: 2},
  compactContent: {gap: 10},
  group: {flexDirection: 'row', alignItems: 'center', flexShrink: 0, gap: ui(6)},
  dividedGroup: {
    flexDirection: 'row', alignItems: 'center', flexShrink: 0, gap: ui(6),
    paddingLeft: 16, borderLeftWidth: 1, borderColor: '#e1e6ee',
  },
  button: {
    minHeight: ui(32), paddingHorizontal: ui(10), paddingVertical: ui(5), justifyContent: 'center',
    borderWidth: 1, borderRadius: 6, borderColor: '#d7dee8', backgroundColor: '#fff',
  },
  buttonHover: {backgroundColor: '#f0f5fc', borderColor: '#a8bfdc'},
  buttonActive: {backgroundColor: '#e7f0ff', borderColor: '#8bb1eb'},
  buttonPrimary: {backgroundColor: '#2866ba', borderColor: '#2866ba'},
  buttonFocus: {borderColor: '#3978cf'},
  disabled: {opacity: .4},
  text: {fontSize: ui(13), color: '#243246'},
  activeText: {color: '#174c99'},
  primaryText: {color: '#fff'},
  hint: {fontSize: ui(13), color: '#8290a3'},
  contextTitle: {fontSize: ui(13), color: '#52657d', fontWeight: '500', flexShrink: 0},
  input: {
    width: ui(52), height: ui(30), paddingHorizontal: ui(5), paddingVertical: 0,
    borderWidth: 1, borderRadius: 6, borderColor: '#d7dee8', backgroundColor: '#fff',
    color: '#243246', fontSize: ui(13),
  },
  colorInput: {width: ui(76)},
  swatch: {width: ui(22), height: ui(24), borderRadius: 5, borderWidth: 1, borderColor: '#d7dee8'},
  rangeHitArea: {width: TRACK_WIDTH, height: ui(28), justifyContent: 'center'},
  rangeTrack: {height: 4, borderRadius: 2, backgroundColor: '#dce4ef'},
  rangeFill: {height: 4, borderRadius: 2, backgroundColor: '#3978cf'},
  rangeThumb: {position: 'absolute', top: 2 - ui(6), width: ui(12), height: ui(12), borderRadius: ui(6), backgroundColor: '#3978cf'},
  status: {
    height: ui(28), alignSelf: 'flex-start', flexShrink: 0, marginHorizontal: 16,
    marginTop: 8, marginBottom: 8, paddingHorizontal: 12, justifyContent: 'center',
    borderRadius: 8, backgroundColor: '#fff',
  },
  compactStatus: {height: ui(24), marginHorizontal: 8, marginVertical: 4, paddingHorizontal: 8},
  statusText: {fontSize: ui(12), color: '#6a7a90'},
  errorStatus: {backgroundColor: '#fff1f0'},
  errorText: {color: '#b42318'},
  dialogBackdrop: {flex: 1, padding: 8, justifyContent: 'center', alignItems: 'center', backgroundColor: '#15243a35'},
  dialog: {width: '100%', maxWidth: ui(390), padding: ui(20), gap: ui(12)},
  dialogTitle: {fontSize: ui(17), fontWeight: '600', color: '#243246'},
  dialogActions: {flexDirection: 'row', justifyContent: 'flex-end', gap: 8},
  backgroundPreview: {height: 76, overflow: 'hidden', borderRadius: 6, borderWidth: 1, borderColor: '#d7dee8'},
  patternRow: {height: 12, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-around'},
  patternDot: {width: 2, height: 2, borderRadius: 1},
  patternLine: {height: 12, borderLeftWidth: 1},
});

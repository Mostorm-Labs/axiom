import React, {useEffect, useRef, useState, type ReactNode} from 'react';
import {
  findNodeHandle,
  Image,
  KeyboardAvoidingView,
  Modal,
  NativeModules,
  Platform,
  Pressable,
  SafeAreaView,
  ScrollView,
  StatusBar,
  StyleSheet,
  Text,
  TextInput,
  TurboModuleRegistry,
  useWindowDimensions,
  View,
  type GestureResponderEvent,
  type TurboModule,
} from 'react-native';
import {
  AxiomCanvasView,
  createNativeController,
  type AppearancePatch,
  type AppearanceSnapshot,
  type AppearanceValues,
  type BoardOverview,
  type Color,
  type DocumentBackground,
  type FontEntry,
  type ImageExportOptions,
  type ImageExportResult,
  type InkBrushConfig,
  type NativeController,
  type RuntimeState,
  type TextFormat,
  type TextSnapshot,
} from '@mostorm/axiom-react-native';
import {
  createDemoCreationAppearance,
  DEMO_APPEARANCE_RANGES,
  DEMO_BACKGROUND_MODES,
  DEMO_BOARD_ACTIONS,
  DEMO_BOARD_CHROME,
  DEMO_BOARD_ZOOM,
  DEMO_BRUSH_FAMILIES,
  DEMO_BRUSH_RANGES,
  DEMO_COMPACT_WIDTH,
  DEMO_CONNECTOR_MARKERS,
  DEMO_CONNECTOR_ROUTES,
  DEMO_DRAWING_PRESETS,
  DEMO_LINE_STYLES,
  DEMO_DOCK_ITEMS,
  DEMO_DRAWING_TOOLS,
  DEMO_ERASER_MODES,
  DEMO_FILL_MODES,
  DEMO_INSERT_ITEMS,
  DEMO_PAGE_TABS,
  DEMO_PAPER_BACKGROUNDS,
  DEMO_PRESSURE_SOURCES,
  DEMO_PRIMARY_TOOLS,
  DEMO_SELECTION_MODES,
  DEMO_SHAPES,
  demoBoardTitle,
  demoLineStyle,
  demoLineStylePatch,
  demoMinimapRequest,
  demoMinimapViewport,
  demoPanToPoint,
  describeDemoImage,
  positionDemoShapeToolbar,
  resolveDemoBrushChoices,
  resolveDemoBrushControls,
  resolveDemoSelectionToolbar,
  type DemoBrush,
  type DemoBrushRange,
  type DemoDockItem,
  type DemoDrawingPreset,
  type DemoPageTab,
} from '../api/demo-controls.mjs';

const isIOS = Platform.OS === 'ios';
const isWindows = Platform.OS === 'windows';
const windowsUiScale = isWindows ? 1.2 : 1;
// RNW lays out in device-independent units and applies the monitor DPI itself.
const ui = (size: number) => Math.round(size * windowsUiScale);
const tools = Object.fromEntries(DEMO_DRAWING_TOOLS.map(tool => [tool.id, tool]));
const board = Object.fromEntries(DEMO_BOARD_ACTIONS.map(action => [action.id, action.label]));
const shapes = Object.fromEntries([
  ...DEMO_SHAPES.map(shape => [shape.shapeCode, shape.label]),
  ...DEMO_INSERT_ITEMS.flatMap(({shapeCode, label}) => shapeCode === null ? [] : [[shapeCode, label]]),
]);
const shapeChoices = DEMO_SHAPES.filter(shape => shape.id !== 'sticky');
const dockLabels = Object.fromEntries(DEMO_DOCK_ITEMS.map(({id, label}) => [id, label]));

type Tool = Parameters<NativeController['selectTool']>[0];
type Shape = Parameters<NativeController['selectShape']>[0];
type SelectionMode = Parameters<NativeController['setSelectionMode']>[0];
type BrushConfig = Required<InkBrushConfig>;
type ImageMime = Parameters<NativeController['importImage']>[1];
type ImageReplaceTarget = NonNullable<Parameters<NativeController['replaceImage']>[2]>;
type SelectedImage = Awaited<ReturnType<NativeController['readSelectedImage']>>;
type ImageCrop = Awaited<ReturnType<NativeController['readCrop']>>;
type Selection = Awaited<ReturnType<NativeController['readSelection']>>;
type Table = Extract<Awaited<ReturnType<NativeController['table']['read']>>, {available: true}>;
type ConnectorStyle = Awaited<ReturnType<NativeController['readConnectorDefaults']>>;
type ShapeMenu = 'stroke' | 'routing' | 'fill' | 'text' | 'more';
type DockMenu = Exclude<DemoDockItem, 'hand' | 'ink' | 'text'> | 'map' | 'navigator';
type ExportFormat = NonNullable<ImageExportOptions['format']>;
const dockTop = 12;
const dockHeight = ui(46);
const footerHeight = ui(42);
const chromeGap = 8;

export interface DemoComment {
  id: string;
  title: string;
  point: readonly [number, number];
}

type DemoMinimap = Pick<ImageExportResult, 'width' | 'height' | 'bounds'> & {uri: string};

const selectionAction = {delete: 1, lock: 2, unlock: 3, order: 4, transform: 5, size: 6, group: 9, ungroup: 10};
const shapeMenuLabels: Record<ShapeMenu, string> = {stroke: '边框', routing: '路径与端点', fill: '填充', text: '文字', more: '更多'};

interface DemoImagePicker extends TurboModule {
  pickImage(): Promise<{base64: string; mime: ImageMime} | null>;
}

interface NativeDemoFiles extends DemoImagePicker {
  shareImage(filename: string, base64: string): Promise<void>;
}

export interface DemoFileHost {
  pickImage?(): Promise<{bytes: Uint8Array; mime: ImageMime} | null>;
  shareImage?(filename: string, bytes: Uint8Array): Promise<void>;
}

const nativeFiles = TurboModuleRegistry.get<NativeDemoFiles>('AxiomDemoFiles');
const nativePicker = nativeFiles ?? TurboModuleRegistry.get<DemoImagePicker>('AxiomDemoImagePicker');
const defaultFiles: DemoFileHost = {
  pickImage: nativePicker ? async () => {
    const image = await nativePicker.pickImage();
    return image && {bytes: decodeImageBytes(image.base64), mime: image.mime};
  } : undefined,
  shareImage: nativeFiles ? (filename, bytes) => nativeFiles.shareImage(filename, encodeImageBytes(bytes)) : undefined,
};

interface S65PreviewHost {
  available: boolean;
  configure(canvasTag: number, enabled: boolean, width: number, argb: number): void;
}

const s65PreviewHost = Platform.OS === 'android'
  ? NativeModules.AxiomXbhInkPreview as S65PreviewHost | undefined
  : undefined;
const s65Preview = s65PreviewHost?.available && typeof s65PreviewHost.configure === 'function'
  ? s65PreviewHost
  : undefined;
const s65PreviewBlue = 0x7a0866ff;

const base64Alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';

function decodeImageBytes(base64: string): Uint8Array {
  const padding = base64.endsWith('==') ? 2 : base64.endsWith('=') ? 1 : 0;
  const bytes = new Uint8Array(base64.length / 4 * 3 - padding);
  for (let source = 0, target = 0; target < bytes.length; source += 4) {
    const a = base64Alphabet.indexOf(base64[source]);
    const b = base64Alphabet.indexOf(base64[source + 1]);
    const c = base64Alphabet.indexOf(base64[source + 2]);
    const d = base64Alphabet.indexOf(base64[source + 3]);
    bytes[target++] = (a << 2) | (b >> 4);
    if (target < bytes.length) bytes[target++] = (b << 4) | (c >> 2);
    if (target < bytes.length) bytes[target++] = (c << 6) | d;
  }
  return bytes;
}

function encodeImageBytes(bytes: Uint8Array): string {
  const chunks: string[] = [];
  for (let offset = 0; offset < bytes.length; offset += 12288) {
    let chunk = '';
    for (let i = offset; i < Math.min(offset + 12288, bytes.length); i += 3) {
      const a = bytes[i], b = bytes[i + 1] ?? 0, c = bytes[i + 2] ?? 0;
      chunk += base64Alphabet[a >> 2] + base64Alphabet[((a & 3) << 4) | (b >> 4)]
        + (i + 1 < bytes.length ? base64Alphabet[((b & 15) << 2) | (c >> 6)] : '=')
        + (i + 2 < bytes.length ? base64Alphabet[c & 63] : '=');
    }
    chunks.push(chunk);
  }
  return chunks.join('');
}

function projectionText(projection: number[]) {
  const chunks: string[] = [];
  for (let i = 0; i < projection.length; i += 4096) {
    chunks.push(String.fromCharCode(...projection.slice(i, i + 4096)));
  }
  return chunks.join('');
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

function DemoButton({label, accessibilityLabel = label, active, disabled, primary, truncate, onPress}: {
  label: string;
  accessibilityLabel?: string;
  active?: boolean;
  disabled?: boolean;
  primary?: boolean;
  truncate?: boolean;
  onPress?: () => void;
}) {
  const [hovered, setHovered] = useState(false);
  const [focused, setFocused] = useState(false);
  return (
    <Pressable
      accessibilityRole="button"
      accessibilityLabel={accessibilityLabel}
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
        truncate && styles.truncateButton,
        focused && styles.buttonFocus,
        disabled && styles.disabled,
      ]}>
      <Text numberOfLines={truncate ? 1 : undefined}
        style={[styles.text, active && styles.activeText, primary && styles.primaryText]}>{label}</Text>
    </Pressable>
  );
}

function Field({label, children}: {label: string; children: ReactNode}) {
  return <View style={styles.wrappingGroup}><Text style={styles.text}>{label}</Text>{children}</View>;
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

function RangeField({range, value, onCommit, disabled, inputMax}: {
  range: readonly [string, number, number, number];
  value: number;
  onCommit: (value: number) => void;
  disabled?: boolean;
  inputMax?: number;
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
          if (text && Number.isFinite(number)) commit(Math.max(min, Math.min(inputMax ?? max, rounded(number))));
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
  const patternColor = hexColor(draft.patternColor)
    + Math.round(draft.patternColor[3] * 255).toString(16).padStart(2, '0');
  const changeMode = (mode: DocumentBackground['mode']) => {
    const preset = mode === 'parchment' || mode === 'notebook' ? DEMO_PAPER_BACKGROUNDS[mode] : undefined;
    setDraft(previous => preset ? {
      mode, color: parseColor(preset.color, 1), patternColor: parseColor(preset.patternColor, preset.opacity),
    } : {...previous, mode});
  };
  return (
    <DemoDialog title="画板背景" onClose={saving ? () => {} : onCancel}>
      <Text style={styles.text}>背景样式</Text>
      <View style={styles.wrappingGroup}>
        {DEMO_BACKGROUND_MODES.map(mode => (
          <DemoButton key={mode.id} label={mode.label} active={mode.id === draft.mode}
            onPress={() => changeMode(mode.id)} />
        ))}
      </View>
      <ColorField label="底色" value={draft.color} onCommit={value => changeColor('color', value)} />
      <ColorField label="点线颜色" value={draft.patternColor} onCommit={value => changeColor('patternColor', value)} />
      <View style={[styles.backgroundPreview, {backgroundColor: hexColor(draft.color)}]}>
        {draft.mode === 'parchment' && (
          <View style={[styles.paperSwatch, {backgroundColor: patternColor}]} />
        )}
        {draft.mode !== 'plain' && draft.mode !== 'parchment' && Array.from({length: 6}, (_, row) => (
          <View key={row} style={[styles.patternRow, draft.mode !== 'dots' && {borderBottomWidth: 1, borderColor: patternColor}]}>
            {draft.mode !== 'notebook' && Array.from({length: 30}, (_, column) => (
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
    </DemoDialog>
  );
}

function DemoDialog({title, onClose, children}: {title: string; onClose: () => void; children: ReactNode}) {
  const {width, height} = useWindowDimensions();
  const panel = (
    <View style={[styles.panel, styles.dialog, styles.propertyDialog, isWindows && styles.windowsDialog]}>
      <Text style={styles.dialogTitle}>{title}</Text>
      <ScrollView style={styles.dialogScroll} contentContainerStyle={styles.dialogContent} keyboardShouldPersistTaps="handled">
        {children}
      </ScrollView>
    </View>
  );
  return (
    <Modal transparent={!isWindows} visible onRequestClose={onClose}>
      {isWindows ? (
        <View style={{width: Math.min(width, ui(520)), height: Math.min(height, ui(450))}}>{panel}</View>
      ) : (
        <KeyboardAvoidingView behavior={isIOS ? 'padding' : undefined} style={styles.dialogBackdrop}>{panel}</KeyboardAvoidingView>
      )}
    </Modal>
  );
}

function NumberField({label, value, onCommit}: {label: string; value: number; onCommit: (value: number) => void}) {
  return (
    <Field label={label}>
      <ValueInput label={label} numeric value={String(Number(value.toFixed(2)))} onCommit={value => {
        if (value && Number.isFinite(Number(value))) onCommit(Number(value));
      }} />
    </Field>
  );
}

type FormatPatch = TextFormat | (() => TextFormat);

function TextFields({value, fonts, onFormat, cell}: {
  value: TextFormat;
  fonts: FontEntry[];
  onFormat: (patch: FormatPatch) => void;
  cell?: boolean;
}) {
  return (
    <>
      <Text style={styles.text}>字体</Text>
      <View style={styles.wrappingGroup}>
        {fonts.map(font => (
          <DemoButton key={font.id} label={font.family === 'Excalifont' && font.fallback ? 'Excalifont + 小赖' : font.family}
            active={font.id === value.font}
            onPress={() => onFormat({font: font.id})} />
        ))}
      </View>
      <View style={styles.wrappingGroup}>
        <NumberField label="字号" value={value.fontSize ?? 16} onCommit={fontSize => onFormat({fontSize})} />
        <ColorField label="文字颜色" value={value.color ?? [0, 0, 0, 1]}
          onCommit={color => onFormat(() => ({color: parseColor(color, value.color?.[3] ?? 1)}))} />
      </View>
      <View style={styles.wrappingGroup}>
        {(['bold', 'italic', 'underline', 'strikethrough', 'bulleted'] as const).slice(0, cell ? 1 : undefined).map((field, index) => (
          <DemoButton key={field} label={['粗体', '斜体', '下划线', '删除线', '项目符号'][index]} active={value[field]}
            onPress={() => onFormat({[field]: !value[field]})} />
        ))}
      </View>
      <Field label="对齐">
        {([1, 2, 3] as const).map((alignment, index) => (
          <DemoButton key={alignment} label={['左', '中', '右'][index]} active={value.alignment === alignment}
            onPress={() => onFormat({alignment})} />
        ))}
      </Field>
    </>
  );
}

function TableFields({table, controller, apply}: {
  table: Table;
  controller: NativeController['table'];
  apply: (action: () => Promise<unknown>) => void;
}) {
  const {objectId, rowId, columnId, generation, rows, columns, grid} = table;
  const target = {objectId, rowId, columnId, generation};
  const position = {objectId, generation};
  const row = rows.findIndex(value => value.id === rowId);
  const column = columns.findIndex(value => value.id === columnId);
  const cell = table.cells[row * columns.length + column];
  if (row < 0 || column < 0 || !cell) return null;
  return (
    <>
      <Text style={styles.text}>第 {row + 1} 行 · 第 {column + 1} 列</Text>
      <View style={styles.wrappingGroup}>
        <DemoButton label="上一格" onPress={() => apply(() => controller.navigate(-1))} />
        <DemoButton label="下一格" onPress={() => apply(() => controller.navigate(1))} />
        <DemoButton label="删除行" disabled={rows.length <= 1} onPress={() => apply(() => controller.removeRow(target))} />
        <DemoButton label="删除列" disabled={columns.length <= 1} onPress={() => apply(() => controller.removeColumn(target))} />
      </View>
      <View style={styles.wrappingGroup}>
        <NumberField label="行高" value={rows[row].size} onCommit={size => apply(() => controller.setRowHeight({...target, size}))} />
        <NumberField label="列宽" value={columns[column].size} onCommit={size => apply(() => controller.setColumnWidth({...target, size}))} />
        <ColorField label="单元格底色" value={cell.fill}
          onCommit={color => apply(() => controller.setCellStyle({...target, fill: parseColor(color, cell.fill[3])}))} />
      </View>
      <View style={styles.wrappingGroup}>
        <ColorField label="网格颜色" value={grid.color}
          onCommit={color => apply(() => controller.setGridStyle({...position, color: parseColor(color, grid.color[3])}))} />
        <NumberField label="网格线宽" value={grid.width} onCommit={width => apply(() => controller.setGridStyle({...position, width}))} />
      </View>
    </>
  );
}

function ConnectorFields({value, setRouting, setMarker}: {
  value: ConnectorStyle;
  setRouting: (routing: ConnectorStyle['routing']) => void;
  setMarker: (side: 'startMarker' | 'endMarker', marker: ConnectorStyle['startMarker']) => void;
}) {
  return (
    <>
      <Field label="路径">
        {DEMO_CONNECTOR_ROUTES.map(route => <DemoButton key={route.id} label={route.label}
          active={value.routing === route.id} onPress={() => setRouting(route.id)} />)}
      </Field>
      {(['startMarker', 'endMarker'] as const).map(side => (
        <Field key={side} label={side === 'startMarker' ? '起点' : '终点'}>
          {DEMO_CONNECTOR_MARKERS.map(marker => <DemoButton key={marker.id} label={marker.label}
            active={value[side] === marker.id} onPress={() => setMarker(side, marker.id)} />)}
        </Field>
      ))}
    </>
  );
}

function TextEditDialog({snapshot, fonts, onFormat, onApply, onCancel}: {
  snapshot: TextSnapshot;
  fonts: FontEntry[];
  onFormat: (patch: FormatPatch) => void;
  onApply: (text: string) => void;
  onCancel: () => void;
}) {
  const [draft, setDraft] = useState(() => projectionText(snapshot.projection));
  const [format, showFormat] = useState(false);
  const cell = !/^0+$/.test(snapshot.token.row);
  return (
    <DemoDialog title="编辑文字" onClose={onCancel}>
      <TextInput
        accessibilityLabel="画板文字"
        autoFocus
        multiline
        maxLength={65536}
        value={draft}
        onChangeText={setDraft}
        style={styles.textEditor}
      />
      {format && (!cell || draft.length > 0) && <TextFields cell={cell} value={snapshot.format} fonts={fonts} onFormat={onFormat} />}
      <View style={styles.dialogActions}>
        {(!cell || draft.length > 0) &&
          <DemoButton label="文字样式" active={format} onPress={() => showFormat(!format)} />}
        <DemoButton label="取消" onPress={onCancel} />
        <DemoButton label="完成" primary onPress={() => onApply(draft)} />
      </View>
    </DemoDialog>
  );
}

function ExportDialog({onClose, onExport}: {
  onClose: () => void;
  onExport: (options: ImageExportOptions) => Promise<void>;
}) {
  const [format, setFormat] = useState<ExportFormat>('png');
  const [transparent, setTransparent] = useState(false);
  const [includePattern, setIncludePattern] = useState(true);
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const exportBoard = async () => {
    setBusy(true);
    setError('');
    try {
      await onExport({format, background: format === 'png' && transparent ? 'transparent' : 'document', includePattern});
      onClose();
    } catch (error) {
      setError(errorMessage(error));
      setBusy(false);
    }
  };
  return (
    <DemoDialog title="导出画板图片" onClose={busy ? () => {} : onClose}>
      <Field label="格式">
        {(['png', 'jpg', 'jpeg'] as const).map(choice => (
          <DemoButton key={choice} label={choice.toUpperCase()} active={format === choice}
            disabled={busy} onPress={() => setFormat(choice)} />
        ))}
      </Field>
      <View style={styles.wrappingGroup}>
        <DemoButton label="透明背景" active={format === 'png' && transparent} disabled={busy || format !== 'png'}
          onPress={() => setTransparent(!transparent)} />
        <DemoButton label="包括背景图案" active={includePattern} disabled={busy || (format === 'png' && transparent)}
          onPress={() => setIncludePattern(!includePattern)} />
      </View>
      <Text style={styles.hint}>导出整个画板内容，可通过系统分享或存储到文件。</Text>
      {error ? <Text style={styles.errorText}>{error}</Text> : null}
      <View style={styles.dialogActions}>
        <DemoButton label="取消" disabled={busy} onPress={onClose} />
        <DemoButton label="导出图片" primary disabled={busy} onPress={() => {void exportBoard();}} />
      </View>
    </DemoDialog>
  );
}

function SelectionToolbar({selection, camera, width, height, topInset, bottomInset, menus, editsObjectText, onOpen, children}: {
  selection: Selection;
  camera: RuntimeState['camera'];
  width: number;
  height: number;
  topInset: number;
  bottomInset: number;
  menus: ShapeMenu[];
  editsObjectText: boolean;
  onOpen: (menu: ShapeMenu) => void;
  children?: ReactNode;
}) {
  const [size, setSize] = useState<[number, number]>();
  const {scale, x, y} = camera;
  const position = !isWindows && selection.bounds && size && positionDemoShapeToolbar(
    selection.bounds, [scale, 0, 0, scale, x, y], [8, topInset, width - 8, height - bottomInset], size,
  );
  const visible = isWindows || Boolean(position);
  const controls = (
    <>
      {children}
      {menus.map(menu => (
        <DemoButton key={menu} label={menu === 'text' && editsObjectText ? '编辑文字' : shapeMenuLabels[menu]}
          onPress={() => onOpen(menu)} />
      ))}
    </>
  );
  return (
    <View
      testID="shape-toolbar"
      accessibilityElementsHidden={!visible}
      pointerEvents={visible ? 'auto' : 'none'}
      onLayout={({nativeEvent: {layout}}) => setSize([layout.width, layout.height])}
      style={[styles.shapeToolbar, {maxWidth: Math.max(0,width-16)}, isWindows ? [styles.windowsContextDock, {bottom: bottomInset}]
        : position ? {top: position.y, left: position.x} : {opacity: 0, top: 0, left: 0}]}>
      {isWindows ? <ScrollView horizontal contentContainerStyle={styles.dockContent}>{controls}</ScrollView> : controls}
    </View>
  );
}

function ShapeFields({menu, appearance, change}: {
  menu: ShapeMenu;
  appearance: AppearanceSnapshot;
  change: (patch: AppearancePatch | ((values: AppearanceValues) => AppearancePatch)) => void;
}) {
  const {values} = appearance;
  if (menu === 'stroke') {
    const lineStyle = demoLineStyle(values);
    return (
      <>
        <View style={styles.wrappingGroup}>
          <DemoButton label="描边" active={values.strokeEnabled} onPress={() => change({strokeEnabled: !values.strokeEnabled})} />
          <ColorField label="颜色" value={values.stroke}
            onCommit={color => change(({stroke}) => ({stroke: parseColor(color, stroke[3]), strokeEnabled: true}))} />
          <NumberField label={DEMO_APPEARANCE_RANGES.strokeWidth[0]} value={values.strokeWidth}
            onCommit={strokeWidth => change({strokeWidth, strokeEnabled: true})} />
        </View>
        <Field label="线型">
          {DEMO_LINE_STYLES.map(option => (
            <DemoButton key={option.id} label={option.label} active={lineStyle === option.id}
              onPress={() => change(({strokeWidth}) => ({...demoLineStylePatch(option.id, strokeWidth), strokeEnabled: true}))} />
          ))}
        </Field>
        <RangeField range={DEMO_APPEARANCE_RANGES.roughness} value={values.enabled ? values.roughness : 0}
          onCommit={roughness => change({enabled: roughness > 0, roughness})} />
        <RangeField range={DEMO_APPEARANCE_RANGES.opacity} value={values.opacity}
          onCommit={opacity => change({opacity})} />
      </>
    );
  }
  if (menu === 'fill') {
    return (
      <>
        <View style={styles.wrappingGroup}>
          {DEMO_FILL_MODES.map(mode => (
            <DemoButton key={mode.id} label={mode.label} active={values.fillKind === mode.id}
              onPress={() => change({fillKind: mode.id})} />
          ))}
        </View>
        <ColorField label="填充色" value={values.fill} disabled={values.fillKind === 'none'}
          onCommit={color => change(({fill}) => ({fill: parseColor(color, fill[3])}))} />
        {(values.fillKind === 'hachure' || values.fillKind === 'crosshatch') && (
          <View style={styles.wrappingGroup}>
            <NumberField label={DEMO_APPEARANCE_RANGES.gap[0]} value={values.gap} onCommit={gap => change({gap})} />
            <NumberField label={DEMO_APPEARANCE_RANGES.hatchWidth[0]} value={values.hatchWidth} onCommit={hatchWidth => change({hatchWidth})} />
            <NumberField label={DEMO_APPEARANCE_RANGES.angle[0]} value={values.angle} onCommit={angle => change({angle})} />
          </View>
        )}
      </>
    );
  }
  if (menu !== 'more') return null;
  return (
    <>
      <View style={styles.wrappingGroup}>
        <DemoButton label="手绘" active={values.enabled} onPress={() => change({enabled: !values.enabled})} />
        <RangeField range={DEMO_APPEARANCE_RANGES.roughness} value={values.roughness}
          onCommit={roughness => change({enabled: true, roughness})} />
        <RangeField range={DEMO_APPEARANCE_RANGES.opacity} value={values.opacity} onCommit={opacity => change({opacity})} />
      </View>
      {appearance.radiusEligible.length > 0 && (
        <NumberField label="圆角" value={values.cornerRadius} onCommit={cornerRadius => change({cornerRadius})} />
      )}
    </>
  );
}

type OpenDemoBoard = (current?: NativeController) => Promise<NativeController>;
type PrepareDemoBoard = (controller: NativeController) => Promise<void>;
export type ReplaceDemoBoard = (open: OpenDemoBoard, prepare?: PrepareDemoBoard) => Promise<void>;
type BoardStartup = {
  preset?: DemoDrawingPreset;
  prepare?: PrepareDemoBoard;
  resolve: () => void;
  reject: (error: unknown) => void;
};
type DemoBoardSession = {controller: NativeController; name: string; startup: BoardStartup};

const openDefaultBoard: OpenDemoBoard = () => createNativeController({permission: 'localSingleUser'});

async function waitForDemoSurface(controller: NativeController) {
  const deadline = Date.now() + 15000;
  while (Date.now() < deadline) {
    try {
      if ((await controller.readState()).surface.available) return;
    } catch (error) {
      if (!(error instanceof Error) || !('code' in error) || error.code !== 'NOT_ATTACHED') throw error;
    }
    await new Promise<void>(resolve => setTimeout(resolve, 50));
  }
  throw new Error('画板初始化超时');
}

async function checkDemoBoardIdle(controller: NativeController) {
  const state = await controller.readState();
  if (state.activeContacts || state.text.phase || state.pending?.intents.length || (await controller.readCrop()).active)
    throw new Error('请先完成画板上的手势或编辑');
}

export function AxiomDemoBoards({files, openBoard = openDefaultBoard, onOpenDiagnostics}: {
  files?: DemoFileHost;
  openBoard?: OpenDemoBoard;
  onOpenDiagnostics?: (controller: NativeController, replace: ReplaceDemoBoard) => void;
}) {
  const [boards, setBoards] = useState<DemoBoardSession[]>([]);
  const [current, setCurrent] = useState<DemoBoardSession>();
  const [staging, setStaging] = useState<DemoBoardSession>();
  const [error, setError] = useState('');
  const alive = useRef(false);
  const busy = useRef(false);
  const owned = useRef(new Set<NativeController>()).current;
  const active = useRef<DemoBoardSession | undefined>(undefined);

  async function stage(open: OpenDemoBoard, preset?: DemoDrawingPreset, prepare?: PrepareDemoBoard, replace = false) {
    if (busy.current) throw new Error('画板正在初始化，请稍候');
    busy.current = true;
    const previous = active.current;
    let candidate: NativeController | undefined;
    let timeout: ReturnType<typeof setTimeout> | undefined;
    try {
      if (previous) await checkDemoBoardIdle(previous.controller);
      candidate = await open(previous?.controller);
      owned.add(candidate);
      if (!alive.current) throw new Error('画板已关闭');
      let startup!: BoardStartup;
      const ready = new Promise<void>((resolve, reject) => {
        startup = {preset, prepare, resolve, reject};
        timeout = setTimeout(() => reject(new Error('画板初始化超时')), 45000);
      });
      const next = {controller: candidate, name: '', startup};
      setStaging(next);
      await ready;
      if (!alive.current) throw new Error('画板已关闭');
      if (replace && previous) {
        await previous.controller.close();
        owned.delete(previous.controller);
      }
      setBoards(items => replace && previous ? items.map(board => board === previous ? next : board) : [...items, next]);
      active.current = next;
      setCurrent(next);
      setError('');
    } catch (cause) {
      if (candidate && owned.delete(candidate)) await candidate.close().catch(() => {});
      throw cause;
    } finally {
      if (timeout !== undefined) clearTimeout(timeout);
      busy.current = false;
      if (alive.current) setStaging(undefined);
    }
  }

  useEffect(() => {
    alive.current = true;
    void stage(openBoard, 'standard').catch(cause => {if (alive.current) setError(errorMessage(cause));});
    return () => {
      alive.current = false;
      for (const controller of owned) void controller.close().catch(console.error);
      owned.clear();
    };
  // One owner for the lifetime of the host. New board requests use the current factory.
  // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const replace: ReplaceDemoBoard = (open, prepare) => stage(open, undefined, prepare, true);
  const switchTo = async (next: DemoBoardSession) => {
    if (busy.current || !boards.includes(next)) throw new Error('画板暂不可切换');
    if (active.current === next) return;
    if (active.current) await checkDemoBoardIdle(active.current.controller);
    active.current = next;
    setCurrent(next);
    setError('');
  };
  return <View style={styles.root}>
    {[...boards, ...(staging && !boards.includes(staging) ? [staging] : [])].map(entry => {
      const visible = entry === current;
      const surfaceEnabled = entry === staging || visible && !(isWindows && staging);
      return <View key={entry.controller.sessionToken} accessibilityElementsHidden={!visible}
        importantForAccessibility={visible ? 'auto' : 'no-hide-descendants'}
        pointerEvents={visible && !staging ? 'auto' : 'none'}
        style={[StyleSheet.absoluteFill, !visible && {opacity: 0}]}>
        <AxiomDemo controller={entry.controller} files={files} error={visible ? error : ''} setError={setError}
          surfaceEnabled={surfaceEnabled} startup={entry.startup}
          onNameChange={name => {entry.name = name;}}
          onCreateBoard={preset => stage(openBoard, preset)}
          switchBoards={() => boards.map(board => ({
            key: board.controller.sessionToken, name: board.name, current: board === current,
            select: () => switchTo(board),
          }))}
          onOpenDiagnostics={onOpenDiagnostics ? () => onOpenDiagnostics(entry.controller, replace) : undefined} />
      </View>;
    })}
    {!current && <Status text="正在创建会话…" error={error} />}
  </View>;
}

export default function App({files}: {files?: DemoFileHost} = {}) {
  const Root = isIOS ? SafeAreaView : View;
  const extendsBehindStatusBar = Platform.OS === 'android' && Number(Platform.Version) >= 35;
  return <Root style={[styles.root, extendsBehindStatusBar && {paddingTop: StatusBar.currentHeight ?? 0}]}>
    <AxiomDemoBoards files={files} />
  </Root>;
}

function DrawingPresetDialog({create, initial, apply, onClose}: {
  create: boolean;
  initial: DemoDrawingPreset;
  apply: (preset: DemoDrawingPreset) => Promise<void>;
  onClose: () => void;
}) {
  const [sketch, setSketch] = useState(initial !== 'standard');
  const [palette, setPalette] = useState<'warm' | 'blackWhite'>(initial === 'blackWhite' ? 'blackWhite' : 'warm');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const confirm = () => {
    if (busy) return;
    setBusy(true);
    setError('');
    void apply(sketch ? palette : 'standard').then(onClose, cause => {
      setBusy(false);
      setError(errorMessage(cause));
    });
  };
  return <DemoDialog title={create ? DEMO_BOARD_CHROME.create : DEMO_BOARD_CHROME.defaults}
    onClose={() => {if (!busy) onClose();}}>
    <Field label="绘图风格">
      <DemoButton label={DEMO_DRAWING_PRESETS.standard} active={!sketch} disabled={busy} onPress={() => setSketch(false)} />
      <DemoButton label={DEMO_DRAWING_PRESETS.sketch} active={sketch} disabled={busy} onPress={() => setSketch(true)} />
    </Field>
    {sketch && <Field label="色调">
      {(['warm', 'blackWhite'] as const).map(value => <DemoButton key={value} label={DEMO_DRAWING_PRESETS[value]}
        active={palette === value} disabled={busy} onPress={() => setPalette(value)} />)}
    </Field>}
    {error && <Text accessibilityLiveRegion="polite" style={styles.hint}>{error}</Text>}
    <DemoButton label={busy ? '正在准备…' : create ? '创建' : '应用'} primary disabled={busy} onPress={confirm} />
  </DemoDialog>;
}

type BoardChoice = {key: string; name: string; current: boolean; select: () => Promise<void>};

export function AxiomDemo({controller, files = defaultFiles, error, setError, onOpenDiagnostics, comments = [],
  surfaceEnabled = true, startup, onCreateBoard, onNameChange, switchBoards}: {
  controller: NativeController;
  files?: DemoFileHost;
  error: string;
  setError: (error: string) => void;
  onOpenDiagnostics?: () => void;
  comments?: readonly DemoComment[];
  surfaceEnabled?: boolean;
  startup?: BoardStartup;
  onCreateBoard?: (preset: DemoDrawingPreset) => Promise<void>;
  onNameChange?: (name: string) => void;
  switchBoards?: () => BoardChoice[];
}) {
  const shareImage = files.shareImage;
  const [compact, setCompact] = useState(true);
  const [dockMenu, setDockMenu] = useState<DockMenu>();
  const [boardName, setBoardName] = useState('');
  const [drawingPreset, setDrawingPreset] = useState<DemoDrawingPreset>(startup?.preset ?? 'standard');
  const [presetDialog, setPresetDialog] = useState<'create' | 'defaults'>();
  const [switchDialog, setSwitchDialog] = useState<BoardChoice[]>();
  const prepared = useRef(false);
  const [renaming, setRenaming] = useState(false);
  const nameDraft = useRef('');
  const [pageTab, setPageTab] = useState<DemoPageTab>('pages');
  const [boardSummary, setBoardSummary] = useState<{key: string; value: BoardOverview}>();
  const [mapFrame, setMapFrame] = useState<{key: string; image: DemoMinimap | null}>();
  const [state, setState] = useState<RuntimeState>();
  const [viewMounted, setViewMounted] = useState(true);
  const [s65PreviewEnabled, setS65PreviewEnabled] = useState(false);
  const canvasRef = useRef<React.ComponentRef<typeof AxiomCanvasView>>(null);
  const [importing, setImporting] = useState(false);
  const [brushes, setBrushes] = useState<readonly DemoBrush[]>([]);
  const [brush, setBrush] = useState<BrushConfig | null>(null);
  const [preferredShape, setPreferredShape] = useState<Shape>('rectangle');
  const [background, setBackground] = useState<DocumentBackground>();
  const [exporting, setExporting] = useState(false);
  const [selectionContext, setSelectionContext] = useState<{key: string; selection: Selection; text: TextSnapshot}>();
  const [shapeMenu, setShapeMenu] = useState<{key: string; name: ShapeMenu}>();
  const [tableContext, setTableContext] = useState<{key: string; value: Table}>();
  const [connectorStyle, setConnectorStyle] = useState<{key: string; value: ConnectorStyle}>();
  const [editor, setEditor] = useState<TextSnapshot>();
  const [fonts, setFonts] = useState<FontEntry[]>([]);
  const [viewport, setViewport] = useState({width: 0, height: 0});
  const [clipboard, setClipboard] = useState<Uint8Array>();
  const [appearance, setAppearance] = useState<{key: string; value: AppearanceSnapshot}>();
  const [appearanceRefresh, setAppearanceRefresh] = useState(0);
  const [imageContext, setImageContext] = useState<{key: string; image: SelectedImage; crop?: ImageCrop}>();
  const [imageRefresh, setImageRefresh] = useState(0);
  const [creationAppearance] = useState(() => createDemoCreationAppearance(controller.appearance));
  const actions = useRef(Promise.resolve());
  const imageImportInProgress = useRef(false);

  useEffect(() => {
    if (!surfaceEnabled || !viewMounted) {
      // A retained board's last snapshot belongs to its former surface.
      // Wait for the new attachment before issuing reads or enabling tools.
      setState(undefined);
      return;
    }
    return controller.subscribeState(setState);
  }, [controller, surfaceEnabled, viewMounted]);
  useEffect(() => {
    if (!startup || prepared.current || !surfaceEnabled) return;
    prepared.current = true;
    void (async () => {
      await waitForDemoSurface(controller);
      if (startup.preset) await creationAppearance.applyPreset(startup.preset, controller.text);
      await startup.prepare?.(controller);
    })().then(startup.resolve, startup.reject);
  }, [controller, creationAppearance, startup, surfaceEnabled]);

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

  const ready = surfaceEnabled && viewMounted && state?.surface.available === true;
  const creating = state?.creationMode === true;
  const tool = state?.tool ?? tools.ink.toolCode;
  const ink = !creating && tool === tools.ink.toolCode;
  const selecting = !creating && tool === tools.select.toolCode;
  const erasing = !creating && tool === tools.partialEraser.toolCode;
  const shapeOptions = creating && shapeChoices.some(shape => shape.shapeCode === state.shape);
  const eraser = state?.eraserMode === 1 ? 'objectEraser' : 'partialEraser';
  const selectedCount = state?.selected.length ?? 0;
  const selectionMode = DEMO_SELECTION_MODES[state?.selectionMode ?? 0]?.id;
  const viewBasis = state ? [state.target.viewEpoch, state.target.attachmentEpoch].join(':') : '';
  const appearanceKey = ready && state && (creating || (selecting && selectedCount > 0))
    ? (creating ? `shape:${state.shape}:${viewBasis}`
      : `selection:${state.selectionRevision}:${state.generation}:${viewBasis}:${state.text.phase}`)
    : undefined;
  const activeContacts = state?.activeContacts;
  const boardKey = state ? [state.documentId, state.target.runtimeEpoch, state.generation].join(':') : '';
  const overview = boardSummary?.key === boardKey ? boardSummary.value : undefined;
  const minimap = mapFrame?.key === boardKey ? mapFrame.image : undefined;
  const wantsOverview = dockMenu === 'map' || (dockMenu === 'navigator' && pageTab === 'sections');
  const presentedGeneration = state?.lastCommit.presentedGeneration;
  const generation = state?.generation;
  const mapOpen = dockMenu === 'map';
  const editingGesture = Boolean(activeContacts || state?.pending?.intents.length);
  useEffect(() => {
    if (!wantsOverview || !ready || !generation || editingGesture || overview) return;
    let current = true;
    void controller.readBoardOverview().then(value => {
      if (current && value.available && value.generation === generation)
        setBoardSummary({key: boardKey, value});
    }).catch(error => { if (current) setError(errorMessage(error)); });
    return () => { current = false; };
  }, [controller, wantsOverview, ready, boardKey, generation, presentedGeneration, editingGesture, overview, setError]);
  useEffect(() => {
    if (!mapOpen || !ready || editingGesture || !overview || minimap !== undefined) return;
    const options = demoMinimapRequest(overview.bounds, overview.generation);
    if (!options) return;
    let current = true;
    void controller.exportImage(options).then(({width, height, bounds, bytes, mimeType}) => {
      if (current) setMapFrame({key: boardKey, image: {width, height, bounds, uri: `data:${mimeType};base64,${encodeImageBytes(bytes)}`}});
    }).catch(() => { if (current) setMapFrame({key: boardKey, image: null}); });
    return () => { current = false; };
  }, [controller, mapOpen, ready, editingGesture, boardKey, overview, minimap]);
  const selectionKey = ready && selecting && state
    ? appearanceKey ?? `scope:${viewBasis}:${state.selectionRevision}:${state.generation}`
    : undefined;
  const shapeTargetKey = selectionKey && state
    ? [state.primary, state.selectionRevision, isWindows ? state.target.runtimeEpoch : state.target.attachmentEpoch].join(':') : undefined;
  const textSession = ready && state?.text.phase ? state.text.session : undefined;
  const inspected = selectionKey && selectionContext?.selection.primary === state?.primary &&
    selectionContext?.selection.selectionRevision === state?.selectionRevision ? selectionContext : undefined;
  const selection = inspected?.selection;
  const imageKey = selection?.kind === 2 && selection.count === 1 && state
    ? `${state.primary}:${state.selectionRevision}:${state.generation}:${state.target.attachmentEpoch}`
    : undefined;
  const floatingKind = selection ? resolveDemoSelectionToolbar(selection) : null;
  const can = (action: keyof typeof selectionAction) => selection?.actions[selectionAction[action]]?.available === true;
  const hasShapeText = floatingKind === 'shape' && inspected?.text.hasText &&
    inspected.text.formatObject === selection?.primary;
  const editsObjectText = floatingKind === 'sticky' || floatingKind === 'text';
  const tableKey = selection?.kind === 11 && state
    ? [selectionKey, state.table.rowId, state.table.columnId].join(':') : undefined;
  const table = tableContext?.key === tableKey ? tableContext?.value : undefined;
  const tableRow = table?.rows.findIndex(row => row.id === table.rowId) ?? -1;
  const tableColumn = table?.columns.findIndex(column => column.id === table.columnId) ?? -1;
  const selectedCell = table && tableRow >= 0 && tableColumn >= 0
    ? table.cells[tableRow * table.columns.length + tableColumn] : undefined;
  const tableTarget = table && {objectId: table.objectId, generation: table.generation};
  const cellTarget = table && tableTarget && {...tableTarget, rowId: table.rowId, columnId: table.columnId};
  const connectorTool = ready && creating && (state.shape === 3 || state.shape === 4);
  const connectorKey = connectorTool ? 'creation:' + state.shape
    : selection?.kind === 7 && can('transform') ? selectionKey : undefined;
  const connectors = connectorStyle?.key === connectorKey ? connectorStyle?.value : undefined;
  const selectedImage = imageKey && imageContext?.key === imageKey ? imageContext.image : undefined;
  const crop = imageKey && imageContext?.key === imageKey && imageContext.crop?.active ? imageContext.crop : undefined;

  useEffect(() => {
    if (!ready) return;
    let active = true;
    void controller.text.fonts().then(catalog => {if (active) setFonts(catalog.entries);})
      .catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [controller, ready, setError]);

  useEffect(() => {
    if (!selectionKey) return;
    let active = true;
    void Promise.all([controller.readSelection(), controller.text.read()]).then(([selection, text]) => {
      if (active) setSelectionContext({key: selectionKey, selection, text});
    }).catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [selectionKey, appearanceRefresh, controller, setError]);

  useEffect(() => {
    if (!tableKey) return;
    let active = true;
    void controller.table.read().then(value => {
      if (active && value.available) setTableContext({key: tableKey, value});
    }).catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [tableKey, appearanceRefresh, controller, setError]);

  useEffect(() => {
    if (!connectorKey) return;
    let active = true;
    const read = connectorTool ? controller.readConnectorDefaults : controller.readConnector;
    void read().then(value => {
      if (active) setConnectorStyle({key: connectorKey, value});
    }).catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [connectorKey, appearanceRefresh, connectorTool, controller, setError]);

  useEffect(() => {
    if (!textSession) {
      setEditor(undefined);
      return;
    }
    let active = true;
    void controller.text.read().then(snapshot => {
      if (active && snapshot.phase && snapshot.token.session === textSession) setEditor(snapshot);
    }).catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [controller, textSession, setError]);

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
  const toggleDock = (menu: DockMenu, activate?: () => void) => {
    setDockMenu(open => open === menu ? undefined : menu);
    activate?.();
  };
  const choose = (action: () => void) => {
    setDockMenu(undefined);
    action();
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
  const focusPoint = (x: number, y: number) => run(async () => {
    const delta = demoPanToPoint(await controller.readState(), x, y);
    await controller.panBy(delta.x, delta.y);
  });
  const importImage = (target?: ImageReplaceTarget) => {
    const pickImage = files.pickImage;
    if (!pickImage || imageImportInProgress.current) return;
    imageImportInProgress.current = true;
    setImporting(true);
    run(async () => {
      try {
        const image = await pickImage();
        if (!image) return;
        if (target) await controller.replaceImage(image.bytes,image.mime,target);
        else await controller.importImage(image.bytes,image.mime);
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
  const actOnSelection = (action: () => Promise<unknown>, close = false) => run(async () => {
    const current = await controller.readSelection();
    if (!selection || current.primary !== selection.primary || current.selectionRevision !== selection.selectionRevision) {
      throw new Error('选中的对象已改变，请重新选择');
    }
    await action();
    if (close) setShapeMenu(undefined);
    setAppearanceRefresh(revision => revision + 1);
  });
  const editSelectedText = () => {
    if (selection) actOnSelection(() => controller.text.edit(selection.primary), true);
  };
  const downloadSelectedImage = () => {
    if (!shareImage || !selectedImage?.available) return;
    actOnSelection(async () => {
      const token = await controller.resources.token(selectedImage.content.resourceId);
      if (!token) throw new Error('原图资源不可用');
      const bytes = await controller.resources.readBytes(token);
      const file = describeDemoImage(bytes);
      if (!file) throw new Error('暂不支持下载此图片格式');
      await shareImage(file.filename, bytes);
    });
  };
  const changeConnector = (action: (target: {objectId?: string; generation?: string}) => Promise<unknown>) => {
    if (connectorTool) {
      run(async () => {
        const current = await controller.readState();
        if (!current.creationMode || current.shape !== state.shape) return;
        await action({});
        setAppearanceRefresh(revision => revision + 1);
      });
    } else if (selection) {
      actOnSelection(() => action({objectId: selection.primary, generation: selection.generation}));
    }
  };
  const formatSelectedText = (patch: FormatPatch) => actOnSelection(async () => {
    const text = await controller.text.read();
    if (text.phase || text.formatObject !== selection?.primary || !text.hasText) {
      throw new Error('文字编辑目标已改变');
    }
    await controller.text.format(typeof patch === 'function' ? patch() : patch);
  });
  const editText = (action: (snapshot: TextSnapshot) => Promise<unknown>) => run(async () => {
    const current = await controller.text.read();
    if (!editor || !current.phase || current.sequence !== editor.sequence ||
        JSON.stringify(current.token) !== JSON.stringify(editor.token)) {
      throw new Error('文字会话已改变，请重新打开');
    }
    try {
      await action(current);
    } finally {
      const next = await controller.text.read();
      setEditor(next.phase ? next : undefined);
    }
  });
  const finishText = (draft: string) => editText(async current => {
    if (draft !== projectionText(current.projection)) {
      await controller.text.replace(draft, [0, current.projection.length]);
    }
    if (!await controller.text.finish()) throw new Error('文字尚未提交，请重试');
  });
  const brushControls = resolveDemoBrushControls(brush);
  const brushField = (field: DemoBrushRange) => brush && (
    <RangeField key={field} range={DEMO_BRUSH_RANGES[field]} value={brush[field]} disabled={!ready}
      onCommit={value => changeBrush(() => ({[field]: value}))} />
  );
  const [radiusLabel, radiusMin, radiusMax, radiusStep] = DEMO_APPEARANCE_RANGES.cornerRadius;
  const toolName = creating
    ? shapes[state?.shape ?? -1]
    : erasing ? dockLabels.eraser : DEMO_DRAWING_TOOLS.find(choice => choice.toolCode === tool)?.label;
  const fillAvailable = style?.writable && (creating || style.fillEligible.length > 0);
  const strokeAvailable = style?.writable && (creating || style.strokeEligible.length > 0);
  const menus: ShapeMenu[] = [];
  if (strokeAvailable && floatingKind !== 'table') menus.push('stroke');
  if (connectors && floatingKind === 'connector') menus.push('routing');
  if (fillAvailable || (floatingKind === 'table' && table?.editable)) menus.push('fill');
  if ((can('transform') && (hasShapeText || editsObjectText)) || (table?.editable && selectedCell?.text)) menus.push('text');
  menus.push('more');
  const activeShapeMenu = shapeMenu && shapeMenu.key === shapeTargetKey && floatingKind && !textSession
    ? shapeMenu.name : undefined;
  const copy = (cut: boolean) => actOnSelection(async () => {
    const copied = await controller.copySelection();
    setClipboard(copied.bytes);
    if (cut) await controller.cutSelection(copied.stamp);
  }, true);
  const objectsSelected = Boolean(selection?.count);
  const roundInkPreview = ready && ink && brush?.family === DEMO_BRUSH_FAMILIES.round &&
    brush.opacity > 0 && brush.color[3] > 0 && !dockMenu && !activeShapeMenu &&
    !textSession && !crop && !background && !exporting && !importing && !renaming && !presetDialog && !switchDialog;
  // Leave the sides of the amber outline visible beneath the preview.
  const roundInkWidth = roundInkPreview ? brush.size * (state?.camera.scale ?? 1) * 0.66 : 0;
  useEffect(() => {
    if (!s65Preview || !surfaceEnabled) return;
    const canvasTag = viewMounted ? findNodeHandle(canvasRef.current) ?? 0 : 0;
    s65Preview.configure(canvasTag, s65PreviewEnabled, roundInkWidth, s65PreviewBlue);
  }, [surfaceEnabled, viewMounted, s65PreviewEnabled, roundInkWidth]);
  useEffect(() => () => s65Preview?.configure(0, false, 0, 0), []);
  const footerVisible = ready && !textSession && !crop && !activeContacts &&
    (objectsSelected || Boolean(clipboard || selection?.groupScope));
  const objectSize = can('size') && selection?.count === 1 && floatingKind !== 'image' && (
    <View style={styles.wrappingGroup}>
      <NumberField label="宽" value={selection.width}
        onCommit={width => actOnSelection(() => controller.resizeSelection(width, selection.height))} />
      <NumberField label="高" value={selection.height}
        onCommit={height => actOnSelection(() => controller.resizeSelection(selection.width, height))} />
    </View>
  );
  const objectActions = (
    <>
      {can('delete') && <DemoButton label="拷贝" onPress={() => copy(false)} />}
      {(can('delete') || clipboard) && (
        <DemoButton label="粘贴" disabled={!clipboard} onPress={() => {
          if (clipboard) run(() => controller.pasteObjects(clipboard));
        }} />
      )}
      {can('delete') && (
        <>
          <DemoButton label="复制副本" onPress={() => actOnSelection(() => controller.duplicateSelection(), true)} />
          <DemoButton label="剪切" onPress={() => copy(true)} />
        </>
      )}
      {can('order') && (
        <>
          <DemoButton label="置顶" onPress={() => actOnSelection(() => controller.orderSelection(true), true)} />
          <DemoButton label="置底" onPress={() => actOnSelection(() => controller.orderSelection(false), true)} />
        </>
      )}
      {can('lock') && <DemoButton label="锁定" onPress={() => actOnSelection(() => controller.lockSelection(true), true)} />}
      {can('unlock') && <DemoButton label="解锁" onPress={() => actOnSelection(() => controller.unlockSelection(), true)} />}
      {can('group') && <DemoButton label="组合" onPress={() => actOnSelection(() => controller.group(), true)} />}
      {can('ungroup') && <DemoButton label="取消组合" onPress={() => actOnSelection(() => controller.ungroup(), true)} />}
      {selection?.kind === 9 && can('transform') && (
        <DemoButton label="进入组合" onPress={() => actOnSelection(() => controller.enterGroup(), true)} />
      )}
      {selection?.groupScope && <DemoButton label="退出组合" onPress={() => run(() => controller.leaveGroup())} />}
      {can('delete') && <DemoButton label="删除" onPress={() => actOnSelection(() => controller.deleteSelection(), true)} />}
    </>
  );
  const cropMinimum = crop ? Math.max(25, Math.ceil(100 * crop.scale * Math.max(crop.content.sourceRect[2], crop.content.sourceRect[3]) - 1e-8)) : 25;
  const contextTitle = crop ? '图片裁剪' : creating ? `新建默认 · ${toolName}`
    : selecting && selectedCount > 0 ? `已选 ${selectedCount} 个对象` : toolName;
  const status = !viewMounted ? '画布已分离，会话保留'
    : ready && state ? `${state.objects} objects · ${selectedCount} selected · 缩放 ${Math.round(state.camera.scale * 100)}%`
      : '正在连接画布…';
  const mapViewport = minimap && state && demoMinimapViewport(minimap.bounds, state);
  const jumpOnMinimap = ({nativeEvent: {locationX, locationY}}: GestureResponderEvent) => {
    if (!minimap) return;
    const [left, top, right, bottom] = minimap.bounds;
    const clamp = (value: number) => Math.min(1, Math.max(0, value));
    focusPoint(left + (right - left) * clamp(locationX / minimap.width),
      top + (bottom - top) * clamp(locationY / minimap.height));
  };
  const activeTitle = demoBoardTitle(boardName);

  const connectorFields = connectors && <ConnectorFields value={connectors}
    setRouting={routing => changeConnector(target => controller.setConnectorRouting({...target, routing}))}
    setMarker={(side, marker) => changeConnector(target => controller.setConnectorDecoration(
      side === 'startMarker' ? {...target, startMarker: marker} : {...target, endMarker: marker}))} />;
  const dockContents = (
    <>
      {dockMenu === 'select' && (
        <View style={styles.wrappingGroup}>
          {DEMO_SELECTION_MODES.map(mode => (
            <DemoButton key={mode.id} label={mode.label} active={selectionMode === mode.id} disabled={!ready}
              onPress={() => choose(() => run(() => controller.setSelectionMode(mode.id as SelectionMode)))} />
          ))}
        </View>
      )}
      {dockMenu === 'eraser' && (
        <View style={styles.wrappingGroup}>
          {DEMO_ERASER_MODES.map(mode => (
            <DemoButton key={mode.id} label={mode.label} active={eraser === mode.id} disabled={!ready}
              onPress={() => choose(() => selectTool(mode.id as Tool))} />
          ))}
        </View>
      )}
      {dockMenu === 'shape' && (
        <View style={styles.wrappingGroup}>
          {shapeChoices.map(shape => (
            <DemoButton key={shape.id} label={shape.label} active={creating && state.shape === shape.shapeCode} disabled={!ready}
              onPress={() => choose(() => selectShape(shape.id as Shape))} />
          ))}
        </View>
      )}
      {dockMenu === 'insert' && (
        <View style={styles.wrappingGroup}>
          {DEMO_INSERT_ITEMS.map(({id, label, shapeCode}) => shapeCode === null ? (
            <DemoButton key={id} label={label} disabled={!ready || !files.pickImage || importing}
              onPress={() => choose(() => importImage())} />
          ) : (
            <DemoButton key={id} label={label} active={creating && state.shape === shapeCode}
              disabled={!ready} onPress={() => choose(() => selectShape(id))} />
          ))}
        </View>
      )}
      {dockMenu === 'board' && (
        <View style={styles.wrappingGroup}>
          {onCreateBoard && <DemoButton label={DEMO_BOARD_CHROME.create} disabled={!ready}
            onPress={() => choose(() => setPresetDialog('create'))} />}
          <DemoButton label={DEMO_BOARD_CHROME.defaults} disabled={!ready} onPress={() => choose(() => setPresetDialog('defaults'))} />
          {switchBoards && <DemoButton label={DEMO_BOARD_CHROME.switchBoard} disabled={!ready}
            onPress={() => choose(() => setSwitchDialog(switchBoards()))} />}
          <DemoButton label={board.background} disabled={!ready} onPress={() => run(async () => setBackground(await controller.readBackground()))} />
          <DemoButton label={board.export} disabled={!ready || !shareImage} onPress={() => setExporting(true)} />
          {onOpenDiagnostics && <DemoButton label="诊断" disabled={!ready} onPress={() => choose(onOpenDiagnostics)} />}
          <DemoButton label={viewMounted ? board.detach : '重新挂载'} onPress={() => choose(() => setViewMounted(current => !current))} />
        </View>
      )}
      {dockMenu === 'map' && (minimap ? (
        <Pressable accessibilityRole="button" accessibilityLabel="点击地图移动视口" onPress={jumpOnMinimap}
          style={[styles.minimap, {width: minimap.width, height: minimap.height}]}>
          <View pointerEvents="none" style={StyleSheet.absoluteFill}>
            <Image source={{uri: minimap.uri}} resizeMode="stretch" style={StyleSheet.absoluteFill} />
            {mapViewport && <View style={[styles.minimapViewport, {
              left: `${mapViewport.left * 100}%`, top: `${mapViewport.top * 100}%`,
              width: `${mapViewport.width * 100}%`, height: `${mapViewport.height * 100}%`,
            }]} />}
          </View>
        </Pressable>
      ) : (
        <Text style={styles.hint}>{minimap === null ? '地图暂时无法显示' : overview?.bounds === null ? '画板为空' : '正在生成地图…'}</Text>
      ))}
      {dockMenu === 'navigator' && (
        <>
          <View style={styles.wrappingGroup}>
            {DEMO_PAGE_TABS.map(({id, label}) => <DemoButton key={id} label={label} active={id === pageTab} onPress={() => setPageTab(id)} />)}
          </View>
          {pageTab === 'pages' && <Text style={styles.text}>{DEMO_BOARD_CHROME.page} · {activeTitle}</Text>}
          {pageTab === 'comments' && (comments.length ? comments.map(({id, title, point}) => (
            <DemoButton key={id} label={title} truncate onPress={() => choose(() => focusPoint(...point))} />
          )) : <Text style={styles.hint}>暂无评论</Text>)}
          {pageTab === 'sections' && (overview?.sections.length ? overview.sections.map(({objectId, title}) => (
            <DemoButton key={objectId} label={title || '未命名分区'} truncate
              onPress={() => choose(() => run(() => controller.fitObject(objectId)))} />
          )) : <Text style={styles.hint}>{overview ? '暂无分区' : '正在读取分区…'}</Text>)}
        </>
      )}
      {dockMenu === 'properties' && (
        <>
          <Text style={styles.contextTitle}>{contextTitle}</Text>
          {ink && brush ? (
            <View style={styles.wrappingGroup}>
              <Text style={styles.hint}>{brushControls.hint}</Text>
              {s65Preview && brush.family === DEMO_BRUSH_FAMILIES.round && (
                <DemoButton label="朗国跟笔预览" active={s65PreviewEnabled} disabled={!ready}
                  onPress={() => choose(() => setS65PreviewEnabled(value => !value))} />
              )}
              {brushControls.pressure && (
                <Field label="压力来源">
                  {DEMO_PRESSURE_SOURCES.map(source => (
                    <DemoButton key={source.id} label={source.label} active={brush.pressureSource === source.id} disabled={!ready}
                      onPress={() => changeBrush(() => ({pressureSource: source.id}))} />
                  ))}
                </Field>
              )}
              <ColorField label="笔迹颜色" value={brush.color} disabled={!ready}
                onCommit={value => changeBrush(config => ({color: parseColor(value, config.color[3])}))} />
              {brushControls.ranges.map(brushField)}
              {brushControls.options.map(option => 'choices' in option ? (
                <Field key={option.key} label={option.label}>
                  {option.choices.map(choice => (
                    <DemoButton key={choice.id} label={choice.label} active={brush[option.key] === choice.id} disabled={!ready}
                      onPress={() => changeBrush(() => ({[option.key]: choice.id}))} />
                  ))}
                </Field>
              ) : (
                <DemoButton key={option.key} label={option.label} active={brush[option.key]} disabled={!ready}
                  onPress={() => changeBrush(config => ({[option.key]: !config[option.key]}))} />
              ))}
            </View>
          ) : style?.writable ? (
            <View style={styles.wrappingGroup}>
              <DemoButton label="手绘" active={style.values.enabled} onPress={() => changeAppearance({enabled: !style.values.enabled})} />
              <RangeField range={DEMO_APPEARANCE_RANGES.roughness} value={style.values.roughness}
                onCommit={roughness => changeAppearance({enabled: true, roughness})} />
              {fillAvailable && (
                <>
                  <Field label="填充">
                    {DEMO_FILL_MODES.map(mode => (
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

          {!crop && !textSession && objectSize}
          {!textSession && connectorFields}
          {connectorTool && style?.writable && <>
            <ShapeFields menu="stroke" appearance={style} change={changeAppearance} />
            {connectors?.routing === 2 && <RangeField
              range={[radiusLabel, radiusMin, Math.max(radiusMax, style.values.cornerRadius), radiusStep]}
              value={style.values.cornerRadius} inputMax={DEMO_APPEARANCE_RANGES.cornerRadiusValue[2]}
              onCommit={cornerRadius => changeAppearance({cornerRadius})} />}
          </>}
          {!crop && !textSession && can('transform') && selection && [4, 8].includes(selection.kind) && (
            <DemoButton label="编辑文字" onPress={editSelectedText} />
          )}
          {!crop && !ink && !connectorTool && style?.writable && (
            <View style={styles.wrappingGroup}>
              {strokeAvailable && (
                <RangeField range={DEMO_APPEARANCE_RANGES.strokeWidth} value={style.values.strokeWidth}
                  onCommit={strokeWidth => changeAppearance({strokeWidth, strokeEnabled: true})} />
              )}
              <RangeField range={DEMO_APPEARANCE_RANGES.opacity} value={style.values.opacity}
                onCommit={opacity => changeAppearance({opacity})} />
              {(creating ? [0, 2].includes(state.shape) : style.radiusEligible.length > 0 &&
                (floatingKind !== 'connector' || connectors?.routing === 2)) && (
                <RangeField range={[radiusLabel, radiusMin, Math.max(radiusMax, style.values.cornerRadius), radiusStep]}
                  value={style.values.cornerRadius} inputMax={DEMO_APPEARANCE_RANGES.cornerRadiusValue[2]}
                  onCommit={cornerRadius => changeAppearance({cornerRadius})} />
              )}
            </View>
          )}
        </>
      )}
    </>
  );

  const dockItems = {
    hand: {active: !creating && tool === tools.hand.toolCode, onPress: () => choose(() => selectTool('hand'))},
    select: {active: selecting, onPress: () => toggleDock('select', () => selectTool('select'))},
    ink: {active: ink, onPress: () => choose(() => selectTool('ink'))},
    eraser: {active: erasing, onPress: () => toggleDock('eraser', () => selectTool(eraser))},
    shape: {active: shapeOptions, onPress: () => toggleDock('shape', () => selectShape(preferredShape))},
    text: {active: !creating && tool === tools.text.toolCode, onPress: () => choose(() => selectTool('text'))},
    insert: {active: dockMenu === 'insert' || creating && !shapeOptions, onPress: () => toggleDock('insert')},
    board: {active: dockMenu === 'board', onPress: () => toggleDock('board')},
    properties: {
      active: dockMenu === 'properties' || activeShapeMenu === 'more',
      onPress: () => {
        if (floatingKind && shapeTargetKey) choose(() => setShapeMenu({key: shapeTargetKey, name: 'more'}));
        else toggleDock('properties');
      },
    },
  } satisfies Record<DemoDockItem, {active: boolean; onPress: () => void}>;
  const toolTop = dockTop + (compact ? dockHeight + chromeGap : 0);
  const panelTop = toolTop + dockHeight + chromeGap;
  const brushBottom = dockTop + (compact ? dockHeight + chromeGap : 0);
  const actionBottom = brushBottom + dockHeight + chromeGap;
  const bottomInset = actionBottom + (footerVisible || isWindows ? footerHeight + chromeGap : 0);
  const bottomPanel = dockMenu === 'properties' || dockMenu === 'map' || dockMenu === 'navigator';
  const panelTitle = dockMenu === 'board' ? DEMO_BOARD_CHROME.menu : dockMenu === 'map' ? DEMO_BOARD_CHROME.map
    : dockMenu === 'navigator' ? DEMO_BOARD_CHROME.navigator : dockMenu === 'select' ? '选择方式' : dockMenu && dockLabels[dockMenu];
  const saveName = (value: string) => {
    const name = value.trim();
    setBoardName(name);
    onNameChange?.(name);
    setRenaming(false);
  };

  return (
    <View style={styles.root} onLayout={({nativeEvent: {layout}}) => setCompact(layout.width < ui(DEMO_COMPACT_WIDTH))}>
      {/* Windows keeps a fixed lane for controls alongside the native child HWND. */}
      <View style={[styles.workspace, isWindows && {marginTop: panelTop, marginBottom: actionBottom + 2 * (footerHeight + chromeGap)}]}
        testID="canvas-workspace" onTouchStart={() => setDockMenu(undefined)}
        onLayout={({nativeEvent: {layout}}) => setViewport({width: layout.width, height: layout.height})}>
        {surfaceEnabled && viewMounted && <AxiomCanvasView ref={s65Preview ? canvasRef : undefined} style={styles.canvas}
          sessionToken={controller.sessionToken} />}
      </View>
      {floatingKind && shapeTargetKey && state && selection?.bounds && !activeContacts && !textSession && (
        <SelectionToolbar selection={selection} camera={state.camera} width={viewport.width} height={viewport.height}
          topInset={panelTop} bottomInset={bottomInset}
          menus={crop ? [] : menus} editsObjectText={editsObjectText} onOpen={name => {
            if (name === 'text' && editsObjectText) editSelectedText();
            else setShapeMenu({key: shapeTargetKey, name});
          }}>
          {crop && (
            <>
              <RangeField key={crop.token} range={['图片缩放 (%)', cropMinimum, 400, 1]} value={Math.round(crop.scale * 100)}
                disabled={cropMinimum >= 400} onCommit={percent => zoomCrop(crop.token, percent)} />
              <DemoButton label="完成裁剪" primary onPress={() => runCropAction(() => controller.commitCrop(crop.token))} />
              <DemoButton label="取消裁剪" onPress={() => runCropAction(() => controller.cancelCrop(crop.token))} />
            </>
          )}
          {!crop && floatingKind === 'image' && selectedImage?.available && (
            <>
              <DemoButton label="替换图片" disabled={!selectedImage.editable || !files.pickImage || importing}
                onPress={() => importImage({objectId: selectedImage.objectId, generation: selection.generation, selectionRevision: selection.selectionRevision})} />
              <DemoButton label="裁剪" disabled={!selectedImage.editable} onPress={() => startCrop(selectedImage.objectId)} />
              <DemoButton label="下载原图" disabled={!files.shareImage} onPress={downloadSelectedImage} />
            </>
          )}
          {floatingKind === 'table' && table?.editable && tableTarget && cellTarget && (
            <>
              <DemoButton label="添加行" disabled={table.rows.length >= 64 || (table.rows.length+1)*table.columns.length > 1024}
                onPress={() => actOnSelection(() => controller.table.insertRow({...tableTarget, index: tableRow + 1}))} />
              <DemoButton label="添加列" disabled={table.columns.length >= 64 || table.rows.length*(table.columns.length+1) > 1024}
                onPress={() => actOnSelection(() => controller.table.insertColumn({...tableTarget, index: tableColumn + 1}))} />
              <DemoButton label="编辑文字" onPress={() => actOnSelection(() => controller.table.edit(cellTarget))} />
            </>
          )}
        </SelectionToolbar>
      )}

      <View style={[styles.panel, styles.chromeDock, styles.chromeLeft, styles.identity,
        {top: dockTop, maxWidth: compact ? '75%' : '24%'}]} testID="demo-board-identity">
        <DemoButton label={DEMO_BOARD_CHROME.menu} {...dockItems.board} />
        <DemoButton label={activeTitle} accessibilityLabel={`${DEMO_BOARD_CHROME.rename}（${activeTitle}）`}
          truncate onPress={() => choose(() => { nameDraft.current = boardName; setRenaming(true); })} />
      </View>
      <View style={[styles.panel, styles.chromeDock, styles.chromeRight, {top: dockTop}]} testID="demo-share">
        <DemoButton label={DEMO_BOARD_CHROME.share} disabled />
      </View>
      <View pointerEvents="box-none" style={[styles.dockFrame, styles.chromeFrame, {top: toolTop}]}>
        <View style={[styles.panel, styles.chromeDock, {maxWidth: compact ? '100%' : '52%'}]} testID="demo-dock">
          <ScrollView horizontal keyboardShouldPersistTaps="handled" contentContainerStyle={styles.dockContent}>
            {DEMO_PRIMARY_TOOLS.map(({id, label}) => <DemoButton key={id} label={label} {...dockItems[id]} disabled={!ready} />)}
          </ScrollView>
        </View>
      </View>
      <View style={[styles.panel, styles.chromeDock, styles.chromeLeft, {
        bottom: dockTop, maxWidth: compact ? '75%' : '36%',
      }]} testID="demo-board-navigation">
        <ScrollView horizontal keyboardShouldPersistTaps="handled" contentContainerStyle={styles.dockContent}>
          {DEMO_BOARD_ZOOM.map(({id, label, factor}) => (
            <React.Fragment key={id}>
              <DemoButton label={id === 'out' ? '−' : '+'} accessibilityLabel={label} disabled={!ready} onPress={() => zoom(factor)} />
              {id === 'out' && <Text accessibilityLabel="缩放比例" style={styles.zoomLevel}>{Math.round((state?.camera.scale ?? 1) * 100)}%</Text>}
            </React.Fragment>
          ))}
          <DemoButton label={board.fit} disabled={!ready} onPress={() => run(() => controller.fitContent())} />
          <DemoButton label={DEMO_BOARD_CHROME.map} active={mapOpen} disabled={!ready} onPress={() => toggleDock('map')} />
          <DemoButton label={DEMO_BOARD_CHROME.undoGlyph} accessibilityLabel={board.undo}
            disabled={!ready || !state?.canUndo} onPress={() => run(() => controller.undo())} />
          <DemoButton label={DEMO_BOARD_CHROME.redoGlyph} accessibilityLabel={board.redo}
            disabled={!ready || !state?.canRedo} onPress={() => run(() => controller.redo())} />
        </ScrollView>
      </View>
      <View pointerEvents="box-none" style={[styles.dockFrame, styles.chromeFrame, {bottom: brushBottom}]}>
        <View style={[styles.panel, styles.chromeDock, styles.brushDock, {maxWidth: compact ? '100%' : '44%'}]} testID="demo-brush-tools">
          {ink && brushes.length > 0 && (
            <ScrollView horizontal keyboardShouldPersistTaps="handled" style={styles.brushChoices} contentContainerStyle={styles.dockContent}>
              {brushes.map(preset => (
                <DemoButton key={preset.id} label={preset.label} active={brush?.family === DEMO_BRUSH_FAMILIES[preset.id]}
                  disabled={!ready} onPress={() => choose(() => selectBrush(preset))} />
              ))}
            </ScrollView>
          )}
          <View style={ink && brushes.length > 0 ? styles.parametersEntry : undefined}>
            <DemoButton label="参数" {...dockItems.properties} disabled={!ready || !!crop} />
          </View>
        </View>
      </View>
      <View style={[styles.panel, styles.chromeDock, styles.chromeRight, {bottom: dockTop}]} testID="demo-page-entry">
        <DemoButton label={DEMO_BOARD_CHROME.navigator} active={dockMenu === 'navigator'} disabled={!ready}
          onPress={() => toggleDock('navigator')} />
      </View>

      {dockMenu && panelTitle && (isWindows
        ? !background && !exporting && !activeShapeMenu && !textSession && (
          <DemoDialog title={panelTitle} onClose={() => setDockMenu(undefined)}>
            {dockContents}
            <View style={styles.dialogActions}>
              <DemoButton label="关闭" onPress={() => setDockMenu(undefined)} />
            </View>
          </DemoDialog>
        ) : (
          <View pointerEvents="box-none" style={[styles.dockFrame, styles.panelFrame,
            bottomPanel ? {bottom: bottomInset} : {top: panelTop},
            (dockMenu === 'board' || dockMenu === 'map') && styles.leftPanel,
            dockMenu === 'navigator' && styles.rightPanel]}>
            <View style={[styles.panel, styles.dockPanel, dockMenu === 'properties' && styles.dockProperties, {
              maxWidth: Math.min(ui(520), Math.max(1, viewport.width - 16)),
              maxHeight: Math.max(0, viewport.height - panelTop - bottomInset),
            }]} testID="demo-dock-panel">
              <ScrollView style={styles.dialogScroll} contentContainerStyle={styles.dockPanelContent} keyboardShouldPersistTaps="handled">
                {dockContents}
              </ScrollView>
            </View>
          </View>
        )
      )}
      {footerVisible && (
        <View pointerEvents="box-none" style={[styles.dockFrame, styles.actionFrame, {bottom: actionBottom}]}>
          <View style={[styles.panel, styles.actionDock]} testID="demo-object-actions">
            <ScrollView horizontal keyboardShouldPersistTaps="handled" contentContainerStyle={styles.dockContent}>
              {objectActions}
            </ScrollView>
          </View>
        </View>
      )}
      {(!compact || error) && (
        <View pointerEvents="none" style={[styles.statusPosition, {bottom: compact ? bottomInset : dockTop + dockHeight}]}>
          <Status text={status} error={error} compact={compact} />
        </View>
      )}
      {renaming && (
        <DemoDialog title={DEMO_BOARD_CHROME.rename} onClose={() => setRenaming(false)}>
          <TextInput accessibilityLabel="画板名称" placeholder={DEMO_BOARD_CHROME.title} style={styles.nameInput}
            autoFocus autoCorrect={false} defaultValue={boardName} maxLength={80}
            onChangeText={value => { nameDraft.current = value; }} onSubmitEditing={event => saveName(event.nativeEvent.text)} />
          <View style={styles.dialogActions}>
            <DemoButton label="取消" onPress={() => setRenaming(false)} />
            <DemoButton label="保存名称" primary onPress={() => saveName(nameDraft.current)} />
          </View>
        </DemoDialog>
      )}
      {background && (
        <BackgroundDialog value={background} onCancel={() => setBackground(undefined)}
          onApply={async value => {
            await controller.setBackground(value);
            setBackground(undefined);
          }} />
      )}
      {exporting && shareImage && (
        <ExportDialog onClose={() => setExporting(false)} onExport={async options => {
          const image = await controller.exportImage(options);
          const filename = 'axiom-board.' + (image.mimeType === 'image/png' ? 'png' : options.format === 'jpeg' ? 'jpeg' : 'jpg');
          await shareImage(filename, image.bytes);
        }} />
      )}
      {presetDialog && <DrawingPresetDialog key={presetDialog} create={presetDialog === 'create'}
        initial={presetDialog === 'create' ? 'standard' : drawingPreset}
        onClose={() => setPresetDialog(undefined)} apply={async preset => {
          await checkDemoBoardIdle(controller);
          if (presetDialog === 'create' && onCreateBoard) await onCreateBoard(preset);
          else {
            await creationAppearance.applyPreset(preset, controller.text);
            setDrawingPreset(preset);
            setAppearanceRefresh(revision => revision + 1);
          }
        }} />}
      {switchDialog && <DemoDialog title={DEMO_BOARD_CHROME.switchBoard} onClose={() => setSwitchDialog(undefined)}>
        {switchDialog.map(board => <DemoButton key={board.key} label={demoBoardTitle(board.name)} active={board.current}
          onPress={() => run(async () => {await board.select(); setSwitchDialog(undefined);})} />)}
      </DemoDialog>}
      {activeShapeMenu && (
        <DemoDialog title={shapeMenuLabels[activeShapeMenu]} onClose={() => setShapeMenu(undefined)}>
          {activeShapeMenu === 'routing' && connectorFields}
          {style?.writable && (floatingKind !== 'table' || activeShapeMenu === 'more') &&
            <ShapeFields menu={activeShapeMenu} appearance={style} change={changeAppearance} />}
          {activeShapeMenu === 'text' && inspected && floatingKind !== 'table' && (
            <>
              <TextFields value={inspected.text.format} fonts={fonts} onFormat={formatSelectedText} />
              <DemoButton label="编辑文字" onPress={editSelectedText} />
            </>
          )}
          {floatingKind === 'table' && table?.editable && tableTarget && cellTarget && (
            <>
              {activeShapeMenu === 'fill' &&
                <ColorField label="表格填充" value={table.cells[0].fill}
                  onCommit={color => actOnSelection(() => controller.table.setFill({...tableTarget, fill: parseColor(color, 1)}))} />}
              {activeShapeMenu === 'text' && selectedCell?.text && (
                <TextFields cell value={selectedCell.format} fonts={fonts}
                  onFormat={patch => actOnSelection(() => controller.table.setCellStyle({
                    ...cellTarget, format: typeof patch === 'function' ? patch() : patch,
                  }))} />
              )}
              {activeShapeMenu === 'more' && (
                <>
                  <TableFields table={table} controller={controller.table} apply={action => actOnSelection(action)} />
                  <DemoButton label="清空表格文字" disabled={!table.cells.some(cell => cell.text)}
                    onPress={() => actOnSelection(() => controller.table.clearContent(tableTarget), true)} />
                </>
              )}
            </>
          )}
          {activeShapeMenu === 'more' && floatingKind === 'image' && selectedImage?.editable && (
            <View style={styles.wrappingGroup}>
              <NumberField label="图片宽度" value={selectedImage.content.width}
                onCommit={width => actOnSelection(() => controller.resizeImage(selectedImage.objectId,width,selectedImage.content.height))} />
              <NumberField label="图片高度" value={selectedImage.content.height}
                onCommit={height => actOnSelection(() => controller.resizeImage(selectedImage.objectId,
                  height * selectedImage.content.width / selectedImage.content.height,height))} />
            </View>
          )}
          {activeShapeMenu === 'more' && objectSize}
          {error ? <Text style={styles.errorText}>{error}</Text> : null}
          <View style={styles.dialogActions}>
            <DemoButton label="完成" primary onPress={() => setShapeMenu(undefined)} />
          </View>
        </DemoDialog>
      )}
      {editor?.token.session === textSession && editor && (
        <TextEditDialog key={textSession} snapshot={editor} fonts={fonts}
          onFormat={patch => editText(async () => {
            await controller.text.selectAll();
            await controller.text.format(typeof patch === 'function' ? patch() : patch);
          })}
          onApply={finishText} onCancel={() => editText(() => controller.text.escape())} />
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
  workspace: {flex: 1, minHeight: 0},
  canvas: {flex: 1},
  panel: {
    flexShrink: 0, marginHorizontal: 16, borderWidth: 1, borderColor: '#d7dee8',
    borderRadius: 12, backgroundColor: '#fff', overflow: 'hidden',
    boxShadow: '0px 5px 24px rgba(23, 44, 76, 0.10)',
  },
  dockFrame: {position: 'absolute', left: 8, right: 8, alignItems: 'center'},
  chromeFrame: {zIndex: 6},
  chromeDock: {height: dockHeight, marginHorizontal: 0},
  chromeLeft: {position: 'absolute', left: 8, zIndex: 6},
  chromeRight: {position: 'absolute', right: 8, zIndex: 6, paddingHorizontal: 4, justifyContent: 'center'},
  identity: {flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4, gap: 4},
  zoomLevel: {fontSize: ui(13), color: '#243246', textAlign: 'center', minWidth: ui(36), fontVariant: ['tabular-nums']},
  dockContent: {alignItems: 'center', gap: 4, paddingHorizontal: 5},
  brushDock: {flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4},
  brushChoices: {flexGrow: 0, flexShrink: 1},
  parametersEntry: {flexShrink: 0, paddingLeft: 4, borderLeftWidth: 1, borderLeftColor: '#d7dee8'},
  panelFrame: {zIndex: 5},
  leftPanel: {alignItems: 'flex-start'},
  rightPanel: {alignItems: 'flex-end'},
  dockPanel: {marginHorizontal: 0},
  dockProperties: {width: '100%'},
  dockPanelContent: {padding: 10, gap: 8},
  actionFrame: {zIndex: 4},
  actionDock: {height: footerHeight, maxWidth: '100%', marginHorizontal: 0},
  minimap: {borderRadius: 5, overflow: 'hidden', backgroundColor: '#f5f7fa'},
  minimapViewport: {position: 'absolute', borderWidth: 1, borderColor: '#2866ba', backgroundColor: '#5d9bee29'},
  group: {flexDirection: 'row', alignItems: 'center', flexShrink: 0, gap: ui(6)},
  wrappingGroup: {flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', gap: ui(6)},
  shapeToolbar: {
    position: 'absolute', zIndex: 2, flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', gap: 6, padding: 6,
    borderWidth: 1, borderColor: '#d7dee8', borderRadius: 10, backgroundColor: '#fff',
    boxShadow: '0px 3px 14px rgba(23, 44, 76, 0.17)',
  },
  windowsContextDock: {height: footerHeight, alignSelf: 'center', padding: 0},
  button: {
    minHeight: ui(32), paddingHorizontal: ui(10), paddingVertical: ui(5), justifyContent: 'center',
    borderWidth: 1, borderRadius: 6, borderColor: '#d7dee8', backgroundColor: '#fff',
  },
  buttonHover: {backgroundColor: '#f0f5fc', borderColor: '#a8bfdc'},
  buttonActive: {backgroundColor: '#e7f0ff', borderColor: '#8bb1eb'},
  buttonPrimary: {backgroundColor: '#2866ba', borderColor: '#2866ba'},
  buttonFocus: {borderColor: '#3978cf'},
  truncateButton: {flexShrink: 1, minWidth: 0},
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
  statusPosition: {position: 'absolute', zIndex: 3, left: 0, maxWidth: '100%'},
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
  propertyDialog: {maxWidth: ui(520), maxHeight: '90%'},
  windowsDialog: {marginHorizontal: 0, height: '100%', maxHeight: '100%'},
  dialogScroll: {flexGrow: 0},
  dialogContent: {gap: ui(12)},
  dialogTitle: {fontSize: ui(17), fontWeight: '600', color: '#243246'},
  dialogActions: {flexDirection: 'row', justifyContent: 'flex-end', gap: 8},
  nameInput: {
    minHeight: ui(36), borderWidth: 1, borderColor: '#d7dee8', borderRadius: 6,
    color: '#243246', fontSize: ui(14), paddingHorizontal: ui(9),
  },
  backgroundPreview: {height: 76, overflow: 'hidden', borderRadius: 6, borderWidth: 1, borderColor: '#d7dee8'},
  paperSwatch: {position: 'absolute', top: -46, left: -46, width: 120, height: 120, borderRadius: 60, opacity: .18},
  textEditor: {
    height: 92, borderWidth: 1, borderColor: '#d7dee8', borderRadius: 6, padding: 10,
    fontSize: 16, color: '#243246', textAlignVertical: 'top',
  },
  patternRow: {height: 12, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-around'},
  patternDot: {width: 2, height: 2, borderRadius: 1},
  patternLine: {height: 12, borderLeftWidth: 1},
});

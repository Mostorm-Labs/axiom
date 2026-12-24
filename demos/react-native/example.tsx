import React, {useEffect, useRef, useState, type ReactNode} from 'react';
import {
  findNodeHandle,
  Image,
  KeyboardAvoidingView,
  Modal,
  Platform,
  PixelRatio,
  Pressable,
  SafeAreaView,
  ScrollView,
  StatusBar,
  StyleSheet,
  Switch,
  Text,
  TextInput,
  useWindowDimensions,
  View,
  type GestureResponderEvent,
  type LayoutChangeEvent,
  type LayoutRectangle,
  type StyleProp,
  type ViewStyle,
} from 'react-native';
import {
  type NativeInkPreview,
  type AndroidInkPreviewSettings,
  type WindowsInkPreviewSettings,
  type NativeInkPreviewEvent,
  type AppearancePatch,
  type AppearanceSnapshot,
  type AppearanceValues,
  type BoardOverview,
  type CacheProfileState,
  type Color,
  type DocumentBackground,
  type FontEntry,
  type ImageExportOptions,
  type ImageExportResult,
  type InkBrushConfig,
  type RuntimeState,
  type TextFormat,
  type TextSnapshot,
} from '@mostorm/axiom-react-native';
import {PenRack} from './src/pen-rack';
import {CompactChrome, compactMenu, WidthSample, type CompactMenu} from './src/compact-chrome';
import {colorWheel} from './src/pen-art';
import {windowsPenDefaults, type WindowsPenKind} from './src/windows-pen-art.mjs';
import {windowsShapeUri} from './src/windows-shape-icon.mjs';
import {EditorSettings, editorColors, type InkScheme, useEditorPreferences} from './src/editor-appearance';
import {inkPreviewBadge} from './src/ink-preview-badge';
import {createDemoLiveControl, type DemoLiveState} from './src/demo-live-control.mjs';
import {createMountedLiveAdapter} from './src/demo-live-native-adapter.mjs';
import {useWindowsLoopbackLive, WindowsLoopbackLiveControls} from './live-windows/controls';
import {WindowsCodexPrompt} from './live-windows/codex-prompt';
import {useCommittedCursor, useSlowDrawPresentation} from './live-windows/slow-draw-ui';
import {ChromePanel, useWindowsChromeLayout, WindowsChromeLayout} from './src/demo-windows-chrome';
import {DockGrip} from './src/demo-windows-dock-grip';
import {
  compactLayout, demoChromeMode, landscapeChromeCells, landscapeChromeGap, landscapeChromeMetrics, layoutDemoChrome, tabletMenuFallback,
  windowsEditorDock, windowsDockFrame, windowsDockVisualFrame, windowsDockPreferences, windowsDockPin, windowsDockEdgeAt,
  type WindowsDockEdge, type WindowsDockTool,
} from './src/demo-windows-layout.mjs';
import {focusSelectionTrigger, hasNativePopup, SelectionPopup, type SelectionPopupHandle} from './src/selection-popup';
import {
  createDemoCreationAppearance, demoFirstPen, type DemoBuildDetails,
  DEMO_APPEARANCE_RANGES,
  DEMO_BACKGROUND_MODES,
  DEMO_BOARD_ACTIONS,
  DEMO_BOARD_CHROME,
  DEMO_BOARD_ZOOM,
  DEMO_BRUSH_DESCRIPTIONS,
  DEMO_BRUSH_FAMILIES, DEMO_BRUSH_NIB_COLORS,
  DEMO_BRUSH_GLYPHS,
  DEMO_BRUSH_RANGES,
  DEMO_CACHE_PROFILE_LABELS,
  DEMO_CHROME_ICONS,
  DEMO_CHROME_THEME,
  DEMO_CONNECTOR_MARKERS,
  DEMO_CONNECTOR_ROUTES,
  DEMO_DEBUG_TABS,
  DEMO_DEBUG_THEME,
  DEMO_DRAWING_PRESETS,
  DEMO_LINE_STYLES,
  DEMO_DOCK_ITEMS,
  DEMO_DRAWING_TOOLS,
  DEMO_ERASER_MODES,
  DEMO_ERASER_SIZES,
  demoEraserSize, selectDemoEraser, demoClearInk, demoClearKey,
  DEMO_FILL_MODES,
  DEMO_GEOMETRY_TOOLS, DEMO_OBJECT_MENU, type DemoPenCursor,
  DEMO_INK_PALETTE, demoPenColors,
  DEMO_INK_PREVIEW_MODES,
  DEMO_INK_PREVIEW_TINT,
  DEMO_INSERT_ITEMS,
  DEMO_LANDSCAPE_BRUSH_WIDTHS,
  DEMO_LANDSCAPE_MINIMAP_SIZE,
  DEMO_LANDSCAPE_QUICK_COLORS,
  DEMO_LANDSCAPE_THEME,
  DEMO_LANDSCAPE_TOOLS,
  DEMO_MINIMAP_SIZE,
  DEMO_PAGE_TABS,
  DEMO_PARAMETER_ICONS,
  DEMO_PARAMETER_SECTIONS,
  DEMO_PAPER_BACKGROUNDS,
  DEMO_PAPER_COLORS,
  createDemoPaperView, demoPaperAppearance, type DemoPaperView,
  DEMO_PRESSURE_SOURCES,
  DEMO_QUICK_COLORS,
  DEMO_QUICK_FILL_MODES,
  DEMO_QUICK_PARAMETERS,
  DEMO_POINT_HINT,
  DEMO_SHAPES,
  DEMO_TEXT_ALIGNMENTS,
  DEMO_TEXT_FORMATS,
  DEMO_ZOOM_PRESETS,
  createDemoBrushTray,
  demoBoardTitle,
  demoLandscapeFooter,
  demoCacheMetrics,
  demoUsageMetrics,
  demoLineStyle,
  demoLineStylePatch,
  demoMinimapPoint,
  demoMinimapRequest,
  demoMinimapViewport,
  demoPanToPoint,
  demoBoardColor,
  demoBoardSwatch,
  demoQuickColor,
  demoQuickSelection,
  demoZoomPreset,
  describeDemoImage,
  positionDemoShapeToolbar,
  resolveDemoBrushChoices,
  resolveDemoBrushControls,
  resolveDemoDrawingPreset,
  resolveDemoRoundModes,
  demoBrushFieldBounds,
  demoBrushFieldPatch,
  resolveDemoFontChoices,
  importDemoFonts,
  resolveDemoSelectionToolbar,
  type DemoAppearance,
  type DemoBrush,
  type DemoBrushRange,
  type DemoChromeColors,
  type DemoChromeIcon,
  type DemoDebugTab,
  type DemoDockItem,
  type DemoDrawingPreset,
  type DemoPageTab,
  type DemoParameterSection,
} from '../shared/demo-controls.mjs';
import {
  captureBoardBytes, diagnosticRestoreOptions, readBoardBytes, restoreBoardResources, restoreBoardView,
  type DiagnosticBoard, type DiagnosticCompression,
} from '../shared/demo-board-file.mjs';
import {demoIconMasks} from './src/demo-icon-masks';
import {encodeImageBytes, type DemoFileHost} from './src/demo-file-host';
import {prepareDemoProject, readDemoProject} from './src/demo-project-file.mjs';
import {
  createDemoController, defaultFiles, demoInkPreview, demoControllerKey, demoLiveSecurity, demoLiveTransport, demoPairingStore,
  DemoCanvas, DemoVideo, demoSettings, isWebDemo,
  NativeDemoGlass, useDemoObjectKeys, useDemoSelectionEscape, useDemoTouchControls, canvasResolution,
  type DemoController, type CanvasResolution,
} from './src/demo-platform';

export type {DemoFileHost} from './src/demo-file-host';

const isIOS = Platform.OS === 'ios';
const isAndroid = Platform.OS === 'android';
const isWindows = Platform.OS === 'windows';
const isIPad = Platform.OS === 'ios' && Platform.isPad;
const editorChrome = isWebDemo || isIPad || isWindows;
const landscapeTheme = editorChrome ? editorColors : DEMO_LANDSCAPE_THEME;
const glassPreferenceKey = 'axiom.demo.liquidGlass';
const ui = Math.round;
const tools = Object.fromEntries(DEMO_DRAWING_TOOLS.map(tool => [tool.id, tool]));
const board = Object.fromEntries(DEMO_BOARD_ACTIONS.map(action => [action.id, action.label]));
const shapes = Object.fromEntries([
  ...DEMO_SHAPES.map(shape => [shape.shapeCode, shape.label]),
  ...DEMO_INSERT_ITEMS.flatMap(({shapeCode, label}) => shapeCode === null ? [] : [[shapeCode, label]]),
]);
const shapeChoices = DEMO_SHAPES.filter(shape => shape.id !== 'sticky');
const dockLabels = Object.fromEntries(DEMO_DOCK_ITEMS.map(({id, label}) => [id, label]));

type Tool = Parameters<DemoController['selectTool']>[0];
type Shape = Parameters<DemoController['selectShape']>[0];
type BrushConfig = Required<InkBrushConfig>;
type ImageReplaceTarget = NonNullable<Parameters<DemoController['replaceImage']>[2]>;
type SelectedImage = Awaited<ReturnType<DemoController['readSelectedImage']>>;
type ImageCrop = Awaited<ReturnType<DemoController['readCrop']>>;
type Selection = Awaited<ReturnType<DemoController['readSelection']>>;
type Table = Extract<Awaited<ReturnType<DemoController['table']['read']>>, {available: true}>;
type ConnectorStyle = Awaited<ReturnType<DemoController['readConnectorDefaults']>>;
type ShapeMenu = DemoParameterSection;
type SelectionMenu = ShapeMenu | 'alignment';
type DockMenu = Exclude<DemoDockItem, 'hand' | 'select' | 'ink' | 'text' | 'properties'> |
  CompactMenu | 'brush' | 'eraserTray' | 'inkWidth';
type ExportFormat = NonNullable<ImageExportOptions['format']>;
const dockTop = 12;
const dockHeight = ui(56);
const navigationHeight = ui(48);
const brushDockHeight = ui(72);
const footerHeight = ui(50);
const tabletChrome = landscapeChromeMetrics(44);
const chromeGap = landscapeChromeGap;
const landscapeFillModes = [
  {id:'none', label:'无填充'}, {id:'solid', label:'实心'},
  ...DEMO_QUICK_FILL_MODES.filter(({id}) => id !== 'solid'),
] as const;
const roughnessIcons = {0:'roughnessRegular', 1:'roughnessLight', 2:'roughnessStrong'} as const;
const radiusIcons = {0:'cornerSharp', 8:'cornerSmall', 16:'cornerLarge'} as const;
const fontSizeIcons = {16:'body', 20:'heading3', 24:'heading2', 32:'heading1'} as const;
const alignmentIcons = {1:'left', 2:'center', 3:'right'} as const;
const alignments = [...DEMO_TEXT_ALIGNMENTS].sort((a,b) => a.id - b.id);
const fontSizes = [...DEMO_QUICK_PARAMETERS.fontSize].reverse();

type DemoThemeState = {
  preferences: ReturnType<typeof useEditorPreferences>;
  mode: DemoAppearance;
  paintMode: DemoAppearance;
  setMode: (mode: DemoAppearance) => void;
  glassEnabled: boolean;
  setGlassEnabled: (enabled: boolean) => void;
};
const DemoTheme = React.createContext<DemoThemeState | null>(null);
const LandscapeChrome = React.createContext<ReturnType<typeof landscapeChromeMetrics> | null>(null);
const GlassChrome = React.createContext(false);
const ChromeOptions = React.createContext(false);
const PillChrome = React.createContext(true);
const DebugScope = React.createContext(false);

function useDemoTheme(): DemoThemeState {
  const inherited = React.useContext(DemoTheme);
  const preferences = useEditorPreferences(demoSettings,!editorChrome);
  const [mode,setMode] = useState<DemoAppearance>(() => demoSettings.get('axiom.demo.theme') === 'dark' ? 'dark' : 'light');
  const [glassEnabled,setGlass] = useState(() =>
    !!NativeDemoGlass && Number(demoSettings.get(glassPreferenceKey) ?? 0) !== 0);
  const local = React.useMemo(() => ({
    preferences, mode, paintMode:mode, setMode, glassEnabled,
    setGlassEnabled: (enabled: boolean) => {
      demoSettings.set({[glassPreferenceKey]: Number(enabled)});
      setGlass(enabled);
    },
  }),[mode,glassEnabled,preferences]);
  return inherited ?? local;
}

function useDemoStyles() {
  const chrome = React.useContext(LandscapeChrome);
  const mode = React.useContext(DemoTheme)?.mode ?? 'light';
  if (React.useContext(DebugScope)) return consoleStyles[mode];
  return (chrome ? landscapeStyles.get(chrome.cell) ?? demoStyles : demoStyles)[mode];
}

function useDemoColors() {
  const landscape = React.useContext(LandscapeChrome);
  const mode = React.useContext(DemoTheme)?.mode ?? 'light';
  return (React.useContext(DebugScope) ? DEMO_DEBUG_THEME : landscape ? landscapeTheme : DEMO_CHROME_THEME)[mode];
}

export interface DemoComment {
  id: string;
  title: string;
  point: readonly [number, number];
}

type DemoMinimap = Pick<ImageExportResult, 'bounds'> & {uri: string};

const selectionAction = {delete: 1, lock: 2, unlock: 3, order: 4, transform: 5, size: 6, group: 9, ungroup: 10};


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

function paintColor(color: Color, mode: DemoAppearance) {
  const value = demoBoardColor(color,mode);
  return `rgba(${value.slice(0, 3).map(part => Math.round(part * 255)).join(',')},${value[3]})`;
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

type MaskIcon = Exclude<keyof typeof demoIconMasks, `${string}Tip` | `tray_${string}`>;
type ButtonIcon = DemoChromeIcon | MaskIcon;
const ChromeIcon = React.memo(function ChromeIcon({icon, color, accent, size: nominalSize = 19, tilted, lifted, brushTray}: {
  icon: ButtonIcon; color: string; accent?: string; size?: number; tilted?: boolean; lifted?: boolean; brushTray?: boolean;
}) {
  const chrome = React.useContext(LandscapeChrome);
  const size = editorChrome ? nominalSize : Math.round(nominalSize * (chrome?.cell ?? tabletChrome.cell) / tabletChrome.cell);
  if(isWindows && icon==='shape') {
    const uri=windowsShapeUri(color,Platform.OS==='windows');
    return <Image key={uri} source={{uri}} accessible={false} fadeDuration={0} resizeMode="contain" style={{width:size,height:size}} />;
  }
  const maskName = brushTray ? `tray_${icon}` : icon;
  const mask = demoIconMasks[maskName as keyof typeof demoIconMasks];
  if (mask) {
    const tip = demoIconMasks[`${maskName}Tip` as keyof typeof demoIconMasks];
    const tipColor = accent ?? color;
    // RNW Fabric can keep a PNG's first tint on its composition surface.
    const paintKey = isWindows ? `${color}:${tipColor}` : undefined;
    let transform: ViewStyle['transform'] = tilted ? [{rotate:'-45deg'}] : undefined;
    if (tilted && isWindows) {
      // RNW applies transforms from the visual's top-left. Keep the icon center fixed.
      const diagonal = Math.SQRT1_2;
      const center = size / 2;
      transform = [{matrix:[
        diagonal, -diagonal, 0, 0,
        diagonal, diagonal, 0, 0,
        0, 0, 1, 0,
        center - size * diagonal, center, 0, 1,
      ]}];
    }
    return <View key={paintKey} pointerEvents="none" style={{width:size, height:size,
      top:lifted ? -4 : 0, transform}}>
      {tip && <Image source={tip} accessible={false} fadeDuration={0} resizeMode="contain"
        tintColor={tipColor} style={[StyleSheet.absoluteFill, {width:size,height:size}]} />}
      <Image source={mask} accessible={false} fadeDuration={0} resizeMode="contain"
        tintColor={color} style={[StyleSheet.absoluteFill, {width:size,height:size}]} />
    </View>;
  }
  const unit = size / 24;
  const stroke = Math.max(1,2 * unit);
  return <View pointerEvents="none" style={{width:size,height:size,
    transform: [{rotate:tilted ? '-32deg' : '0deg'}, {translateY:lifted ? -3 : 0}]}}>
    {DEMO_CHROME_ICONS[icon as DemoChromeIcon]?.map((path, pathIndex) => path.slice(1).map(([x, y], index) => {
      const [startX, startY] = path[index];
      const dx = x - startX, dy = y - startY;
      const width = Math.hypot(dx, dy) * unit + stroke;
      return <View key={`${pathIndex}:${index}`} style={{
        position: 'absolute', width, height: stroke, borderRadius: stroke / 2,
        left: (x + startX) * unit / 2 - width / 2, top: (y + startY) * unit / 2 - stroke / 2,
        backgroundColor: pathIndex === (icon === 'laser' ? 3 : 0) ? accent ?? color : color,
        transform: [{rotate: `${Math.atan2(dy, dx)}rad`}],
      }} />;
    }))}
  </View>;
});

type QuickColor = (typeof DEMO_QUICK_COLORS)[number]['id'];

function BrushGlyph({brush, accent}: {brush: DemoBrush['id']; accent?: string}) {
  const styles = useDemoStyles();
  const {width} = DEMO_BRUSH_GLYPHS[brush];
  const color = accent ?? DEMO_BRUSH_GLYPHS[brush].color;
  return <View pointerEvents="none" style={styles.brushGlyph}>
    <View style={[styles.brushTip,{borderBottomColor:color}]} />
    <View style={[styles.brushBarrel,{width:ui(width)}]}>
      <View style={[styles.brushStripe,{backgroundColor:color}]} />
    </View>
  </View>;
}

function DemoButton({label, accessibilityLabel = label, description, active, disabled, primary, truncate, icon, swatch,
  variant, submenu, glyph, indicator, inkBadge, accent, tilted, debug, withLabel, expanded, visual, iconSize, toolSize, buttonRef, onPress}: {
  label: string;
  accessibilityLabel?: string;
  description?: string;
  active?: boolean;
  disabled?: boolean;
  primary?: boolean;
  truncate?: boolean;
  icon?: ButtonIcon;
  swatch?: QuickColor;
  variant?: 'tool' | 'header' | 'footer' | 'object' | 'brush' | 'chrome' | 'option' | 'menu';
  submenu?: boolean;
  glyph?: DemoBrush['id'];
  indicator?: string;
  inkBadge?: ReturnType<typeof inkPreviewBadge>;
  accent?: string;
  tilted?: boolean;
  debug?: boolean;
  withLabel?: boolean;
  expanded?: boolean;
  visual?: ReactNode;
  iconSize?: number;
  toolSize?: number;
  buttonRef?: React.Ref<React.ElementRef<typeof Pressable>>;
  onPress?: () => void;
}) {
  const styles = useDemoStyles();
  const landscape = React.useContext(LandscapeChrome) !== null;
  const glass = React.useContext(GlassChrome);
  const pill = React.useContext(PillChrome);
  const colors = useDemoColors();
  const options = React.useContext(ChromeOptions);
  const [hovered, setHovered] = useState(false);
  const [focused, setFocused] = useState(false);
  const highlighted = primary || !landscape && active && variant === 'tool';
  const picked = !!(active || expanded);
  const activeTool = variant==='tool' && picked && !disabled;
  const iconColor = activeTool ? '#ffffff' : highlighted ? colors.inverse : disabled ? colors.disabled
    : isWindows && variant==='tool' ? (colors.surface==='#FFFFFF'?'#212535':'#F3F4FD')
    : landscape && editorChrome && variant !== 'brush' ? picked ? colors.tintInk : variant === 'footer' ? colors.ink : colors.icon
    : landscape ? colors.ink : active ? colors.tintInk : colors.icon;
  const chrome = landscape && variant !== undefined && variant !== 'option' && variant !== 'menu';
  const option = landscape && (options || variant === 'option');
  const hasIcon = Boolean(icon || visual || swatch);
  const tabletChromeButton = landscape && (variant === 'tool' || variant === 'header' || variant === 'footer');
  const tabletFooterButton = tabletChromeButton && variant === 'footer';
  const tabletTrayButton = landscape && (variant === 'brush' || variant === 'chrome');
  const tabletBrush = tabletTrayButton && variant === 'brush';
  const glassFeedback = glass && !activeTool && !tabletBrush && (hasIcon || tabletChromeButton) && !disabled && !highlighted && (active || expanded);
  const tintedSelection = isWindows && !tabletBrush && (chrome || option) && !disabled && (active || expanded);
  const insetFeedback = tabletChromeButton || tabletTrayButton || glassFeedback || tintedSelection && variant === 'object';
  const radius = option || !pill ? tabletTrayButton ? 7 : 6 : 999;
  const highlightFrame = [
    styles.tabletChromeHighlight,
    tabletFooterButton && styles.tabletFooterHighlight,
    tabletTrayButton && styles.tabletBrushHighlight,
    (!hasIcon || debug || withLabel || submenu) && styles.tabletChromeLabelHighlight,
    variant === 'header' && styles.headerHighlight,
    {borderRadius:radius},
    variant === 'tool' && {left:0,right:0,top:0,height:toolSize ?? 46,borderRadius:isWindows && !pill ? (toolSize ? 14 : 12) : 23},
  ];
  const feedback = (pressed: boolean) => [
    !disabled && (hovered || pressed) && !(tabletBrush && active) && styles.buttonHover,
    expanded && !tabletBrush && styles.buttonExpanded,
    active && !tabletBrush && (variant === 'brush' && landscape
      ? styles.brushActive : option ? styles.optionActive : styles.buttonActive),
    tintedSelection && styles.glassTint,
    highlighted && styles.buttonPrimary,
    focused && styles.buttonFocus,
    activeTool && {backgroundColor:isWindows?'#5E56C8':'#5e6ad2',borderWidth:0,borderColor:'transparent'},
  ];
  return (
    <Pressable
      ref={buttonRef}
      accessibilityRole="button"
      accessibilityLabel={accessibilityLabel}
      accessibilityHint={description}
      accessibilityState={{selected: active, disabled, expanded}}
      {...(isWebDemo && active!==undefined ? {'aria-pressed':active} : {})}
      accessibilityValue={variant === 'chrome' && swatch ? {text:swatch.toUpperCase()} : undefined}
      disabled={disabled}
      onPress={onPress}
      onHoverIn={() => setHovered(true)}
      onHoverOut={() => setHovered(false)}
      onFocus={() => setFocused(true)}
      onBlur={() => setFocused(false)}
      style={({pressed}) => [
        styles.button,
        icon && styles.iconButton,
        chrome && styles.chromeButton,
        (withLabel || debug && icon) && styles.iconLabelButton,
        variant === 'tool' && styles.toolButton,
        variant === 'tool' && toolSize && {width:toolSize,height:toolSize},
        submenu && styles.toolMenuButton,
        landscape && submenu && swatch && styles.inkMenuButton,
        variant === 'object' && styles.objectButton,
        variant === 'object' && withLabel && styles.iconLabelButton,
        variant === 'brush' && styles.brushButton,
        swatch && styles.quickColorButton,
        tabletTrayButton && styles.trayButton,
        chrome && {borderRadius:radius},
        option && styles.optionButton,
        variant==='menu' && styles.menuAction,
        option && hasIcon && !withLabel && styles.optionIconButton,
        !insetFeedback && feedback(pressed),
        (tabletChromeButton || tabletTrayButton) && styles.tabletChromeButton,
        landscape && variant === 'header' && styles.headerButton,
        landscape && variant === 'header' && icon === 'parameters' && styles.parameterButton,
        landscape && variant === 'header' && icon === 'home' && styles.homeButton,
        tabletFooterButton && styles.tabletFooterButton,
        tabletFooterButton && submenu && styles.tabletZoomButton,
        truncate && styles.truncateButton,
        disabled && styles.disabled,
      ]}>
      {({pressed}) => <>
        {insetFeedback && <View pointerEvents="none"
          style={[highlightFrame, glassFeedback ? styles.glassButton : feedback(pressed)]}>
          {glassFeedback && <DemoGlassBackdrop selected={picked} cornerRadius={radius} />}
          {glassFeedback && (focused || pressed) &&
            <View style={[StyleSheet.absoluteFill, styles.glassFeedbackOutline, {borderRadius:radius},
              focused ? styles.buttonFocus : styles.glassPressedOutline]} />}
        </View>}
        {visual ?? (icon ? <ChromeIcon icon={icon} color={iconColor} accent={accent} tilted={tilted} brushTray={tabletBrush}
          lifted={tabletBrush && editorChrome && active}
          size={iconSize ?? (tabletBrush ? 24 : chrome && editorChrome ? 16 : undefined)} />
          : glyph ? <BrushGlyph brush={glyph} accent={accent} /> : swatch ? (
          <View style={[styles.quickSwatch, tabletTrayButton && styles.traySwatch,
            tabletTrayButton && editorChrome && {borderRadius:pill ? 12 : 5},
            {backgroundColor:swatch === 'none' ? colors.surface : swatch}]}>
            {swatch === 'none' && <View style={styles.noPaintMark} />}
          </View>
        ) : (
          <Text numberOfLines={truncate ? 1 : undefined}
            style={[styles.text, tabletChromeButton && styles.railText, truncate && styles.titleText, active && styles.activeText, highlighted && styles.primaryText, disabled && styles.disabledText]}>{label}</Text>
        ))}
        {icon && withLabel && <Text style={[styles.text, disabled && styles.disabledText]}>{label}</Text>}
        {debug && <Text accessibilityElementsHidden style={styles.debugTag}>Debug</Text>}
        {submenu && <ChromeIcon icon={landscape && (swatch || tabletFooterButton && editorChrome) ? 'chevronUp' : 'chevron'} color={iconColor} size={10} />}
        {inkBadge && <View pointerEvents="none" accessible={false} testID={`ink-badge-${inkBadge}`}
          style={[styles.inkBadge, {backgroundColor:inkBadge === 'ready' ? '#359980' : '#c78a38',
            borderColor:colors.surface}]} />}
        {indicator !== undefined && <View pointerEvents="none" style={[styles.paintIndicator,
          variant === 'brush' && landscape && styles.brushIndicator,
          tabletTrayButton && styles.tabletBrushIndicator,
          tabletBrush ? {backgroundColor:editorChrome ? colors.tintInk : colors.ink} :
            indicator === 'transparent' ? styles.noPaintIndicator : {backgroundColor:indicator}]} />}
      </>}
    </Pressable>
  );
}

function DemoGlassBackdrop({selected, cornerRadius, auxiliary}: {selected?: boolean; cornerRadius?: number; auxiliary?: boolean}) {
  const darkAppearance = React.useContext(DemoTheme)?.mode === 'dark';
  const tintColor = selected ? (darkAppearance ? '#373E5B' : '#DCE4FA')
    : isWebDemo ? undefined : darkAppearance ? '#1B2030AB' : '#F7F9FF8C';
  return NativeDemoGlass && <NativeDemoGlass pointerEvents="none" style={StyleSheet.absoluteFill}
    darkAppearance={darkAppearance} glassTintColor={tintColor} glassCornerRadius={cornerRadius} glassAuxiliary={auxiliary} />;
}

function DemoChromeBar({testID, style, shellStyle, alignBottom, children}: {
  testID: string; style: StyleProp<ViewStyle>; shellStyle?: StyleProp<ViewStyle>; alignBottom?: boolean; children: ReactNode;
}) {
  const styles = useDemoStyles();
  const landscape = React.useContext(LandscapeChrome) !== null;
  const glass = React.useContext(GlassChrome);
  const pill = React.useContext(PillChrome);
  const radius = testID === 'demo-dock' ? (pill ? 34 : isWindows ? 18 : 21) : pill ? 999 : isWindows ? 16 : alignBottom ? 11 : 10;
  return <View testID={testID} style={[landscape ? styles.tabletChromeBar : styles.panel, style]}>
    {landscape && <ChromePanel radius={radius} fullRadius={isWindows && testID==='demo-dock'} pointerEvents="none" testID={`${testID}-shell`}
      style={[styles.panel, styles.tabletChromeShell, shellStyle, alignBottom && styles.tabletFooterShell, {borderRadius:radius}, glass && styles.glassSurface]}>
      {glass && <DemoGlassBackdrop auxiliary={alignBottom} cornerRadius={radius} />}
    </ChromePanel>}
    {children}
  </View>;
}

const ParameterForm = React.createContext(false);

function Field({label, description, children}: {label: string; description?: string; children: ReactNode}) {
  const styles = useDemoStyles();
  const row = React.useContext(ParameterForm)
    ? <View style={styles.parameterRow}><Text style={styles.text}>{label}</Text><View style={[styles.wrappingGroup,styles.parameterValue]}>{children}</View></View>
    : <View style={styles.wrappingGroup}><Text style={styles.text}>{label}</Text>{children}</View>;
  return description ? <View>{row}<Text style={styles.hint}>{description}</Text></View> : row;
}

function QuickChoices<T extends string | number>({label, description, options, value, mixed, icon, visual, onChoose}: {
  label: string;
  description?: string;
  options: readonly {id: T; label: string}[];
  value?: T;
  mixed?: boolean;
  icon?: (id: T) => ButtonIcon | undefined;
  visual?: (id: T) => ReactNode;
  onChoose: (value: T) => void;
}) {
  const inDebug = React.useContext(DebugScope);
  const current = demoQuickSelection(options,value,mixed);
  const styles = useDemoStyles();
  const visualRow = icon || visual;
  if (visualRow) return <View accessibilityLabel={label} style={styles.optionRow}>
    {options.map(({id,label}) => <DemoButton key={id} label={label} description={description}
      icon={icon?.(id)} visual={visual?.(id)} variant="option" active={id === current} onPress={() => onChoose(id)} />)}
  </View>;
  if (inDebug && options.length <= 4) return <>
    <DebugSegments label={label} options={options} value={current} onChange={onChoose} hideLabel={label==='显示颜色'} />
    {!!description && <Text style={styles.hint}>{description}</Text>}
  </>;
  return <Field label={label} description={description}>
    {options.map(({id,label}) => <DemoButton key={id} label={label} description={description} active={id === current} onPress={() => onChoose(id)} />)}
  </Field>;
}

function ValueInput({label, description, value, onCommit, numeric, color, disabled, compact}: {
  compact?: boolean;
  label: string;
  description?: string;
  value: string;
  onCommit: (value: string) => void;
  numeric?: boolean;
  color?: boolean;
  disabled?: boolean;
}) {
  const styles = useDemoStyles();
  const [draft, setDraft] = useState<{basis: string; text: string}>();
  const editing = draft?.basis === value;
  const finish = (text: string) => {
    const next = text.trim();
    setDraft(undefined);
    if (editing && next !== value) onCommit(next);
  };
  return (
    <TextInput
      accessibilityLabel={label}
      accessibilityHint={description}
      value={editing ? draft.text : value}
      editable={!disabled}
      maxLength={color ? 7 : 14}
      autoCorrect={false}
      autoCapitalize="none"
      keyboardType={numeric ? 'numbers-and-punctuation' : 'default'}
      selectTextOnFocus
      onChangeText={text => setDraft({basis:value,text})}
      onBlur={isWebDemo ? () => finish(draft?.text ?? value) : undefined}
      onEndEditing={isWebDemo ? undefined : event => finish(event.nativeEvent.text)}
      style={[styles.input, color && styles.colorInput, compact && {width:41,paddingHorizontal:4}, disabled && styles.disabled]}
    />
  );
}

function ColorField({label, description, value, onCommit}: {
  label: string;
  description?: string;
  value: Color;
  onCommit: (value: string) => void;
}) {
  const styles = useDemoStyles();
  const mode = React.useContext(DemoTheme)?.paintMode ?? 'light';
  const hex = hexColor(demoBoardColor(value,mode));
  return (
    <Field label={label} description={description}>
      <View style={[styles.swatch, {backgroundColor: hex}]} />
      <ValueInput label={label} description={description} value={hex} onCommit={next => onCommit(demoBoardSwatch(next,mode))} color />
    </Field>
  );
}

function FillChip({kind, paint, size = ui(18)}: {
  kind: AppearanceValues['fillKind'] | 'mixed'; paint: string; size?: number;
}) {
  const styles = useDemoStyles();
  const colors = useDemoColors();
  const stripes = (reverse: boolean) => (
    <View pointerEvents="none" style={[styles.hatch, {width:2 * size,height:2 * size,
      left:-size / 2,top:-size / 2,transform:[{rotate:reverse ? '45deg' : '-45deg'}]}]}>
      {Array.from({length:8}, (_, index) => <View key={index} style={[styles.hatchLine,
        {backgroundColor:kind === 'mixed' ? colors.disabled : paint}]} />)}
    </View>
  );
  return <View pointerEvents="none" style={[styles.fillChip, {width:size,height:size},
    kind === 'solid' && {backgroundColor:paint}]}>
    {kind === 'none' && <View style={[styles.noPaintMark,{backgroundColor:colors.danger}]} />}
    {(kind === 'hachure' || kind === 'crosshatch' || kind === 'mixed') && stripes(false)}
    {kind === 'crosshatch' && stripes(true)}
  </View>;
}

function StrokeChip({paint, line = 'solid', width = 2}: {
  paint: string; line?: ReturnType<typeof demoLineStyle>; width?: number;
}) {
  const thickness = ui(Math.min(5, Math.max(1, width)));
  const marks = {solid: [22], dash: [6, 6, 6], dot: [2, 2, 2, 2, 2]}[line];
  return <View pointerEvents="none" style={{width:ui(24),height:ui(24),justifyContent:'center',alignItems:'center'}}>
    <View style={{flexDirection:'row',gap:ui(2),transform:[{rotate:'-42deg'}]}}>
      {marks.map((length, index) => <View key={index} style={{
        width:ui(length),height:thickness,backgroundColor:paint,borderRadius:line === 'dot' ? thickness / 2 : 0,
      }} />)}
    </View>
  </View>;
}

function PenPalette({scheme, color, onChoose}: {scheme:InkScheme; color:Color; onChoose:(hex:string)=>void}) {
  const theme = React.useContext(DemoTheme);
  const mode = theme?.mode ?? 'light';
  const paintMode = theme?.paintMode ?? 'light';
  const [open,setOpen] = useState(false);
  const swatches = isWindows && scheme === 'clear' ? [
    ['#000000','黑'],['#989fb2','灰'],['#32c5b8','青绿'],['#ff6059','红'],['#ff9040','橙'],['#ffbf31','黄'],
    ['#2cca8b','绿'],['#13b5db','青'],['#4098ff','蓝'],['#9972f5','紫'],['#f7477b','粉'],
  ].map(([id,label])=>({id:demoBoardSwatch(id,mode),label})) : demoPenColors(mode,scheme);
  const current = hexColor(demoBoardColor(color,paintMode)).toLowerCase();
  const edge = mode==='light' ? '#26304125' : '#ffffff35';
  const styles = useDemoStyles();
  return <View style={{width:'100%',alignItems:'center'}}>
    <View testID="pen-colors" style={[styles.penColors,isWindows && {flexWrap:'wrap',maxWidth:228}]}>
      {[...swatches,{id:'custom',label:'自定义画笔颜色'}].map(({id,label})=>{
        const custom = id==='custom';
        const selected = custom ? !swatches.some(s=>s.id===current) : current===id;
        return <Pressable key={id} accessibilityRole="button" accessibilityLabel={custom ? label : '画笔颜色 · '+label}
          accessibilityState={{selected,expanded:custom ? open : undefined}}
          {...(Platform.OS==='web' ? {'aria-pressed':selected,'aria-expanded':custom ? open : undefined} : {})}
          style={({pressed})=>[styles.penColor,isWindows && {flexGrow:0,flexShrink:0,flexBasis:38,width:38,height:38},{opacity:pressed ? .75 : 1}]}
          onPress={()=>{
            if (custom) return setOpen(v=>!v);
            setOpen(false);
            onChoose(demoBoardSwatch(id,paintMode));
          }}>
          <View style={[styles.penRing,{borderColor:selected ? current : 'transparent'},selected && {boxShadow:'0 0 0 1px '+edge}]}>
            {custom ? <>
              <Image source={{uri:colorWheel}} style={styles.penDot} />
              {selected && <View style={[styles.customDot,{backgroundColor:current}]} />}
            </> : <View style={[styles.penDot,{backgroundColor:id,borderWidth:1,borderColor:edge}]} />}
          </View>
        </Pressable>;
      })}
    </View>
    {open && <ColorField label="自定义颜色" value={color} onCommit={onChoose} />}
  </View>;
}

function QuickPalette({label, color, none, mixed, onChoose, onCustom, heading, ink, solidOnly}: {
  label: string;
  color: Color;
  none: boolean;
  mixed?: boolean;
  onChoose: (color: QuickColor) => void;
  onCustom: (color: string) => void;
  heading?: boolean;
  solidOnly?: boolean;
  ink?: boolean;
}) {
  const styles = useDemoStyles();
  const landscape = React.useContext(LandscapeChrome);
  const [custom, setCustom] = useState(false);
  const options = solidOnly ? DEMO_LANDSCAPE_QUICK_COLORS.filter(choice=>choice.id!=='none')
    : ink ? DEMO_INK_PALETTE : landscape ? DEMO_LANDSCAPE_QUICK_COLORS : DEMO_QUICK_COLORS;
  const mode = React.useContext(DemoTheme)?.paintMode ?? 'light';
  const shown = demoBoardColor(color,mode);
  const current = ink ? hexColor(shown) : demoQuickColor(shown,none,mixed);
  return <View style={styles.quickPalette}>
    {(!landscape || heading) && <Text style={styles.text}>{label}</Text>}
    <View style={landscape ? styles.paletteGrid : styles.wrappingGroup}>
      {options.map(({id,label: name}) => <DemoButton key={id} label={name} accessibilityLabel={`${label} · ${name}`}
        swatch={id} variant={landscape ? 'option' : undefined} active={current === id} onPress={() => onChoose(demoBoardSwatch(id,mode))} />)}
      {landscape && <DemoButton label="自定义颜色" variant="option" expanded={custom}
        active={!mixed && !options.some(option => option.id === current)}
        visual={<View style={styles.customSwatch}>
          {['#df7595','#e4bf39','#71b9b5','#b5a2ff'].map(tint =>
            <View key={tint} style={{flex:1,backgroundColor:tint}} />)}
        </View>} onPress={() => setCustom(open => !open)} />}
    </View>
    {(!landscape || custom) && <ColorField label="自定义颜色" value={color} onCommit={onCustom} />}
  </View>;
}

const TRACK_WIDTH = ui(100);

function RangeField({range, description, value, onCommit, disabled, inputMax, onPreciseCommit, sliderOnly, liveInput, inline, unit = ''}: {
  range: readonly [string, number, number, number];
  description?: string;
  value: number;
  onCommit: (value: number) => void;
  disabled?: boolean;
  inputMax?: number;
  onPreciseCommit?: (value: number) => void;
  sliderOnly?: boolean;
  liveInput?: boolean;
  inline?: boolean;
  unit?: string;
}) {
  const styles = useDemoStyles();
  const [label, min, max, step] = range;
  const chrome = React.useContext(LandscapeChrome);
  // Leave room for the percentage in the desktop selection palette's 164 px row.
  const [measured,setMeasured] = useState(0);
  const trackWidth = liveInput ? measured || TRACK_WIDTH : isWebDemo && sliderOnly && chrome?.cell===32 ? 72 : TRACK_WIDTH;
  const [draft, setDraft] = useState<number>();
  const rounded = (value: number) => Number(value.toFixed(3));
  const normalize = (value: number) => Math.max(min, Math.min(max, rounded(value)));
  const trackLeft = useRef(0);
  const atPointer = (event: GestureResponderEvent) => {
    // Android may report locationX relative to the adjacent numeric input
    // when a drag ends past the track. Keep the original coordinate space.
    const x = liveInput ? event.nativeEvent.pageX - trackLeft.current : event.nativeEvent.locationX;
    const offset = (x / trackWidth) * (max - min);
    return normalize(min + Math.round(offset / step) * step);
  };
  const fillWidth = Math.max(0, Math.min(trackWidth, trackWidth * ((draft ?? value) - min) / (max - min || 1)));
  const commit = (next: number) => {
    setDraft(undefined);
    if (next !== value) onCommit(next);
  };
  const controls = <>
      <View
        accessible
        accessibilityRole="adjustable"
        accessibilityLabel={label}
        accessibilityHint={description}
        accessibilityState={{disabled}}
        // Fabric's Windows accessibility range fields accept only integers.
        accessibilityValue={{text: rounded(draft ?? value) + unit}}
        accessibilityActions={[{name: 'increment'}, {name: 'decrement'}]}
        onAccessibilityAction={event => {
          if (disabled) return;
          const {actionName} = event.nativeEvent;
          if (actionName === 'increment') commit(normalize(value + step));
          if (actionName === 'decrement') commit(normalize(value - step));
        }}
        onStartShouldSetResponder={() => !disabled}
        onResponderGrant={event => {
          trackLeft.current = event.nativeEvent.pageX - event.nativeEvent.locationX;
          setDraft(atPointer(event));
        }}
        onResponderMove={event => setDraft(atPointer(event))}
        onResponderRelease={event => commit(atPointer(event))}
        onResponderTerminate={() => setDraft(undefined)}
        onLayout={liveInput ? event=>setMeasured(event.nativeEvent.layout.width) : undefined}
        style={[styles.rangeHitArea, liveInput ? {flex:1} : {width:trackWidth}, disabled && styles.disabled]}>
        <View pointerEvents="none" style={styles.rangeTrack}>
          <View style={[styles.rangeFill, {width: fillWidth}]} />
          <View style={[styles.rangeThumb, {left: fillWidth - ui(6)}]} />
        </View>
      </View>
      {sliderOnly ? <Text style={styles.text}>{rounded(draft ?? value)}{unit}</Text> : <ValueInput
        label={`${label}数值`}
        description={description}
        compact={inline}
        value={String(rounded(liveInput ? draft ?? value : value))}
        numeric
        disabled={disabled}
        onCommit={text => {
          const number = Number(text);
          if (text && Number.isFinite(number)) {
            if (onPreciseCommit) onPreciseCommit(number);
            else commit(Math.max(min, Math.min(inputMax ?? max, number)));
          }
        }}
      />}
      {liveInput && <Text style={styles.hint}>{unit.trim()}</Text>}
    </>;
  if (inline) return <View style={[styles.debugLine,{gap:4}]}>{controls}</View>;
  if (liveInput) return <View style={{gap:5}}>
    <Text style={styles.hint}>{label}</Text>
    <View style={styles.debugLine}>{controls}</View>
    {!!description && <Text style={styles.hint}>{description}</Text>}
  </View>;
  return <Field label={label} description={description}>{controls}</Field>;
}

function BackgroundDialog({value, onCancel, onApply}: {
  value: DocumentBackground;
  onCancel: () => void;
  onApply: (value: DocumentBackground) => Promise<void>;
}) {
  const styles = useDemoStyles();
  const colors = useDemoColors();
  // Keep the picker and preview in display space until the user applies the paper.
  const [draft, setDraft] = useState(value);
  const [fields,setFields] = useState({color:hexColor(value.color),patternColor:hexColor(value.patternColor)});
  const invalid = (text:string) => !/^#?[0-9a-f]{6}$/i.test(text);
  const hasInvalidColor = invalid(fields.color) || (draft.mode !== 'plain' && invalid(fields.patternColor));
  const [error, setError] = useState('');
  const [saving, setSaving] = useState(false);
  const apply = async () => {
    if (saving || hasInvalidColor) return;
    if (value === draft) return onCancel();
    setSaving(true);
    try {
      await onApply(draft);
    } catch (error) {
      setError(errorMessage(error));
      setSaving(false);
    }
  };
  const changeColor = (key: 'color' | 'patternColor', value: string) => {
    setError('');
    setFields(previous => ({...previous,[key]:value}));
    if (!invalid(value)) setDraft(previous => ({...previous,[key]:parseColor(value,previous[key][3])}));
  };
  const colorField = (key:'color'|'patternColor',label:string) => {
    const enabled = !saving && (key === 'color' || draft.mode !== 'plain');
    return <View style={[styles.paperField,!enabled && styles.disabled]}>
      <Text style={[styles.text,{flex:1}]}>{label}</Text>
      <View style={[styles.swatch,{backgroundColor:hexColor(draft[key])}]} />
      <TextInput accessibilityLabel={label} autoCapitalize="none" autoCorrect={false} selectTextOnFocus
        maxLength={7} editable={enabled} value={fields[key]} onChangeText={text=>changeColor(key,text)}
        style={[styles.input,{width:96},enabled && invalid(fields[key]) && {borderColor:colors.danger}]} />
    </View>;
  };
  const base = hexColor(draft.color);
  const contrast = demoPaperAppearance(draft.color) === 'dark' ? '#ffffff' : '#000000';
  const patternColor = hexColor(draft.patternColor)
    + Math.round(draft.patternColor[3] * 255).toString(16).padStart(2, '0');
  const changeMode = (mode: DocumentBackground['mode']) => {
    const preset = mode === 'parchment' || mode === 'notebook' ? DEMO_PAPER_BACKGROUNDS[mode] : undefined;
    if (preset) setFields({color:preset.color,patternColor:preset.patternColor});
    setError('');
    setDraft(previous => preset ? {
      mode, color: parseColor(preset.color, 1), patternColor: parseColor(preset.patternColor, preset.opacity),
    } : {...previous, mode});
  };
  return (
    <DemoDialog title="画板背景" onClose={saving ? () => {} : onCancel}>
      <Text style={styles.text}>背景样式</Text>
      <View style={styles.wrappingGroup}>
        {DEMO_BACKGROUND_MODES.map(mode => (
          <DemoButton key={mode.id} label={mode.label} active={mode.id === draft.mode} disabled={saving}
            onPress={() => changeMode(mode.id)} />
        ))}
      </View>
      <View testID="paper-preview" style={[styles.backgroundPreview,{backgroundColor:base}]}>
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
        <View pointerEvents="none" style={[StyleSheet.absoluteFill,{alignItems:'center',justifyContent:'center'}]}>
          <Image key={contrast} source={demoIconMasks.paperInk} fadeDuration={0} resizeMode="contain"
            style={{width:110,height:48,tintColor:contrast}} />
        </View>
      </View>
      {colorField('color','底色')}
      <View testID="paper-swatches" style={styles.paperColors}>
        {DEMO_PAPER_COLORS.map(({id,label})=>{
          const selected=base===id && !invalid(fields.color);
          return <Pressable key={id} accessibilityRole="button" accessibilityLabel={label} disabled={saving}
            accessibilityState={{selected}} onPress={()=>changeColor('color',id)}
            style={({pressed})=>[styles.paperColor,{opacity:pressed ? .7 : 1}]}>
            <View style={[styles.paperRing,{borderColor:selected ? colors.selection : 'transparent'}]}>
              <View style={[styles.paperDot,{backgroundColor:id}]} />
            </View>
          </Pressable>;
        })}
      </View>
      {colorField('patternColor','点线颜色')}
      {error || hasInvalidColor ? <Text style={styles.errorText}>{error || '请输入六位十六进制颜色'}</Text> : null}
      <View style={styles.dialogActions}>
        <DemoButton label="取消更改" disabled={saving} onPress={onCancel} />
        <DemoButton label="应用背景" primary disabled={saving || hasInvalidColor} onPress={() => {void apply();}} />
      </View>
    </DemoDialog>
  );
}

function DemoDialog({title, onClose, children}: {title: string; onClose: () => void; children: ReactNode}) {
  const styles = useDemoStyles();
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
    <Modal transparent={!isWindows} visible onRequestClose={onClose}
      supportedOrientations={isIPad ? ['portrait', 'portrait-upside-down', 'landscape'] : undefined}>
      {isWindows ? (
        <View style={{width: Math.min(width, ui(520)), height: Math.min(height, ui(450))}}>{panel}</View>
      ) : (
        <KeyboardAvoidingView behavior={isIOS ? 'padding' : undefined} style={styles.dialogBackdrop}>{panel}</KeyboardAvoidingView>
      )}
    </Modal>
  );
}

function DemoLiveDialog({controller, onClose}: {controller:DemoController;onClose:()=>void}) {
  const styles = useDemoStyles();
  const active = useRef(true);
  const [state,setState] = useState<DemoLiveState>({phase:'unavailable',busy:false});
  const [clientFingerprint,setClientFingerprint] = useState('');
  const [checkingCertificate,setCheckingCertificate] = useState(false);
  const [certificateStatus,setCertificateStatus] = useState('');
  const [serverFingerprint,setServerFingerprint] = useState('');
  const [port,setPort] = useState('');
  const [checkingTls,setCheckingTls] = useState(false);
  const [tlsStatus,setTlsStatus] = useState('');
  const [transportAvailable,setTransportAvailable] = useState(false);
  const [liveBoardId,setLiveBoardId] = useState('');
  const nativeSecurity = demoLiveSecurity;
  useEffect(() => {
    let live = true;
    void controller.readState().then(value => {if (live) setLiveBoardId(value.documentId);},() => {if (live) setLiveBoardId('');});
    return () => {live=false;};
  },[controller]);
  useEffect(() => {
    let live = true;
    if (!demoLiveTransport) {setTransportAvailable(false);return () => {live=false;};}
    void demoLiveTransport.capabilities().then(raw => {
      const value = JSON.parse(raw);
      if (live) setTransportAvailable(value?.verifiedTls === true && value?.protectedPrivateKey === true && value?.loopbackOnly === true);
    }).catch(() => {if (live) setTransportAvailable(false);});
    return () => {live=false;};
  },[]);
  const adapter = React.useMemo(() => {
    if (!transportAvailable || !nativeSecurity || !demoLiveTransport || !demoPairingStore || !/^[a-f0-9]{64}$/.test(clientFingerprint) ||
        !/^[a-f0-9]{64}$/.test(serverFingerprint) || !/^\d{1,5}$/.test(port) || Number(port) < 1 || Number(port) > 65535) return null;
    try {return createMountedLiveAdapter({native:demoLiveTransport,security:nativeSecurity,store:demoPairingStore,
      controller,clientFingerprint,serverFingerprint,port:Number(port)});} catch {return null;}
  },[nativeSecurity,controller,clientFingerprint,serverFingerprint,port,transportAvailable]);
  const binding = React.useMemo(() => {
    const lifetime = {live:false};
    const control = createDemoLiveControl(adapter,controller,value => {if (lifetime.live) setState(value);});
    return {control,lifetime};
  },[adapter,controller]);
  const control = binding.control;
  useEffect(() => {
    active.current = true; binding.lifetime.live = true; setState(control.state);
    return () => {active.current = false; binding.lifetime.live = false; void control.stop().catch(() => {});};
  },[binding,control]);
  const invoke = (action:()=>Promise<void>) => {void action().catch(() => {});};
  const inspectCertificate = () => {
    if (!nativeSecurity || checkingCertificate || !/^[a-f0-9]{64}$/.test(clientFingerprint)) return;
    setCheckingCertificate(true); setCertificateStatus('');
    void nativeSecurity.inspectClientCertificate(clientFingerprint).then(value => {
      if (active.current) setCertificateStatus(value ? '本机证书通过私钥预检；连接仍不可用。' : '本机证书或私钥不满足要求。');
    },() => {if (active.current) setCertificateStatus('无法检查本机证书。');})
      .finally(() => {if (active.current) setCheckingCertificate(false);});
  };
  const checkTls = () => {
    const number = Number(port);
    if (!nativeSecurity || checkingTls || !/^[a-f0-9]{64}$/.test(clientFingerprint) ||
        !/^[a-f0-9]{64}$/.test(serverFingerprint) || !Number.isInteger(number) || number < 1 || number > 65535) return;
    setCheckingTls(true); setTlsStatus('');
    void nativeSecurity.probeLoopbackTls(clientFingerprint,serverFingerprint,'127.0.0.1',number).then(value => {
      if (active.current) setTlsStatus(value ? '本机 TLS 预检通过；画板连接仍不可用。' : '本机 TLS 预检失败。');
    },() => {if (active.current) setTlsStatus('无法完成本机 TLS 预检。');})
      .finally(() => {if (active.current) setCheckingTls(false);});
  };
  const unavailable = state.phase === 'unavailable';
  const inputsLocked = checkingTls || checkingCertificate || state.busy ||
    !['unavailable','off','error'].includes(state.phase);
  const text:Record<DemoLiveState['phase'],string> = {
    unavailable:'连接不可用：此 Windows 宿主尚未提供安全配对。',
    off:'已停止。选择配对后，需分别确认设备和当前画板。',
    confirm:'请通过可信渠道核对完整设备指纹，再确认配对。',
    paired:'设备已配对，当前画板尚未授权。',
    authorized:'当前画板已授权。',
    disconnected:'连接已断开；重新连接后需重新读取画板。',
    stopping:'正在停止连接…',
    error:'连接或安全检查失败，请停止后重试。',
  };
  return <DemoDialog title="设备连接" onClose={onClose}>
    <Text accessibilityLiveRegion="polite" style={styles.text}>{text[state.phase]}</Text>
    <TextInput accessibilityLabel="本机证书 SHA-256 指纹" style={styles.nameInput}
      autoCapitalize="none" autoCorrect={false} maxLength={64} value={clientFingerprint} editable={!inputsLocked}
      onChangeText={value => {setClientFingerprint(value.toLowerCase()); setCertificateStatus(''); setTlsStatus('');}} />
    <DemoButton label="检查本机证书" disabled={!nativeSecurity || inputsLocked || !/^[a-f0-9]{64}$/.test(clientFingerprint)}
      onPress={inspectCertificate} />
    {!!certificateStatus && <Text accessibilityLiveRegion="polite" style={styles.text}>{certificateStatus}</Text>}
    <TextInput accessibilityLabel="服务器证书 SHA-256 指纹" style={styles.nameInput}
      autoCapitalize="none" autoCorrect={false} maxLength={64} value={serverFingerprint} editable={!inputsLocked}
      onChangeText={value => {setServerFingerprint(value.toLowerCase()); setTlsStatus('');}} />
    <TextInput accessibilityLabel="本机端口" style={styles.nameInput} keyboardType="numeric" maxLength={5} editable={!inputsLocked}
      value={port} onChangeText={value => {setPort(value); setTlsStatus('');}} />
    <DemoButton label="检查本机 TLS" disabled={!nativeSecurity || inputsLocked ||
      !/^[a-f0-9]{64}$/.test(clientFingerprint) || !/^[a-f0-9]{64}$/.test(serverFingerprint) ||
      !/^\d{1,5}$/.test(port) || Number(port) < 1 || Number(port) > 65535} onPress={checkTls} />
    {!!tlsStatus && <Text accessibilityLiveRegion="polite" style={styles.text}>{tlsStatus}</Text>}
    {!!liveBoardId && <Text selectable style={styles.text}>{`当前画板标识：${liveBoardId}`}</Text>}
    {state.fingerprint && <Text selectable style={styles.text}>{state.fingerprint}</Text>}
    <DemoButton label="配对设备" disabled={state.busy || state.phase !== 'off'} onPress={() => invoke(control.begin)} />
    {state.phase === 'confirm' && <DemoButton label="确认设备指纹" disabled={state.busy} onPress={() => invoke(control.confirm)} />}
    <DemoButton label="授权当前画板" disabled={state.busy || !['paired','disconnected'].includes(state.phase)} onPress={() => invoke(control.grant)} />
    <DemoButton label="撤销画板授权" disabled={state.busy || !['authorized','disconnected'].includes(state.phase)} onPress={() => invoke(control.revokeBoard)} />
    <DemoButton label="撤销设备配对" disabled={state.busy || !['paired','authorized','disconnected'].includes(state.phase)} onPress={() => invoke(control.revokeDevice)} />
    <DemoButton label="停止连接" disabled={unavailable || state.phase === 'off' || state.phase === 'stopping'} onPress={() => invoke(control.stop)} />
    <DemoButton label="关闭" onPress={onClose} />
  </DemoDialog>;
}

function NumberField({label, value, onCommit, integerMax}: {
  label: string; value: number; onCommit: (value: number) => void; integerMax?: number;
}) {
  return (
    <Field label={label}>
      <ValueInput label={label} numeric value={String(value)} onCommit={value => {
        const number = Number(value);
        if (!value || !Number.isFinite(number)) return;
        if (integerMax !== undefined && (!Number.isInteger(number) || number < 1 || number > integerMax)) return;
        onCommit(number);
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
  const styles = useDemoStyles();
  return (
    <>
      <Text style={styles.text}>字体</Text>
      <View style={styles.wrappingGroup}>
        {resolveDemoFontChoices(fonts).map(({id, label}) => (
          <DemoButton key={id} label={label} active={id === value.font}
            onPress={() => onFormat({font: id})} />
        ))}
      </View>
      <View style={styles.wrappingGroup}>
        <NumberField label="字号" value={value.fontSize ?? 16} integerMax={cell ? 512 : 65536} onCommit={fontSize => onFormat({fontSize})} />
        <ColorField label="文字颜色" value={value.color ?? [0, 0, 0, 1]}
          onCommit={color => onFormat(() => ({color: parseColor(color, value.color?.[3] || 1)}))} />
      </View>
      <View style={styles.wrappingGroup}>
        {DEMO_TEXT_FORMATS.filter(({id}) => !cell || id === 'bold').map(({id,label}) => (
          <DemoButton key={id} label={label} active={value[id]} onPress={() => onFormat({[id]: !value[id]})} />
        ))}
      </View>
      <QuickChoices label="水平对齐" options={DEMO_TEXT_ALIGNMENTS} value={value.alignment} onChoose={alignment => onFormat({alignment})} />
    </>
  );
}

function TableFields({table, controller, apply}: {
  table: Table;
  controller: DemoController['table'];
  apply: (action: () => Promise<unknown>) => void;
}) {
  const styles = useDemoStyles();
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
  const styles = useDemoStyles();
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
  const styles = useDemoStyles();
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

function SelectionToolbar({selection, camera, viewport, topInset, bottomInset, leftInset=0, rightInset, menus, activeMenu, appearance,
  tableFill, textColor, onOpen, onDismiss, activeTrigger, popupRef, exitGroup, children, quick, compact, onQuickLayout}: {
  selection?: Selection;
  camera?: RuntimeState['camera'];
  viewport: LayoutRectangle;
  topInset: number;
  bottomInset: number;
  leftInset?: number;
  rightInset: number;
  menus: readonly SelectionMenu[];
  activeMenu?: SelectionMenu;
  appearance?: AppearanceSnapshot;
  tableFill?: {color: Color; mixed: boolean};
  textColor?: Color;
  onOpen: (menu: SelectionMenu) => void;
  onDismiss: (restoreFocus: boolean) => void;
  activeTrigger?: React.Ref<React.ElementRef<typeof Pressable>>;
  popupRef?: React.Ref<SelectionPopupHandle>;
  exitGroup?: ReactNode;
  children?: ReactNode;
  quick?: ReactNode;
  compact?: {maxQuickHeight: number};
  onQuickLayout: (height: number) => void;
}) {
  const styles = useDemoStyles();
  const colors = useDemoColors();
  const chrome = React.useContext(LandscapeChrome);
  const landscape = chrome !== null;
  const glass = React.useContext(GlassChrome);
  const mode = React.useContext(DemoTheme)?.paintMode ?? 'light';
  const railRadius = React.useContext(PillChrome) ? 999 : 9;
  const [size, setSize] = useState<[number, number]>();
  const [triggers, setTriggers] = useState<Partial<Record<SelectionMenu, number>>>({});
  const toolbarView = useRef<View>(null);
  const triggerViews = useRef<Partial<Record<SelectionMenu, View | null>>>({});
  const kind = selection ? resolveDemoSelectionToolbar(selection) : null;
  const {x: chromeX, y: chromeY, width, height} = viewport;
  const hasPorts = kind === 'shape' || kind === 'sticky' || kind === 'image';
  const safeLeft=8+leftInset;
  const safeRight=isWindows ? Math.max(safeLeft+1,width-rightInset-8) : width-8;
  // The iPad toolbar uses safe-area coordinates inside the full canvas.
  const groupScope = Boolean(exitGroup && selection?.groupScope);
  const position = selection && camera && size ? positionDemoShapeToolbar(
    groupScope ? selection.groupScopeBounds : selection.bounds,
    [camera.scale, 0, 0, camera.scale, camera.x - chromeX, camera.y - chromeY],
    [safeLeft, topInset, safeRight, height - bottomInset], size,
    {groupScope,gapBelow:hasPorts ? 44 : 24,panelSpace:chrome?.selectionMenuSpace},
  ) : null;
  const visible = Boolean(position);
  const menuWidth = Math.max(0, Math.min(activeMenu==='actions' ? 240 : chrome?.selectionMenuWidth ?? ui(264),
    isWindows ? safeRight-safeLeft : width-16));
  const leftOfSidebar = width - rightInset;
  const rightEdge = isWindows ? safeRight : (leftOfSidebar >= Math.max(menuWidth, size?.[0] ?? 0) + 16 ? leftOfSidebar : width) - 8;
  const left = position ? (isWindows ? Math.max(safeLeft,Math.min(position.x,rightEdge-(size?.[0] ?? 0)))
    : Math.min(position.x,rightEdge-(size?.[0] ?? 0))) : 0;
  const roomAbove = position ? position.y - topInset - 6 : 0;
  const roomBelow = position && size ? height - bottomInset - position.y - size[1] - 6 : 0;
  const preferAbove = landscape && !groupScope && activeMenu!=='actions'
    ? position?.placement === 'above' : roomAbove > roomBelow;
  const sidebarOverlap = !compact && rightInset > 0 && rightEdge > leftOfSidebar;
  const showsPosition = kind === 'ink' && selection?.actions[selectionAction.transform]?.available;
  const values = appearance?.values;
  const mixed = appearance?.mixed ?? [];
  const paint = {
    stroke: values?.strokeEnabled ? paintColor(values.stroke,mode) : 'transparent',
    fill: values && values.fillKind !== 'none' ? paintColor(values.fill,mode) : 'transparent',
  };
  const strokeMixed = (['stroke','strokeEnabled','strokeWidth','dash','strokeCap'] as const).some(field => mixed.includes(field));
  const fillKind = tableFill ? tableFill.mixed ? 'mixed' : tableFill.color[3] ? 'solid' : 'none'
    : mixed.includes('fillKind') || mixed.includes('fill') ? 'mixed' : values?.fillKind ?? 'none';
  const preview = (menu: SelectionMenu) => {
    if (!landscape) return undefined;
    if (menu === 'fill') return <FillChip kind={fillKind} paint={tableFill ? paintColor(tableFill.color,mode) : paint.fill} />;
    if (menu === 'stroke') return values?.strokeEnabled && !strokeMixed
      ? <StrokeChip line={demoLineStyle(values)} width={values.strokeWidth} paint={paint.stroke} />
      : <FillChip kind={strokeMixed ? 'mixed' : 'none'} paint={colors.disabled} />;
    return undefined;
  };
  const menuLabel = (menu: SelectionMenu) => menu === 'actions' ? 'More actions' : menu === 'alignment' ? '文字对齐'
    : landscape && menu === 'text' ? '文字格式'
      : landscape && menu === 'more' ? showsPosition ? '位置' : '外观' : DEMO_PARAMETER_SECTIONS[menu];
  const menuIcon = (menu: SelectionMenu): ButtonIcon => {
    if (menu === 'alignment') return 'alignment';
    if (menu === 'more' && showsPosition) return 'position';
    if (landscape && menu === 'more') return 'appearance';
    if (landscape && menu === 'text') return 'textFormat';
    if (landscape && menu === 'actions') return 'actions';
    return DEMO_PARAMETER_ICONS[menu];
  };
  const changeShape = landscape && kind === 'shape' && menus.some(menu => menu !== 'actions');
  const divider = <View style={[styles.chromeDivider, styles.selectionDivider]} />;
  const setTriggerPosition = (menu: SelectionMenu, x: number) =>
    setTriggers(current => current[menu] === x ? current : {...current, [menu]:x});
  const openMenu = (menu: SelectionMenu) => {
    const trigger = triggerViews.current[menu];
    if (hasNativePopup && trigger && toolbarView.current) {
      trigger.measureLayout(toolbarView.current, x => setTriggerPosition(menu, x));
    }
    onOpen(menu);
  };
  const controls = (
    <>
      {exitGroup}
      {changeShape && <>
        <DemoButton label="变换图形" description="当前 SDK 不支持变换选中对象的图形" icon="shape" variant="object" disabled />
        {divider}
      </>}
      {children}
      {menus.map(menu => {
        const leadingRule = landscape && (menu === 'actions' && (menus.length > 1 || !!children) ||
          menu === 'textColor' && changeShape);
        return <React.Fragment key={menu}>
          {leadingRule && divider}
          <View ref={hasNativePopup ? view => { triggerViews.current[menu] = view; } : undefined}
            collapsable={hasNativePopup ? false : undefined}
            onLayout={landscape && !hasNativePopup ? ({nativeEvent:{layout}}) => setTriggerPosition(menu, layout.x) : undefined}>
            <DemoButton label={menuLabel(menu)} icon={menuIcon(menu)} visual={preview(menu)}
              variant="object" indicator={menu === 'textColor' && textColor ? paintColor(textColor,mode)
                : !landscape && (menu === 'stroke' || menu === 'fill') ? paint[menu] : undefined}
              active={!landscape && activeMenu === menu} expanded={landscape ? activeMenu === menu : undefined}
              buttonRef={activeMenu === menu ? activeTrigger : undefined}
              onPress={() => openMenu(menu)} />
          </View>
        </React.Fragment>;
      })}
    </>
  );
  const menuLeft = chrome && activeMenu ? left + (triggers[activeMenu] ?? 0) + (chrome.cell - menuWidth) / 2 : left;
  const anchorLeft = Math.max(safeLeft, Math.min(menuLeft, rightEdge - menuWidth));
  const fallback = isAndroid && landscape && position && size && activeMenu
    ? tabletMenuFallback(position.selection, {
      left, width:size[0], menuWidth, menuLeft:anchorLeft, rightEdge, roomAbove, roomBelow, above:preferAbove,
    }) : undefined;
  const clampedMenuLeft = fallback?.left ?? anchorLeft;
  const above = fallback?.above ?? preferAbove;
  const roomForMenu = Math.max(0, above ? roomAbove : roomBelow);
  const measureToolbar = (width: number, height: number) => {
    if (width > 0 && height > 0)
      setSize(current => current?.[0] === width && current[1] === height ? current : [width, height]);
  };
  const windowsMenu = isWindows && !!quick && <ScrollView key={activeMenu} testID="demo-selection-menu" onAccessibilityEscape={() => onDismiss(true)}
    style={{flexGrow:0, maxHeight:Math.max(0, roomForMenu - 2)}}
    keyboardShouldPersistTaps="handled" contentContainerStyle={styles.quickContent}>
    <ChromeOptions.Provider value={landscape}>{quick}</ChromeOptions.Provider>
  </ScrollView>;
  if (hasNativePopup) {
    // Separate tight HWNDs leave the gap and the area beside the narrower panel to the canvas.
    return (
      <WindowsChromeLayout.Provider value={null}>
          <SelectionPopup ref={popupRef} windowTitle="选区工具栏" anchorX={left} anchorY={position?.y ?? 0}
            maxContentWidth={Math.max(1, isWindows ? safeRight-safeLeft : width-16)} maxContentHeight={Math.max(1, height - topInset - bottomInset)}
            cornerRadius={999} shown={visible} dismissOnEscape={!!activeMenu} onPopupEscape={() => onDismiss(true)}
            onPopupLayout={({nativeEvent}) => measureToolbar(nativeEvent.width, nativeEvent.height)}>
            <View ref={toolbarView} collapsable={false} testID="shape-toolbar"
              style={[styles.shapeToolbar, {position:'relative', alignSelf:'flex-start', boxShadow:undefined}]}
              onAccessibilityEscape={() => onDismiss(true)}>{controls}</View>
          </SelectionPopup>
          <SelectionPopup windowTitle="选区菜单" anchorX={clampedMenuLeft}
            anchorY={position && size ? (above ? position.y - 6 : position.y + size[1] + 6) : 0}
            anchorBottom={above} maxContentWidth={Math.max(1, menuWidth)} maxContentHeight={Math.max(1, roomForMenu)}
            cornerRadius={9} shown={visible && !!quick && roomForMenu > 0} dismissOnEscape={!!activeMenu}
            onPopupEscape={() => onDismiss(true)}>
            <View collapsable={false} style={[styles.shapeQuick, {position:'relative', alignSelf:'flex-start',
              width:menuWidth, maxHeight:roomForMenu, boxShadow:undefined}]}>
              {windowsMenu}
            </View>
          </SelectionPopup>
      </WindowsChromeLayout.Provider>
    );
  }
  return (
    <View pointerEvents={visible ? 'box-none' : 'none'} style={[StyleSheet.absoluteFill, styles.shapeOverlay,
      (activeMenu || sidebarOverlap) && styles.shapeOverlayExpanded]}>
      <ChromePanel testID="shape-toolbar" visible={visible} radius={landscape ? railRadius : 12}
        accessibilityElementsHidden={!visible} onAccessibilityEscape={() => onDismiss(true)}
        style={[styles.shapeToolbar, landscape && {borderRadius:railRadius}, glass && styles.glassSurface, {maxWidth: Math.max(0, width - 16)},
          position ? compact ? [styles.compactContextDock,{top:topInset}] : {top:position.y,left}
            : {opacity:0,top:0,left:0}]}
        onLayout={({nativeEvent:{layout}}) => measureToolbar(layout.width, layout.height)}>
        {glass && visible && <DemoGlassBackdrop cornerRadius={railRadius} />}
        {compact ? <ScrollView horizontal showsHorizontalScrollIndicator={!landscape}
          contentContainerStyle={styles.dockContent}>{controls}</ScrollView> : controls}
      </ChromePanel>
      {windowsMenu && visible && position && size && roomForMenu > 0 && (
        <ChromePanel radius={9}
          style={[styles.shapeQuick, {width:menuWidth, left:clampedMenuLeft, maxHeight:roomForMenu},
            above ? {bottom:height-position.y+6} : {top:position.y+size[1]+6}]}>
          {windowsMenu}
        </ChromePanel>
      )}
      {!!quick && position && size && !isWindows && (
        <ScrollView key={activeMenu} testID="demo-selection-menu" onAccessibilityEscape={() => onDismiss(true)}
          style={[styles.shapeQuick, {width:menuWidth}, compact ? {
          top:topInset+footerHeight+6, left:8, maxHeight:compact.maxQuickHeight,
        } : {left:clampedMenuLeft,maxHeight:roomForMenu},
        !compact && (above ? {bottom:height-position.y+6} : {top:position.y+size[1]+6})]}
          onLayout={compact ? ({nativeEvent:{layout}}) => onQuickLayout(layout.height) : undefined}
          keyboardShouldPersistTaps="handled" contentContainerStyle={styles.quickContent}>
          <ChromeOptions.Provider value={landscape}>{quick}</ChromeOptions.Provider>
        </ScrollView>
      )}
    </View>
  );
}

function ShapeFields({menu, appearance, radius, change}: {
  menu: ShapeMenu;
  appearance: AppearanceSnapshot;
  radius?: boolean;
  change: (patch: AppearancePatch | ((values: AppearanceValues) => AppearancePatch)) => void;
}) {
  const {values} = appearance;
  if (menu === 'stroke') {
    return (
      <>
        <DemoButton label="描边" active={values.strokeEnabled} onPress={() => change({strokeEnabled: !values.strokeEnabled})} />
        <ColorField label="描边色" value={values.stroke}
          onCommit={color => change(({stroke}) => ({stroke: parseColor(color, stroke[3] || 1), strokeEnabled: true}))} />
        <NumberField label={DEMO_APPEARANCE_RANGES.strokeWidth[0]} value={values.strokeWidth} integerMax={DEMO_APPEARANCE_RANGES.strokeWidth[2]}
          onCommit={strokeWidth => change({strokeWidth, strokeEnabled: true})} />
        <QuickChoices label="线型" options={DEMO_LINE_STYLES} value={demoLineStyle(values)}
          onChoose={line => change(({strokeWidth}) => ({...demoLineStylePatch(line, strokeWidth), strokeEnabled: true}))} />
      </>
    );
  }
  if (menu === 'fill') {
    return (
      <>
        <QuickChoices label="填充方式" options={DEMO_FILL_MODES} value={values.fillKind}
          onChoose={fillKind => change({fillKind})} />
        <ColorField label="填充色" value={values.fill}
          onCommit={color => change(({fill,fillKind}) => ({fill:parseColor(color,fill[3] || 1),
            ...(fillKind === 'none' && !appearance.mixed.includes('fillKind') ? {fillKind:'solid'} : {})}))} />
        {(values.fillKind === 'hachure' || values.fillKind === 'crosshatch') && (
          <>
            <NumberField label={DEMO_APPEARANCE_RANGES.gap[0]} value={values.gap} onCommit={gap => change({gap})} />
            <NumberField label={DEMO_APPEARANCE_RANGES.hatchWidth[0]} value={values.hatchWidth} onCommit={hatchWidth => change({hatchWidth})} />
            <NumberField label={DEMO_APPEARANCE_RANGES.angle[0]} value={values.angle} onCommit={angle => change({angle})} />
          </>
        )}
      </>
    );
  }
  return (
    <>
      <DemoButton label="手绘" active={values.enabled} onPress={() => change({enabled: !values.enabled})} />
      <RangeField range={DEMO_APPEARANCE_RANGES.roughness} value={values.roughness}
        onCommit={roughness => change({enabled: true, roughness})} />
      <NumberField label={DEMO_APPEARANCE_RANGES.opacity[0]} value={Number(values.opacity.toPrecision(8))}
        onCommit={opacity => change({opacity})} />
      {radius && <NumberField label="圆角半径" value={values.cornerRadius} onCommit={cornerRadius => change({cornerRadius})} />}
    </>
  );
}

type OpenDemoBoard = (current?: DemoController) => Promise<DemoController>;
type PrepareDemoBoard = (controller: DemoController) => Promise<void>;
export type ReplaceDemoBoard = (open: OpenDemoBoard, prepare?: PrepareDemoBoard) => Promise<void>;
type BoardStartup = {
  preset?: DemoDrawingPreset;
  prepare?: PrepareDemoBoard;
  resolve: () => void;
  reject: (error: unknown) => void;
};
type DemoBoardSession = {controller: DemoController; name: string; startup: BoardStartup};

type DemoCacheProfile = CacheProfileState['profile'];
type DemoDiagnosticState = {controller: DemoController; cache: CacheProfileState; message?: string; inline: boolean};
type RestoreDemoDiagnostic = (profile: DemoCacheProfile, board: DiagnosticBoard, message: string, inline?: boolean) => Promise<void>;
const InlineDiagnostics = React.createContext<{
  current?: DemoDiagnosticState;
  open: (controller: DemoController) => Promise<void>;
  restore: RestoreDemoDiagnostic;
} | null>(null);

function diagnosticsOptions(profile: DemoCacheProfile) {
  return profile === 'default' ? undefined : {cacheProfile: profile};
}

const openDefaultBoard: OpenDemoBoard = async current => {
  const cache = current && await current.diagnostics.readCacheProfile();
  return createDemoController({permission: 'localSingleUser', diagnostics: diagnosticsOptions(cache?.profile ?? 'default')});
};

async function waitForDemoSurface(controller: DemoController) {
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

async function checkDemoBoardIdle(controller: DemoController) {
  const state = await controller.readState();
  if (state.activeContacts || state.text.phase || state.pending?.intents.length || (await controller.readCrop()).active)
    throw new Error('请先完成画板上的手势或编辑');
}

export function AxiomDemoBoards({files, openBoard = openDefaultBoard, onOpenDiagnostics}: {
  files?: DemoFileHost;
  openBoard?: OpenDemoBoard;
  onOpenDiagnostics?: (controller: DemoController, replace: ReplaceDemoBoard) => void;
}) {
  const chromeTheme = useDemoTheme();
  const styles = demoStyles[chromeTheme.mode];
  const [boards, setBoards] = useState<DemoBoardSession[]>([]);
  const [current, setCurrent] = useState<DemoBoardSession>();
  const [staging, setStaging] = useState<DemoBoardSession>();
  const [error, setError] = useState('');
  const [diagnostic, setDiagnostic] = useState<DemoDiagnosticState>();
  const alive = useRef(false);
  const busy = useRef(false);
  const owned = useRef(new Set<DemoController>()).current;
  const active = useRef<DemoBoardSession | undefined>(undefined);

  async function stage(open: OpenDemoBoard, preset?: DemoDrawingPreset, prepare?: PrepareDemoBoard, replace = false) {
    if (busy.current) throw new Error('画板正在初始化，请稍候');
    busy.current = true;
    const previous = active.current;
    let candidate: DemoController | undefined;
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
      const next = {controller: candidate, name: replace ? previous?.name ?? '' : '', startup};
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
    void stage(openBoard, chromeTheme.preferences.preset).catch(cause => {if (alive.current) setError(errorMessage(cause));});
    return () => {
      alive.current = false;
      for (const controller of owned) void controller.close().catch(console.error);
      owned.clear();
    };
  // One owner for the lifetime of the host. New board requests use the current factory.
  // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const replace: ReplaceDemoBoard = (open, prepare) => stage(open, undefined, prepare, true);
  const diagnosticFiles = files ?? defaultFiles;
  const openProject = diagnosticFiles.pickProject ? async () => {
    const bytes = await diagnosticFiles.pickProject!();
    if (bytes === null) return;
    const project = readDemoProject(bytes);
    let missingFonts = 0;
    await stage(async () => createDemoController({
      permission: 'localSingleUser', documentId: project.manifest.documentId,
      restore: {bytes: project.snapshot, metadata: {
        documentRevision: project.manifest.documentRevision,
        recoveryFrontier: project.manifest.recoveryFrontier,
        checkpointDigest: project.manifest.checkpointDigest, resourceBinding: '1',
      }},
    }), undefined, async controller => { missingFonts = await prepareDemoProject(controller, project); });
    if (missingFonts) setError(`已打开工程，但 ${missingFonts} 个字体不可用，文字可能使用回退字体。`);
  } : undefined;
  const showDiagnostics = async (controller: DemoController, inline = false) => {
    if (onOpenDiagnostics) return onOpenDiagnostics(controller, replace);
    try {
      const cache = await controller.diagnostics.readCacheProfile();
      if (active.current?.controller === controller) setDiagnostic({controller, cache, inline});
    } catch (error) {
      setError(errorMessage(error));
    }
  };
  const restoreDiagnostic: RestoreDemoDiagnostic = async (profile, board, message, inline = false) => {
    await replace(async () => createDemoController({
      permission: 'localSingleUser', diagnostics: diagnosticsOptions(profile),
      ...await diagnosticRestoreOptions(board),
    }), async controller => {
      const cache = await controller.diagnostics.readCacheProfile();
      if (cache.profile !== profile) throw new Error('所选缓存档位未生效');
      const needsFonts = board.header.resources.some(resource => resource.builtinSha256);
      await restoreBoardResources(controller, board, needsFonts ? await diagnosticFiles.diagnosticFonts?.() : undefined);
      await restoreBoardView(controller, board.header);
    });
    const controller = active.current?.controller;
    if (controller) setDiagnostic({controller, cache: await controller.diagnostics.readCacheProfile(), message, inline});
  };
  const switchTo = async (next: DemoBoardSession) => {
    if (busy.current || !boards.includes(next)) throw new Error('画板暂不可切换');
    if (active.current === next) return;
    if (active.current) await checkDemoBoardIdle(active.current.controller);
    active.current = next;
    setCurrent(next);
    setError('');
  };
  return <View style={styles.root}><DemoTheme.Provider value={chromeTheme}>
    <InlineDiagnostics.Provider value={onOpenDiagnostics ? null : {
      current: diagnostic?.inline ? diagnostic : undefined,
      open: controller => showDiagnostics(controller,true), restore: restoreDiagnostic,
    }}>
    {[...boards, ...(staging && !boards.includes(staging) ? [staging] : [])].map(entry => {
      const visible = entry === current;
      const interactive = visible && !staging;
      const surfaceEnabled = entry === staging || visible && !(isWindows && staging);
      return <View key={demoControllerKey(entry.controller)} accessibilityElementsHidden={!visible}
        importantForAccessibility={visible ? 'auto' : 'no-hide-descendants'}
        {...(isWebDemo && !interactive ? {inert: true, 'aria-hidden': true} : {})}
        pointerEvents={interactive ? 'auto' : 'none'}
        style={[StyleSheet.absoluteFill, !visible && {opacity: 0}]}>
        <AxiomDemo controller={entry.controller} files={files} error={visible ? error : ''} setError={setError}
          surfaceEnabled={surfaceEnabled} startup={entry.startup}
          isCurrentBoard={() => active.current === entry && !busy.current}
          onNameChange={name => {entry.name = name;}}
          onCreateBoard={preset => stage(openBoard, preset)}
          onOpenProject={openProject}
          switchBoards={() => boards.map(board => ({
            key: demoControllerKey(board.controller), name: board.name, current: board === current,
            select: () => switchTo(board),
          }))}
          onOpenDiagnostics={() => {void showDiagnostics(entry.controller);}} />
      </View>;
    })}
    {!current && <Status text="正在创建会话…" error={error} />}
    </InlineDiagnostics.Provider>
    {diagnostic && !diagnostic.inline && <DiagnosticsDialog key={demoControllerKey(diagnostic.controller)} {...diagnostic} files={diagnosticFiles}
      restore={restoreDiagnostic} onClose={() => setDiagnostic(undefined)} />}
  </DemoTheme.Provider></View>;
}

// Only descendants of the inspector use these controls and surface tokens.
function DebugSegments<T extends string | number>({label, options, value, onChange, disabled, hideLabel}: {
  label:string; options:readonly {id:T; label:string}[]; value?:T;
  onChange:(id:T)=>void; disabled?:boolean; hideLabel?:boolean;
}) {
  const styles = useDemoStyles();
  const colors = useDemoColors();
  return <View style={{gap:6}}>
    {!hideLabel && <Text style={styles.hint}>{label}</Text>}
    <View accessibilityLabel={label} style={styles.debugSegment}>
      {options.map(option => {
        const selected = value === option.id;
        return <Pressable key={option.id} accessibilityRole="button" accessibilityLabel={option.label}
          accessibilityState={{selected,disabled}} disabled={disabled} onPress={()=>onChange(option.id)}
          style={({pressed})=>[styles.debugSegmentChoice, selected && {backgroundColor:colors.tint},
            pressed && {opacity:.7},disabled && styles.disabled]}>
          <Text style={[styles.text,{textAlign:'center'},selected && {color:colors.tintInk,fontWeight:'500'}]}>{option.label}</Text>
        </Pressable>;
      })}
    </View>
  </View>;
}

function DebugHeading({title, detail, icon}: {title:string; detail?:string; icon?:ButtonIcon}) {
  const styles=useDemoStyles(), colors=useDemoColors();
  return <View style={styles.debugLine}>
    {icon && <ChromeIcon icon={icon} color={colors.muted} size={15} />}
    <Text style={[styles.parameterHeading,{flex:1}]}>{title}</Text>
    {!!detail && <Text style={styles.hint}>{detail}</Text>}
  </View>;
}

function DebugDisclosure({label,children}: {label:string;children:ReactNode}) {
  const [open,setOpen]=useState(false);
  const styles=useDemoStyles(),colors=useDemoColors();
  return <View style={{gap:7}}>
    <Pressable accessibilityRole="button" accessibilityLabel={label} accessibilityState={{expanded:open}}
      onPress={()=>setOpen(v=>!v)} style={[styles.debugLine,{minHeight:30}]}>
      <Text style={[styles.parameterHeading,{flex:1}]}>{label}</Text>
      <ChromeIcon icon={open?'chevronUp':'chevron'} size={14} color={colors.muted}/>
    </Pressable>
    {open && children}
  </View>;
}

function DebugCacheProfile({profile, profiles, disabled, onChange}: {
  profile:CacheProfileState['profile']; profiles:readonly CacheProfileState['profile'][];
  disabled:boolean; onChange:(value:CacheProfileState['profile'])=>void;
}) {
  const [open,setOpen]=useState(false);
  const styles=useDemoStyles(), colors=useDemoColors();
  return <>
    <View style={styles.debugLine}>
      <Text style={[styles.hint,{flex:1}]}>缓存档位</Text>
      <Pressable accessibilityRole="button" accessibilityLabel={'缓存档位 · '+DEMO_CACHE_PROFILE_LABELS[profile]}
        accessibilityState={{expanded:open,disabled}} disabled={disabled}
        onPress={()=>setOpen(v=>!v)} style={[styles.debugStat,{width:'62%'}]}>
        <Text style={styles.text}>{DEMO_CACHE_PROFILE_LABELS[profile]}</Text>
        <ChromeIcon icon={open?'chevronUp':'chevron'} color={colors.muted} size={13} />
      </Pressable>
    </View>
    {open && <View style={styles.debugMenu}>{profiles.map(key=>
      <Pressable key={key} accessibilityRole="button" accessibilityLabel={DEMO_CACHE_PROFILE_LABELS[key]}
        accessibilityState={{selected:key===profile,disabled}} disabled={disabled}
        style={({pressed})=>[styles.debugStat,{backgroundColor:pressed || profile===key?colors.tint:colors.surface}]}
        onPress={()=>{setOpen(false);onChange(key);}}>
        <Text style={[styles.text,key===profile && styles.activeText]}>{DEMO_CACHE_PROFILE_LABELS[key]}</Text>
        {key===profile && <Text style={styles.activeText}>✓</Text>}
      </Pressable>)}</View>}
  </>;
}

function DiagnosticCacheUsage({controller}: {controller: DemoController}) {
  const styles = useDemoStyles();
  const [usage, setUsage] = useState<ReturnType<typeof demoUsageMetrics>>();
  useEffect(() => {
    let active = true;
    let timer: ReturnType<typeof setTimeout> | undefined;
    async function sample() {
      try {
        const value = await controller.diagnostics.readCacheUsage();
        if (!active) return;
        setUsage(demoUsageMetrics(value));
        timer = setTimeout(sample, 1000);
      } catch {
        if (active) setUsage([]);
      }
    }
    void sample();
    return () => {active = false; if (timer !== undefined) clearTimeout(timer);};
  }, [controller]);
  return <View style={styles.parameterSection}>
    <DebugHeading title="SDK 渲染占用" detail="MiB" />
    {usage?.length ? usage.map(({label,value})=><View key={label} style={styles.debugStat}>
      <Text style={styles.hint}>{label}</Text><Text style={styles.text}>{value}</Text>
    </View>) : <Text style={styles.hint}>{usage ? 'SDK 渲染占用暂不可读' : '正在读取 SDK 渲染占用…'}</Text>}
  </View>;
}

function DiagnosticsDialog({controller, cache, message, files, restore, onClose, video}: {
  controller: DemoController; cache: CacheProfileState; message?: string; files: DemoFileHost;
  restore: RestoreDemoDiagnostic;
  onClose?: () => void;
  video?: {inserted:boolean; toggle:()=>void};
}) {
  const styles = useDemoStyles();
  const [draft, setDraft] = useState(cache.profile);
  const [status, setStatus] = useState(message ?? '');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const running = useRef(false);
  const run = async (label: string, action: () => Promise<void>) => {
    if (running.current) return;
    running.current = true;
    setBusy(true);
    setStatus(label);
    setError('');
    try {
      await action();
    } catch (error) {
      setStatus('');
      setError(errorMessage(error));
    } finally {
      running.current = false;
      setBusy(false);
    }
  };
  const capture = async (compression?: DiagnosticCompression) => {
    await checkDemoBoardIdle(controller);
    return captureBoardBytes(controller, cache.profile, PixelRatio.get(), {
      fonts: await files.diagnosticFonts?.(), compression,
    });
  };
  const profiles = ['default', ...cache.supportedProfiles] as const;
  const content = <>
    <View style={styles.parameterSection}>
      <DebugHeading title="媒体工具" />
      <DemoButton label={video?.inserted ? '移除视频' : '插入视频'} icon="video" withLabel disabled={busy || !video}
        description={video ? undefined : '当前宿主未提供视频播放'} onPress={video?.toggle} />
    </View>
    <View style={styles.parameterSection}>
      <DebugHeading title="渲染缓存" />
      <DebugCacheProfile profile={draft} profiles={profiles} disabled={busy} onChange={setDraft}/>
      <Text style={styles.hint}>当前档位预算　·　每个渲染器，MiB</Text>
      <View style={styles.debugLine}>{demoCacheMetrics(cache.limits).map(({label,value})=>
        <View key={label} style={{flex:1}}>
          <Text style={styles.debugMetrics}>{value}</Text><Text style={styles.hint}>{label}</Text>
        </View>)}</View>
    </View>
    {!busy && <DiagnosticCacheUsage controller={controller} />}
    <View style={[styles.debugLine,styles.parameterSection]}>
      <Text style={[styles.hint,{flex:1}]}>重开画板后，撤销历史重新开始。</Text>
      <DemoButton label="应用并重开" primary disabled={busy || draft === cache.profile} onPress={() => {
        void run('正在用当前画板重开…', async () => {
          await restore(draft, await readBoardBytes(await capture()), '已应用缓存档位，撤销历史重新开始。', !onClose);
        });
      }} />
    </View>
    {(files.shareDiagnostic || files.pickDiagnostic) && <View style={styles.inkPreviewFields}>
      <DebugHeading title="诊断文件" detail=".axiom-debug" />
      <View style={styles.wrappingGroup}>
      {files.shareDiagnostic && <DemoButton label="导出诊断文件" disabled={busy} onPress={() => {
        void run('正在读取快照和资源…', async () => {
          await files.shareDiagnostic!(await capture(files.diagnosticCompression));
          setStatus('诊断文件分享已结束。');
        });
      }} />}
      {files.pickDiagnostic && <DemoButton label="导入诊断文件" disabled={busy} onPress={() => {
        void run('请选择诊断文件…', async () => {
          const bytes = await files.pickDiagnostic!();
          if (bytes === null) {
            setStatus('已取消导入。');
            return;
          }
          setStatus('正在校验诊断文件…');
          await restore(draft, await readBoardBytes(bytes, files.diagnosticCompression), '画板已恢复，撤销历史重新开始。', !onClose);
        });
      }} />}
      </View>
      <Text style={styles.hint}>导入后恢复画板、资源和视图，并重置撤销历史。</Text>
    </View>}
    {status ? <Text accessibilityLiveRegion="polite" style={styles.text}>{status}</Text> : null}
    {error ? <Text accessibilityLiveRegion="polite" style={styles.errorText}>{error}</Text> : null}
    {onClose && <View style={styles.dialogActions}><DemoButton label="关闭" disabled={busy} onPress={onClose} /></View>}
  </>;
  return onClose ? <DemoDialog title="画板诊断" onClose={() => {if (!running.current) onClose();}}>{content}</DemoDialog> : content;
}

export default function App({files}: {files?: DemoFileHost} = {}) {
  const chromeTheme = useDemoTheme();
  const styles = demoStyles[chromeTheme.mode];
  const Root = isIOS && !isIPad ? SafeAreaView : View;
  const extendsBehindStatusBar = isAndroid && Number(Platform.Version) >= 35;
  return <Root style={[styles.root, extendsBehindStatusBar && {paddingTop: StatusBar.currentHeight ?? 0}]}>
    <DemoTheme.Provider value={chromeTheme}>
      <StatusBar barStyle={chromeTheme.mode === 'dark' ? 'light-content' : 'dark-content'} />
      <AxiomDemoBoards files={files} />
    </DemoTheme.Provider>
  </Root>;
}

function DrawingPresetDialog({initial, apply, onClose, fonts}: {
  initial: DemoDrawingPreset;
  apply: (preset: DemoDrawingPreset) => Promise<void>;
  onClose?: () => void;
  fonts?: FontEntry[];
}) {
  const styles = useDemoStyles();
  const appearance = React.useContext(DemoTheme)?.paintMode ?? 'light';
  const [sketch, setSketch] = useState(initial !== 'standard');
  const [palette, setPalette] = useState<'warm' | 'blackWhite'>(initial === 'blackWhite' ? 'blackWhite' : 'warm');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const next = sketch ? palette : 'standard';
  let preview: ReturnType<typeof resolveDemoDrawingPreset> | undefined;
  if (fonts) {
    try { preview = resolveDemoDrawingPreset(next,fonts); }
    catch { /* The apply button reflects the currently loaded font catalog. */ }
  }
  const confirm = () => {
    if (busy) return;
    setBusy(true);
    setError('');
    void apply(next).then(() => { setBusy(false); onClose?.(); }, cause => {
      setBusy(false);
      setError(errorMessage(cause));
    });
  };
  if (!onClose) return <>
    <View style={styles.parameterSection}>
      <DebugHeading title="绘图风格"/>
      <DebugSegments label="绘图风格" hideLabel disabled={busy} value={sketch?'sketch':'standard'}
        options={[{id:'standard',label:DEMO_DRAWING_PRESETS.standard},{id:'sketch',label:DEMO_DRAWING_PRESETS.sketch}]}
        onChange={id=>setSketch(id==='sketch')} />
      {sketch && <DebugSegments label="手绘色调" disabled={busy} value={palette}
        options={(['warm','blackWhite'] as const).map(id=>({id,label:DEMO_DRAWING_PRESETS[id]}))}
        onChange={setPalette} />}
    </View>
    <View style={styles.inkPreviewFields}>
      <DebugHeading title="新建对象预览" />
      {preview ? <>
        {([['图形填充',preview.shape.fill],['连线描边',preview.connector.stroke]] as const).map(([label,paint])=>{
          const hex = paint && hexColor(demoBoardColor(paint,appearance));
          return <View key={label} style={styles.debugLine}>
            <Text style={[styles.hint,{flex:1}]}>{label}</Text>
            {hex && <View style={{backgroundColor:hex,width:label==='图形填充'?16:24,height:label==='图形填充'?16:4,borderRadius:3}}/>}
            <Text style={styles.text}>{hex?.toUpperCase() || '无'}</Text>
          </View>;
        })}
        <View style={styles.debugLine}>
          <Text style={[styles.hint,{flex:1}]}>文字字体</Text>
          <Text style={styles.text}>{fonts?.find(({id})=>id===preview.text.font)?.family ?? '—'}</Text>
        </View>
      </> : <Text style={styles.hint}>所需字体未加载</Text>}
      <Text style={styles.hint}>用于之后新建的图形、连线和独立文字。已有对象和画纸不变。</Text>
      {error && <Text accessibilityLiveRegion="polite" style={styles.errorText}>{error}</Text>}
      <DemoButton label={busy?'正在准备…':'应用绘图风格'} primary disabled={busy || !preview || next===initial} onPress={confirm}/>
      {next!==initial && <DemoButton label="取消更改" disabled={busy} onPress={()=>{
        setSketch(initial!=='standard');setPalette(initial==='blackWhite'?'blackWhite':'warm');
        setError('');
      }}/>}
    </View>
  </>;
  const content = <>
    <Field label="绘图风格">
      <DemoButton label={DEMO_DRAWING_PRESETS.standard} active={!sketch} disabled={busy} onPress={() => setSketch(false)} />
      <DemoButton label={DEMO_DRAWING_PRESETS.sketch} active={sketch} disabled={busy} onPress={() => setSketch(true)} />
    </Field>
    {sketch && <Field label="色调">
      {(['warm', 'blackWhite'] as const).map(value => <DemoButton key={value} label={DEMO_DRAWING_PRESETS[value]}
        active={palette === value} disabled={busy} onPress={() => setPalette(value)} />)}
    </Field>}
    {error && <Text accessibilityLiveRegion="polite" style={styles.hint}>{error}</Text>}
    <DemoButton label="取消" disabled={busy} onPress={onClose} />
    <DemoButton label={busy ? '正在准备…' : '创建'} primary disabled={busy} onPress={confirm} />
  </>;
  return <DemoDialog title={DEMO_BOARD_CHROME.create} onClose={() => {if (!busy) onClose();}}>{content}</DemoDialog>;
}

type BoardChoice = {key: string; name: string; current: boolean; select: () => Promise<void>};

type BoardDebugTab = DemoDebugTab | 'canvasResolution' | 'inkPreview';

const androidInkStatus: Record<NativeInkPreviewEvent['status'], string> = {
  unsupported: '当前设备使用 EGL 笔迹预览',
  unavailable: '厂商预览不可用，已使用 EGL 笔迹预览',
  disabled: '朗国加速层已关闭',
  detached: '等待画板挂载',
  starting: '正在初始化朗国加速层',
  ready: '朗国加速层已就绪',
};

const windowsInkStatus: Record<NativeInkPreviewEvent['status'], string> = {
  unsupported: '此版本不支持 Windows Ink，当前使用 Skia 预览',
  unavailable: 'Windows Ink 不可用，当前使用 Skia 预览',
  disabled: 'Windows Ink 已关闭，当前使用 Skia 预览',
  detached: '等待画板挂载',
  starting: '正在初始化 Windows Ink',
  ready: 'Windows Ink 已就绪，支持手指、触笔和鼠标。双指平移或缩放时不显示笔迹。',
};

function useInkBadge(preview: NativeInkPreview | undefined, brushId: DemoBrush['id'], alpha: number) {
  const [snapshot, setSnapshot] = useState<{owner: NativeInkPreview; event: NativeInkPreviewEvent}>();
  useEffect(() => {
    if (!preview) {
      setSnapshot(undefined);
      return;
    }
    return preview.subscribe(event => setSnapshot({owner:preview, event}));
  }, [preview]);
  return inkPreviewBadge(snapshot && snapshot.owner === preview ? snapshot.event : undefined, brushId, alpha);
}

type DemoInkSettings = AndroidInkPreviewSettings & WindowsInkPreviewSettings;

function useNativeInkSettings(preview?: NativeInkPreview<DemoInkSettings>) {
  const [current, setCurrent] = useState<NativeInkPreviewEvent<DemoInkSettings>>();
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const applying = useRef(false);
  useEffect(() => preview?.subscribe(setCurrent), [preview]);

  const apply = async (patch: Partial<DemoInkSettings>) => {
    if (!preview || applying.current) return;
    applying.current = true;
    setBusy(true);
    setError('');
    try {
      setCurrent(await preview.configure(patch));
    } catch (cause) {
      setError(errorMessage(cause));
    } finally {
      applying.current = false;
      setBusy(false);
    }
  };
  return {current, error, busy, apply};
}

function DebugPreviewPaint({color, choose, opacity}: {
  color:Color; choose:(hex:string)=>void; opacity:(value:number)=>void;
}) {
  const styles=useDemoStyles();
  const [palette,setPalette]=useState(false);
  const appearance=React.useContext(DemoTheme)?.paintMode ?? 'light';
  const hex=hexColor(demoBoardColor(color,appearance)).toUpperCase();
  return <>
    <View style={styles.debugLine}>
      <View style={[styles.debugStat,{paddingVertical:0,paddingHorizontal:6,gap:2}]}>
        <Pressable accessibilityRole="button" accessibilityLabel="预览颜色" accessibilityState={{expanded:palette}}
          hitSlop={4} onPress={()=>setPalette(v=>!v)}
          style={{backgroundColor:hex,height:17,width:17,borderRadius:4}}/>
        <ValueInput label="自定义预览色值" color value={hex} onCommit={choose}/>
      </View>
      <View style={{flex:1}}>
        <RangeField range={['预览不透明度',0,100,1]} value={Math.round(color[3]*100)}
          unit="%" liveInput inline onCommit={opacity}/>
      </View>
    </View>
    {palette && <QuickPalette label="预览颜色" color={color} none={false} ink
      onChoose={choose} onCustom={choose}/>}
  </>;
}

function PreviewDelayField({label, value, description, disabled, onChange}: {
  label: string; value: number; description?: string; disabled?: boolean; onChange: (ms: number) => void;
}) {
  return <RangeField range={[label, 0, 1000, 1]} unit=" ms" liveInput disabled={disabled}
    description={description} value={value} onCommit={onChange} onPreciseCommit={onChange} />;
}

function InkPreviewParameters({preview, children, holdMs, onChangeHold}: {
  holdMs?: number;
  onChangeHold: (value: number) => void;
  preview?: NativeInkPreview<DemoInkSettings>;
  children: ReactNode;
}) {
  const styles = useDemoStyles();
  const colors = useDemoColors();
  const {current, error, busy, apply} = useNativeInkSettings(preview);
  const roundPreview = current?.settings?.roundSkiaPreview;
  if (!children && roundPreview === undefined && holdMs === undefined) return null;
  return <View style={styles.parameterSection}>
    <DebugHeading title="笔迹预览" detail="仅预览" icon="ink" />
    {children}
    {roundPreview !== undefined && <Field label="圆头笔 Skia 预览" description={current?.status === 'unsupported'
      ? '当前设备仍使用 Skia 预览。此设置在原生预览接手时生效。'
      : '关闭后，原生预览接手时不再重复绘制。'}>
      <Switch accessibilityLabel="圆头笔 Skia 预览" value={roundPreview} disabled={busy}
        trackColor={{false:colors.edge, true:colors.selection}} thumbColor={colors.surface}
        onValueChange={roundSkiaPreview => void apply({roundSkiaPreview})} />
    </Field>}
    {holdMs !== undefined && <PreviewDelayField label="正式笔迹上屏后停留" value={holdMs}
      description="0–1000 毫秒。半透明笔迹不额外停留。" onChange={onChangeHold} />}
    {error && <Text accessibilityLiveRegion="polite" style={styles.errorText}>{error}</Text>}
  </View>;
}

function NativeInkPreviewControls({preview, brush}: {preview: NativeInkPreview<DemoInkSettings>; brush: BrushConfig | null}) {
  const status = isWindows ? windowsInkStatus : androidInkStatus;
  const title = isWindows ? 'Windows Ink 加速' : '朗国笔迹加速';
  const styles = useDemoStyles();
  const colors = useDemoColors();
  const {current, error, busy, apply} = useNativeInkSettings(preview);
  const settings = current?.settings;
  // Some hosts keep editable preferences even when the driver is unavailable.
  const adjustable = current && settings;
  const message = <Text style={styles.hint} accessibilityLiveRegion="polite">
    {current?.reason === 'requestFailed' ? '暂时无法读取加速状态，正在重试' :
      current ? status[current.status] : '正在读取加速层状态…'}
    {current?.reason === 'deviceUnsupported' ? ' · 设备不支持朗国加速' :
      current?.reason === 'driverUnavailable' ? ' · 驱动或预览图层不可用' :
      current?.reason === 'presenterUnavailable' ? ' · 系统笔迹图层不可用' : ''}
    {current?.recoveryCount ? ` · 已恢复 ${current.recoveryCount} 次` : ''}
  </Text>;
  if (!adjustable) return message;
  const strategy = isAndroid ? settings.refreshStrategy : undefined;
  const region = strategy === 'region';
  return <ParameterForm.Provider value>
    <View style={styles.parameterSection}>
      <View style={styles.debugLine}>
        <Text style={[styles.parameterHeading,{flex:1}]}>{title}</Text>
        <Switch accessibilityLabel={title} value={settings.enabled} disabled={busy}
          trackColor={{false:colors.edge,true:colors.selection}} thumbColor="#ffffff"
          onValueChange={enabled => void apply({enabled})} />
      </View>
      {message}
      {current.status==='unsupported' && <Text style={styles.hint}>以下设置仅在原生加速可用时生效。</Text>}
      {isWindows && settings.roundComposition !== undefined && <DebugSegments label="圆头笔合成方式" disabled={busy}
        options={[{id:'direct2d',label:'Direct2D'},{id:'inkPresenter',label:'系统 InkPresenter'}] as const}
        value={settings.roundComposition} onChange={roundComposition => void apply({roundComposition})} />}
      {strategy && <DebugSegments label="刷新策略" disabled={busy} value={strategy}
        options={[{id:'surface',label:'画板内刷新'},{id:'region',label:'局部直刷'}] as const}
        onChange={refreshStrategy => void apply({refreshStrategy})} />}
      {region && <Text style={styles.hint}>实验模式会在书写时暂时接管整屏，抬笔立即释放。</Text>}
      <DebugSegments label="适用笔型" disabled={busy} value={settings.brushMode}
        options={[{id:'round',label:'仅圆头笔'},{id:'allInk',label:'全部书写笔刷（实验）'}] as const}
        onChange={brushMode => void apply({brushMode})} />
      <Text style={styles.hint}>从下一笔生效。加速层使用简化线条预览，激光笔除外。</Text>
    </View>
    <View style={styles.parameterSection}>
      <DebugHeading title="预览外观" icon="appearance" />
      <Field label="预览笔宽"><Text style={styles.text}>跟随正式画笔{brush ? ` · ${Number(brush.size.toFixed(2))}` : ''}</Text></Field>
      <DebugSegments label="预览颜色" disabled={busy} value={settings.color === 'brush' ? 'brush':'fixed'}
        options={[{id:'brush',label:'跟随笔刷'},{id:'fixed',label:'自定义'}]}
        onChange={id=>void apply({color:id==='brush'?'brush':'#0866ff'})} />
      {settings.color !== 'brush' && <View style={[styles.debugStat,{justifyContent:'flex-start'}]}>
        <View style={[styles.swatch, {backgroundColor:settings.color}]} />
        <ValueInput label="预览颜色" description="请输入 #RRGGBB" value={settings.color} color disabled={busy}
          onCommit={color=>void apply({color:color as `#${string}`})} />
      </View>}
      <DebugSegments label="预览不透明度" disabled={busy} value={settings.opacity === 'brush' ? 'brush':'fixed'}
        options={[{id:'brush',label:'跟随笔刷'},{id:'fixed',label:'自定义'}]}
        onChange={id=>void apply({opacity:id==='brush'?'brush':.48})} />
      {settings.opacity !== 'brush' && <Field label="自定义值">
        <ValueInput label="预览不透明度（0–1）" numeric value={String(settings.opacity)} disabled={busy}
          onCommit={opacity=>void apply({opacity:opacity ? Number(opacity) : NaN})} />
        <Text style={styles.hint}>0–1</Text>
      </Field>}
    </View>
    <View style={styles.inkPreviewFields}>
      <DebugHeading title="显示与隐藏" />
      <PreviewDelayField label="落笔后显示延时" value={settings.showDelayMs} disabled={busy}
        onChange={showDelayMs=>void apply({showDelayMs})} />
      {region ? <>
        {([['抬笔后隐藏时机','抬笔时释放'],['隐藏前停留','不适用']] as const).map(([label,value])=>
          <Field key={label} label={label}>
            <ChromeIcon icon="lock" color={colors.muted} size={13} />
            <Text style={styles.hint}>{value}</Text>
          </Field>)}
        <Text style={styles.hint}>显示延时可设为 0–1000 毫秒。切回「画板内刷新」后恢复隐藏设置。</Text>
      </> : <>
        <DebugSegments label="抬笔后隐藏时机" value={settings.hideAfter} disabled={busy}
          options={[{id:'presented',label:'正式画面接手后'},{id:'lift',label:'抬笔后'}] as const}
          onChange={hideAfter=>void apply({hideAfter})} />
        <PreviewDelayField label="隐藏前停留" value={settings.hideDelayMs} disabled={busy}
          description="两项均为 0–1000 毫秒，可拖动或输入。"
          onChange={hideDelayMs=>void apply({hideDelayMs})} />
      </>}
    </View>
    {error && <Text style={styles.errorText} accessibilityLiveRegion="polite">{error}</Text>}
  </ParameterForm.Provider>;
}

const canvasResolutionPresets = [720, 900, 1080, 1440, 2160, 0];

function CanvasResolutionControls({controller, ready, width, height, displayScale}: {
  controller: DemoController;
  ready: boolean;
  width: number;
  height: number;
  displayScale: number;
}) {
  const styles = useDemoStyles();
  const [current, setCurrent] = useState<CanvasResolution>();
  const [readError, setReadError] = useState('');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const applying = useRef(false);
  useEffect(() => {
    if (!ready || !canvasResolution) return;
    let active = true;
    // Android's keyboard resizes the surface. Reading the new dimensions
    // must preserve any validation error from the value just submitted.
    void canvasResolution(controller).then(value => {
      if (!active || applying.current) return;
      setCurrent(value);
      setReadError('');
    }).catch(cause => { if (active) setReadError(errorMessage(cause)); });
    return () => { active = false; };
  }, [controller, ready, width, height, displayScale]);

  const applyLimit = async (limit: number) => {
    if (!current || !ready || !canvasResolution || applying.current) return;
    setError('');
    if (limit === current.limit) return;
    applying.current = true;
    setBusy(true);
    try {
      setCurrent(await canvasResolution(controller, {attachment: current.attachment, limit}));
      setReadError('');
    } catch (cause) {
      setError(errorMessage(cause));
    } finally {
      applying.current = false;
      setBusy(false);
    }
  };

  return <>
    <View style={styles.parameterSection}>
      <DebugHeading title="画布尺寸" detail="px" />
      {current && ready ? <View accessibilityLiveRegion="polite">
        <Field label="实际渲染"><Text style={styles.text}>{current.renderWidth} × {current.renderHeight}</Text></Field>
        <Field label="画布显示区域"><Text style={styles.text}>{current.windowWidth} × {current.windowHeight}</Text></Field>
      </View> : <Text style={styles.hint}>正在读取画布尺寸…</Text>}
    </View>
    <View style={styles.inkPreviewFields}>
      <DebugHeading title="渲染分辨率上限" />
      <View style={{gap:3}}>
        {[canvasResolutionPresets.slice(0,3),canvasResolutionPresets.slice(3)].map((presets,i)=>
          <DebugSegments key={i} hideLabel label="分辨率预设" disabled={busy || !current || !ready}
            options={presets.map(id=>({id,label:id ? id+'p':'原生'}))} value={current?.limit} onChange={limit=>void applyLimit(limit)} />)}
      </View>
      <Text style={styles.hint}>按画布比例缩放。选择原生可使用显示区域的全部像素。</Text>
      <Field label="自定义上限" description="输入 240–4320 之间的整数，按 Enter 或离开输入框后应用。">
      <ValueInput label="自定义分辨率上限" value={current?.limit ? String(current.limit) : ''}
        numeric disabled={busy || !current || !ready} onCommit={text => {
          const limit = Number(text);
          if (!/^\d+$/.test(text) || limit < 240 || limit > 4320) {
            setError('请输入 240–4320 之间的整数');
            return;
          }
          void applyLimit(limit);
        }} />
        <Text style={styles.hint}>p</Text>
      </Field>
    </View>
    {busy && <Text accessibilityLiveRegion="polite" style={styles.hint}>正在应用分辨率…</Text>}
    {(error || readError) ? <Text accessibilityLiveRegion="polite" style={styles.errorText}>{error || readError}</Text> : null}
  </>;
}

export function AxiomDemo({controller, files = defaultFiles, error, setError, onOpenDiagnostics, comments = [],
  surfaceEnabled = true, startup, isCurrentBoard, onCreateBoard, onOpenProject, onNameChange, switchBoards}: {
  controller: DemoController;
  files?: DemoFileHost;
  error: string;
  setError: (error: string) => void;
  onOpenDiagnostics?: () => void;
  comments?: readonly DemoComment[];
  surfaceEnabled?: boolean;
  isCurrentBoard?: () => boolean;
  startup?: BoardStartup;
  onCreateBoard?: (preset: DemoDrawingPreset) => Promise<void>;
  onOpenProject?: () => Promise<void>;
  onNameChange?: (name: string) => void;
  switchBoards?: () => BoardChoice[];
}) {
  const shellTheme = useDemoTheme();
  const paperView = React.useMemo(()=>createDemoPaperView(controller),[controller]);
  const initialTheme = useRef<DemoAppearance | undefined>(shellTheme.mode);
  const [paperTone,setPaperTone] = useState({appearance:shellTheme.mode,mode:shellTheme.mode});
  const showPaper = React.useCallback(({appearance,mode}:DemoPaperView)=>{
    setPaperTone(previous=>previous.appearance===appearance && previous.mode===mode ? previous : {appearance,mode});
  },[]);
  // Each retained board has its own Runtime and paper. Only the visible one
  // should drive the outer shell (including the native status bar).
  const chromeTheme = {...shellTheme,mode:paperTone.appearance,paintMode:paperTone.mode};
  const [viewport, setViewport] = useState<LayoutRectangle>({x: 0, y: 0, width: 0, height: 0});
  const [viewMounted, setViewMounted] = useState(true);
  const [windowsCanvasScale, setWindowsCanvasScale] = useState(0);
  const [densePreference, setDensePreference] = useState<boolean>();
  const [dockHidden, setDockHidden] = useState(false);
  const compactWindows = isWindows && (densePreference ?? windowsCanvasScale >= 1.75);
  const windowsChrome = useWindowsChromeLayout(isWindows && surfaceEnabled && viewMounted, windowsCanvasScale);
  const refreshWindowsChrome = isWindows ? windowsChrome.refresh : undefined;
  const [windowHeight, setWindowHeight] = useState(0);
  const [brushes, setBrushes] = useState<readonly DemoBrush[]>([]);
  const [rightChromeWidth, setRightChromeWidth] = useState(ui(156));
  const touch = useDemoTouchControls();
  const dockPreferenceKey='axiom.demo.windows-dock.v1';
  const [dockPreferences,setDockPreferences]=useState(()=>windowsDockPreferences(demoSettings.get(dockPreferenceKey)));
  const [pinEditing,setPinEditing]=useState(false);
  const [dockPositionMenu,setDockPositionMenu]=useState(false);
  const [dockDragging,setDockDragging]=useState(false);
  const [dockDragPoint,setDockDragPoint]=useState<{x:number;y:number}>();
  const dockDragStart=useRef({x:0,y:0});
  const [pinDragging,setPinDragging]=useState<{id:WindowsDockTool;x:number;y:number}>();
  const pinDragStart=useRef({x:0,y:0});
  const [resizePreview,setResizePreview]=useState<number>();
  const resizeStart=useRef(1),resizeCurrent=useRef(1),resizeLimit=useRef(9);
  const dockInner=useRef<View>(null);
  const dockHandle=useRef<View>(null);
  const pinViews=useRef<Partial<Record<WindowsDockTool,View|null>>>({});
  const windowsDock = windowsEditorDock(viewport.width,viewport.height,dockPreferences.edge,dockPreferences.pinned,
    resizePreview ?? dockPreferences.penSlots,rightChromeWidth,compactWindows);
  useEffect(()=>{
    if(!windowsDock.showHandle){setDockDragging(false);setDockDragPoint(undefined);setPinEditing(false);setResizePreview(undefined);}
  },[windowsDock.showHandle]);
  const saveDockPreferences=(patch:Partial<typeof dockPreferences>)=>{
    const next={...dockPreferences,...patch};setDockPreferences(next);demoSettings.set({[dockPreferenceKey]:next});
  };
  // Measure the app viewport in layout points, including on high-density Android displays.
  const chromeMode = demoChromeMode(Platform.OS, viewport.width, viewport.height, touch);
  const tabletLandscape = chromeMode === 'tablet';
  const landscape = chromeMode !== 'compact';
  const responsiveLayout = React.useMemo(() => landscape
    ? layoutDemoChrome(viewport.width, viewport.height, DEMO_LANDSCAPE_TOOLS.length, brushes.length, {
      editor:editorChrome, headerWidth:isWindows ? rightChromeWidth : editorChrome ? undefined : rightChromeWidth,
      touchFooter:touch ? demoLandscapeFooter(viewport.width, true) : undefined,
    }) : undefined, [landscape, viewport.width, viewport.height, brushes.length, rightChromeWidth, touch]);
  const chromeMetrics = responsiveLayout?.chrome ?? tabletChrome;
  const glassChrome = editorChrome && landscape && surfaceEnabled && chromeTheme.glassEnabled;
  const styles = (landscape ? landscapeStyles.get(chromeMetrics.cell) ?? demoStyles : demoStyles)[chromeTheme.mode];
  const chromeColors = (landscape ? landscapeTheme : DEMO_CHROME_THEME)[chromeTheme.mode];
  const shareImage = files.shareImage;
  const narrow = compactLayout(viewport.width,viewport.height);
  const {preferences} = chromeTheme;
  const {pill} = preferences;
  const [settingsOpen,setSettingsOpen] = useState(false);
  const [liveOpen,setLiveOpen] = useState(false);
  const localLive = useWindowsLoopbackLive(controller, surfaceEnabled && viewMounted, isCurrentBoard);
  useEffect(() => {if (!surfaceEnabled) setLiveOpen(false);},[surfaceEnabled]);
  const [build,setBuild] = useState<DemoBuildDetails>();
  const diagnosticsHost = React.useContext(InlineDiagnostics);
  const inlineDiagnostic = diagnosticsHost?.current?.controller === controller ? diagnosticsHost.current : undefined;
  const [debugTab, setDebugTab] = useState<BoardDebugTab>('parameters');
  const [cacheDiagnosticsAvailable, setCacheDiagnosticsAvailable] = useState(false);
  const [inkPreviewColor, setInkPreviewColor] = useState<Color | null>();
  const [inkPreviewHoldMs, setInkPreviewHoldMs] = useState<number>();
  const lastFixedInkPreviewColor = useRef<Color>([...DEMO_INK_PREVIEW_TINT]);
  const hasInlineDiagnostics = Boolean(diagnosticsHost);
  const diagnosticsAvailable = hasInlineDiagnostics && cacheDiagnosticsAvailable;
  const [dockMenu, setDockMenu] = useState<DockMenu>();
  useEffect(()=>{if(dockMenu!=='tools')setPinDragging(undefined);},[dockMenu]);
  const [mapPinned, setMapPinned] = useState(false);
  const [parametersOpen, setParametersOpen] = useState(false);
  const [parameterSection, setParameterSection] = useState<{name: ShapeMenu}>();
  const [quickHeight, setQuickHeight] = useState(0);
  const activeSelectionTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const boardTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const moreTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const shapeTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const zoomTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const mapTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const debugTrigger = useRef<React.ElementRef<typeof Pressable>>(null);
  const selectionPopupRef = useRef<SelectionPopupHandle>(null);
  const parameterScroll = useRef<ScrollView>(null);
  const parameterOffsets = useRef<Partial<Record<ShapeMenu, number>>>({});
  const [boardName, setBoardName] = useState('');
  const [drawingPreset, setDrawingPreset] = useState<DemoDrawingPreset>(startup?.preset ?? 'standard');
  const [creatingBoard,setCreatingBoard] = useState(false);
  const [switchDialog, setSwitchDialog] = useState<BoardChoice[]>();
  const prepared = useRef(false);
  const [renaming, setRenaming] = useState(false);
  const nameDraft = useRef('');
  const [pageTab, setPageTab] = useState<DemoPageTab>('pages');
  // Like the Web demo, allow one local marker without changing the host's comments.
  const [localComment,setLocalComment] = useState<DemoComment>();
  const [placingComment,setPlacingComment] = useState(false);
  const [videoAnchor,setVideoAnchor] = useState<{x:number;y:number;width:number}>();
  const pageComments = localComment ? [...comments,localComment] : comments;
  useEffect(() => {setLocalComment(undefined); setPlacingComment(false); setVideoAnchor(undefined);},[controller]);
  const [boardSummary, setBoardSummary] = useState<{key: string; value: BoardOverview}>();
  const [mapFrame, setMapFrame] = useState<{key: string; image: DemoMinimap | null}>();
  const [state, setState] = useState<RuntimeState>();
  const [showSlowCursor, setShowSlowCursor] = useState(true);
  const promptDrawing = useCommittedCursor(state, showSlowCursor);
  const slowDraw = useSlowDrawPresentation(surfaceEnabled && localLive?.state === 'connected' ? localLive.target?.connectionId : undefined,
    state, showSlowCursor);
  const [clearedInk, setClearedInk] = useState<string>();
  const inkPreview = surfaceEnabled && viewMounted ? demoInkPreview(controller) : undefined;
  const [importing, setImporting] = useState(false);
  const [roundModes, setRoundModes] = useState<ReturnType<typeof resolveDemoRoundModes>>([]);
  const [selectedBrushId, setSelectedBrushId] = useState<DemoBrush['id']>();
  const currentBrushId = useRef<DemoBrush['id'] | undefined>(undefined);
  const [brush, setBrush] = useState<BrushConfig | null>(null);
  const [preferredShape, setPreferredShape] = useState<Shape>('rectangle');
  const [shapeColors, setShapeColors] = useState(false);
  useEffect(()=>setShapeColors(false),[dockMenu]);
  const [background, setBackground] = useState<DocumentBackground>();
  const [exporting, setExporting] = useState(false);
  const [selectionContext, setSelectionContext] = useState<{key: string; selection: Selection; text: TextSnapshot}>();
  const [shapeMenu, setShapeMenu] = useState<{key: string; name: SelectionMenu}>();
  const [tableContext, setTableContext] = useState<{key: string; value: Table}>();
  const [connectorStyle, setConnectorStyle] = useState<{key: string; value: ConnectorStyle}>();
  const [editor, setEditor] = useState<TextSnapshot>();
  const [fonts, setFonts] = useState<FontEntry[]>([]);
  const [textDefaults, setTextDefaults] = useState<Awaited<ReturnType<DemoController['text']['readCreationDefaults']>>>();
  const [clipboard, setClipboard] = useState<Uint8Array>();
  const [appearance, setAppearance] = useState<{key: string; value: AppearanceSnapshot}>();
  const [appearanceRefresh, setAppearanceRefresh] = useState(0);
  const [imageContext, setImageContext] = useState<{key: string; image: SelectedImage; crop?: ImageCrop}>();
  const [imageRefresh, setImageRefresh] = useState(0);
  const [creationAppearance] = useState(() => createDemoCreationAppearance(controller.appearance));
  const [brushTray] = useState(() => createDemoBrushTray(controller, {
    read: key => {
      const saved=demoSettings.get(key);
      if(saved != null || !isWindows || !key.startsWith('axiom.demo.brush-color.'))return saved;
      const id=key.slice('axiom.demo.brush-color.'.length) as WindowsPenKind;
      const fallback=windowsPenDefaults[id];
      return fallback ? JSON.stringify(parseColor(fallback,1)) : saved;
    },
    write: (key,value) => demoSettings.set({[key]:value}),
  }));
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
      if (startup.preset) {
        if (files.readFont) await importDemoFonts(controller.text, files.readFont);
        await creationAppearance.applyPreset(startup.preset, controller.text);
      }
      await startup.prepare?.(controller);
      setFonts((await controller.text.fonts()).entries);
    })().then(startup.resolve, startup.reject);
  }, [controller, creationAppearance, files, startup, surfaceEnabled]);

  const initialized = state !== undefined;
  useEffect(() => {
    if (!initialized) return;
    let active = true;
    void (async () => {
      const info = await controller.readBuildInfo();
      if (!active) return;
      setBuild(info);
      const {features} = info;
      setCacheDiagnosticsAvailable(Boolean(features.diagnosticCacheProfiles));
      if (features.inkPreviewHold) {
        const ms = await controller.diagnostics.readInkPreviewHoldMs();
        if (!active) return;
        setInkPreviewHoldMs(ms);
      } else {
        setInkPreviewHoldMs(undefined);
      }
      if (!features.inkPreviewColor) return;
      const color = await controller.diagnostics.readInkPreviewColor();
      if (active) {
        if (color) lastFixedInkPreviewColor.current = color;
        setInkPreviewColor(color);
      }
    })().catch(cause => { if (active) setError(errorMessage(cause)); });
    return () => {active = false;};
  }, [controller, initialized, setError]);
  useEffect(() => {
    setDockMenu(undefined);
    setShapeMenu(undefined);
    setDebugTab('parameters');
    setMapPinned(false);
    setParametersOpen(false);
  }, [landscape]);
  useEffect(() => {
    if (inlineDiagnostic?.message) {
      setDebugTab('diagnostics');
      setParametersOpen(true);
    }
  }, [inlineDiagnostic, landscape]);
  useEffect(() => {
    if (!initialized) return;
    let mounted = true;
    void (async () => {
      try {
        const available = await controller.brushPresets();
        if (!mounted) return;
        const choices = resolveDemoBrushChoices(available);
        let config = await controller.readBrushConfig();
        if (!mounted) return;
        const current = currentBrushId.current;
        const first = !current && startup?.preset ? demoFirstPen(startup.preset) : undefined;
        const firstBrush = first && choices.find(p=>p.id===first.id);
        const activeBrush = firstBrush ?? (config
          ? choices.find(({id}) => id === current && DEMO_BRUSH_FAMILIES[id] === config?.family)
            ?? choices.find(({id}) => DEMO_BRUSH_FAMILIES[id] === config?.family)
          : choices[0]);
        if (firstBrush && first) {
          config = await brushTray.select(firstBrush);
          if (config?.size!==first.size) config = await brushTray.patch(firstBrush.id,()=>({size:first.size}));
        } else if (activeBrush) {
          config = config ? await brushTray.restoreColor(activeBrush.id,config) : await brushTray.select(activeBrush);
        }
        if (mounted) {
          setBrushes(choices);
          setRoundModes(resolveDemoRoundModes(available, choices.find(({id}) => id === 'round')));
          setBrush(config);
          currentBrushId.current = activeBrush?.id;
          setSelectedBrushId(activeBrush?.id);
        }
      } catch (error) {
        if (mounted) setError(errorMessage(error));
      }
    })();
    return () => {mounted = false;};
  }, [brushTray, controller, initialized, setError, startup]);

  const ready = surfaceEnabled && viewMounted && state?.surface.available === true;
  useEffect(() => {
    if (ready) shellTheme.setMode(paperTone.appearance);
  }, [ready,shellTheme.setMode,paperTone.appearance]);
  const creating = state?.creationMode === true;
  const tool = state?.tool ?? tools.ink.toolCode;
  const ink = !creating && tool === tools.ink.toolCode;
  const selecting = !creating && tool === tools.select.toolCode;
  const erasing = !creating && tool === tools.partialEraser.toolCode;
  const activeShape = creating ? shapeChoices.find(shape => shape.shapeCode === state.shape) : undefined;
  const activeInsert = creating && !activeShape && state.shape !== 5
    ? DEMO_INSERT_ITEMS.find(item => item.shapeCode === state.shape) : undefined;
  const eraser = state?.eraserMode === 2 ? 'partialEraser' : 'objectEraser';
  const selectedCount = state?.selected.length ?? 0;
  useEffect(() => {
    if (!landscape && !selectedCount && dockMenu === 'objects') setDockMenu(undefined);
  },[selectedCount,landscape,dockMenu]);
  const viewBasis = state ? [state.target.viewEpoch, state.target.attachmentEpoch].join(':') : '';
  const appearanceKey = ready && state && (creating || (selecting && selectedCount > 0))
    ? (creating ? `shape:${state.shape}:${viewBasis}`
      : `selection:${state.selectionRevision}:${state.generation}:${viewBasis}:${state.text.phase}`)
    : undefined;
  const activeContacts = state?.activeContacts;
  const boardKey = state ? [state.documentId, state.target.runtimeEpoch, state.generation].join(':') : '';
  const overview = boardSummary?.key === boardKey ? boardSummary.value : undefined;
  const mapOpen = landscape ? mapPinned && !dockMenu && !parametersOpen : dockMenu === 'map';
  const mapSize = landscape ? DEMO_LANDSCAPE_MINIMAP_SIZE : DEMO_MINIMAP_SIZE;
  const mapKey = `${boardKey}:${mapSize.width}`;
  const minimap = mapFrame?.key === mapKey ? mapFrame.image : undefined;
  const wantsOverview = mapOpen || (dockMenu === 'navigator' && pageTab === 'sections');
  const presentedGeneration = state?.lastCommit.presentedGeneration;
  const generation = state?.generation;
  const editingGesture = Boolean(activeContacts || state?.pending?.intents.length);
  const lastPaperRead = useRef('');
  useEffect(() => {
    if (!ready || editingGesture || lastPaperRead.current === boardKey) return;
    let active = true;
    void paperView.refresh(initialTheme.current).then(view=>{
      if (!active) return;
      initialTheme.current=undefined;
      lastPaperRead.current=boardKey;
      showPaper(view);
    }).catch(cause=>{if (active) setError(errorMessage(cause));});
    return () => {active=false;};
  },[ready,editingGesture,boardKey,paperView,showPaper,setError]);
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
    const options = demoMinimapRequest(overview.bounds, overview.generation, mapSize);
    if (!options) return;
    let current = true;
    void controller.exportImage(options).then(({bounds, bytes, mimeType}) => {
      if (current) setMapFrame({key: mapKey, image: {bounds, uri: `data:${mimeType};base64,${encodeImageBytes(bytes)}`}});
    }).catch(() => { if (current) setMapFrame({key: mapKey, image: null}); });
    return () => { current = false; };
  }, [controller, mapOpen, ready, editingGesture, mapKey, mapSize, overview, minimap]);
  const selectionKey = ready && selecting && state
    ? appearanceKey ?? `scope:${viewBasis}:${state.selectionRevision}:${state.generation}`
    : undefined;
  // Keep an open Windows menu on the same objects through a surface resize.
  const shapeTargetKey = selectionKey && state
    ? [state.primary, isWindows ? state.selected.join(',') : state.selectionRevision, state.table.rowId, state.table.columnId,
      isWindows ? state.target.runtimeEpoch : state.target.attachmentEpoch].join(':') : undefined;
  const textSession = ready && state?.text.phase ? state.text.session : undefined;
  const creatingText = !creating && tool === tools.text.toolCode && !textSession;
  const parameterScope = selecting && selectedCount ? `${state?.primary}:${selectedCount}` : creating ? `shape:${state.shape}` : `tool:${tool}`;
  useEffect(() => {
    setParameterSection(undefined);
    parameterScroll.current?.scrollTo({y:0, animated:false});
  }, [parameterScope]);
  useEffect(() => {
    if (!parametersOpen || !parameterSection) return;
    const frame = requestAnimationFrame(() => {
      parameterScroll.current?.scrollTo({y:parameterOffsets.current[parameterSection.name] ?? 0, animated:false});
    });
    return () => cancelAnimationFrame(frame);
  }, [parametersOpen, parameterSection]);
  const inspected = selectionKey && selectionContext?.selection.primary === state?.primary &&
    selectionContext?.selection.selectionRevision === state?.selectionRevision ? selectionContext : undefined;
  const selection = inspected?.selection;
  const imageKey = selection?.kind === 2 && selection.count === 1 && state
    ? `${state.primary}:${state.selectionRevision}:${state.generation}:${state.target.attachmentEpoch}`
    : undefined;
  const selectedKind = selection ? resolveDemoSelectionToolbar(selection) : null;
  const floatingKind = selectedKind ?? (selection?.count && selection.bounds ? 'selection' : null);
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
    if (!ready || !parametersOpen || !creatingText) return;
    let active = true;
    void controller.text.readCreationDefaults().then(value => {if (active) setTextDefaults(value);})
      .catch(error => {if (active) setError(errorMessage(error));});
    return () => {active = false;};
  }, [controller, ready, parametersOpen, creatingText, setError]);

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
    if (isWebDemo || !textSession) {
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
  const changeInkPreviewColor = (resolve: () => Color | null) => run(async () => {
    const applied = await controller.diagnostics.setInkPreviewColor(resolve());
    if (applied) lastFixedInkPreviewColor.current = applied;
    setInkPreviewColor(applied);
  });
  const penOptions = (menu?: DockMenu) => menu === 'brush' || menu === 'inkWidth' || menu === 'eraserTray';
  const toggleDock = (menu: DockMenu, activate?: () => void) => {
    setPlacingComment(false);
    if (landscape) setShapeMenu(undefined);
    if (isWindows && dockMenu !== menu) setParametersOpen(false);
    setDockMenu(open => open !== menu ? menu : landscape && penOptions(menu) ? 'pens' : undefined);
    activate?.();
  };
  const choose = (action: () => void) => {
    setPlacingComment(false);
    if (landscape) setShapeMenu(undefined);
    setDockMenu(undefined);
    action();
  };
  const selectTool = (name: Tool) => run(() =>
    name === 'partialEraser' || name === 'objectEraser'
      ? selectDemoEraser(controller, name) : controller.selectTool(name));
  const eraserSize = demoEraserSize(state);
  const setEraserSize = (diameter:number) => run(async () => {
    const current = await controller.readState();
    if (current.tool === 2 && !current.creationMode && current.eraserMode === 2)
      await controller.setEraser({mode:current.eraserMode, diameter});
  });
  const undoClear = clearedInk && clearedInk === demoClearKey(state) ? clearedInk : undefined;
  const clearDisabled = !ready || !!state?.activeContacts || !!state?.pending?.intents.length ||
    (!undoClear && !state?.inkStrokeCount);
  const clearAction = () => run(async () => setClearedInk(await demoClearInk(controller,undoClear)));
  const selectShape = (name: Shape) => run(async () => {
    await controller.selectShape(name);
    await creationAppearance.select(name);
    setAppearanceRefresh(revision => revision + 1);
    if (shapeChoices.some(shape => shape.id === name)) setPreferredShape(name);
  });
  const activateBrush = async (preset: DemoBrush) => {
    const config = await brushTray.select(preset, currentBrushId.current);
    currentBrushId.current = preset.id;
    setSelectedBrushId(preset.id);
    setBrush(config);
    await controller.selectTool('ink');
  };
  const selectBrush = (preset:DemoBrush) => run(() => activateBrush(preset));
  const changeBrush = (makePatch: (config: BrushConfig) => Partial<InkBrushConfig> | null) => run(async () => {
    setBrush(await brushTray.patch(currentBrushId.current,makePatch));
  });
  const changeBrushColor = (value: string) => {
    changeBrush(config => {
      const color = parseColor(value, config.color[3]);
      return {color};
    });
  };
  const visibleInk = brush && demoBoardColor(brush.color,chromeTheme.paintMode);
  const cursorColor = visibleInk && hexColor(visibleInk);
  const brushCursor = React.useMemo<DemoPenCursor | undefined>(() => {
    if (!ready || textSession || crop) return;
    // Native selection hosts own hover while handles are visible. Their default
    // arrow must still be able to change to a resize or rotate cursor.
    if (selecting && selectedCount && !isWebDemo && !isAndroid) return;
    const mode=chromeTheme.mode;
    if (ink && selectedBrushId && cursorColor) return {id:selectedBrushId, color:cursorColor, mode};
    const id=creating || tool===tools.text.toolCode ? 'place' : erasing ? 'eraser' : selecting ? 'select'
      : tool===tools.hand.toolCode ? (activeContacts ? 'grabbing' : 'hand') : undefined;
    if (id) return {id,mode,color:'#000000'};
  },[ready,ink,erasing,textSession,crop,selectedBrushId,cursorColor,chromeTheme.mode,creating,tool,selecting,selectedCount,activeContacts]);
  const brushColorField = (label: string, description?: string) => brush && (
    <ColorField label={label} description={description} value={brush.color} onCommit={changeBrushColor} />
  );
  const changeRoundMode = (mode: 1 | 2) => run(async () => {
    const preset = roundModes.find(({id}) => id === mode);
    const previous = await controller.readBrushConfig();
    if (!preset || !previous || previous.roundMode === mode) return;
    await controller.selectBrush(preset.profileId, preset.revision);
    const config = await controller.readBrushConfig();
    if (!config) return;
    await controller.setBrushConfig({...config, color:previous.color, opacity:previous.opacity, size:previous.size});
    setBrush(await controller.readBrushConfig());
  });
  const zoom = (factor: number, absolute = false) => run(async () => {
    const {camera, surface} = await controller.readState();
    await controller.zoomAt(surface.width / 2, surface.height / 2, absolute ? factor : camera.scale * factor);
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
        else {
          await controller.importImage(image.bytes,image.mime);
        }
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
  const changeTextDefaults = (patch: Partial<NonNullable<typeof textDefaults>>) => run(async () => {
    const current = await controller.readState();
    if (current.creationMode || current.tool !== tools.text.toolCode || current.text.phase) return;
    await controller.text.setCreationDefaults({...await controller.text.readCreationDefaults(), ...patch});
    setTextDefaults(await controller.text.readCreationDefaults());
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
  const brushControls = resolveDemoBrushControls(brush, selectedBrushId);
  const brushField = (field: DemoBrushRange) => {
    if (!brush) return null;
    const range = DEMO_BRUSH_RANGES[field];
    const [, max] = demoBrushFieldBounds(field, brush);
    const value = field === 'colorAlpha' ? brush.color[3]
      : field === 'markerAngle' ? brush.markerAngle * 180 / Math.PI : brush[field];
    const commit = (next: number) => changeBrush(config => demoBrushFieldPatch(config, field, next));
    return <RangeField key={field}
      range={field === 'minWidthRatio' ? [range[0], range[1], max, range[3]] : range}
      description={DEMO_BRUSH_DESCRIPTIONS[field]}
      value={value} disabled={!ready} onCommit={commit} onPreciseCommit={commit} />;
  };
  const brushChoice = brushes.find(({id}) => id === selectedBrushId);
  const brushWidths = selectedBrushId ? DEMO_LANDSCAPE_BRUSH_WIDTHS[selectedBrushId] : undefined;
  const widthLevels = selectedBrushId==='pencil' && drawingPreset!=='standard'
    ? [1,2,3,5,12] : brushWidths?.map(option=>option.id) ?? [];
  const toolName = creating
    ? shapes[state?.shape ?? -1]
    : erasing ? dockLabels.eraser : DEMO_DRAWING_TOOLS.find(choice => choice.toolCode === tool)?.label;
  const structuralTool = creating && [6, 7].includes(state.shape);
  const fillAvailable = style?.writable && (creating ? !connectorTool && !structuralTool : style.fillEligible.length > 0);
  const strokeAvailable = style?.writable && (creating ? !structuralTool : style.strokeEligible.length > 0);
  const radiusAvailable = style?.writable && (connectorTool || floatingKind === 'connector' ? connectors?.routing === 2
    : creating ? [0, 2].includes(state.shape) : style.radiusEligible.length > 0);
  const unlockOnly = can('unlock');
  const actionsAvailable = ready && selectedCount > 0 && !textSession && !crop && !activeContacts &&
    (can('delete') || can('order') || can('lock') || can('unlock') || can('group') || can('ungroup') ||
      selection?.kind === 9 && can('transform') || Boolean(clipboard));
  const canFormatText = can('transform') && (hasShapeText || editsObjectText && inspected?.text.hasText);
  const tableCellText = table?.editable && cellTarget && selectedCell?.text ? selectedCell : undefined;
  const selectedFormat = tableCellText?.format ?? (canFormatText ? inspected?.text.format : undefined);
  const selectedFormatMixed = tableCellText ? tableCellText.mixedFormat : inspected?.text.mixedFormat;
  const editableObjectText = can('transform') && (editsObjectText || hasShapeText || floatingKind === 'shape');
  const menus: SelectionMenu[] = [];
  const hasFill = fillAvailable || floatingKind === 'table' && table?.editable;
  if (landscape && hasFill) menus.push('fill');
  if (strokeAvailable && floatingKind !== 'table') menus.push('stroke');
  if (connectors && floatingKind === 'connector') menus.push('routing');
  if (!landscape && hasFill) menus.push('fill');
  if (!landscape || style?.writable && (floatingKind !== 'table' || strokeAvailable) ||
      can('size') || selectedImage?.editable || table?.editable)
    menus.push('more');
  if (landscape && selectedFormat) {
    menus.push('textColor','text','alignment');
  } else if (!landscape && (editsObjectText || hasShapeText || tableCellText)) {
    menus.push('text');
  }
  if (actionsAvailable) menus.push('actions');
  const activeShapeMenu = shapeMenu && shapeMenu.key === shapeTargetKey && floatingKind && menus.includes(shapeMenu.name)
    && !textSession && !crop && !activeContacts && !unlockOnly
    ? shapeMenu.name : undefined;
  const copyObjects = async (cut: boolean) => {
    const copied = await controller.copySelection();
    setClipboard(copied.bytes);
    if (cut) await controller.cutSelection(copied.stamp);
  };
  const copy = (cut: boolean) => actOnSelection(()=>copyObjects(cut), true);
  const objectsSelected = Boolean(selection?.count);
  const footerVisible = landscape && (!floatingKind || !selection?.bounds) && ready && !textSession && !crop && !activeContacts &&
    !selection?.groupScope && (objectsSelected || Boolean(clipboard));
  const objectSize = can('size') && selection?.count === 1 && floatingKind !== 'image' && (
    <>
      <NumberField label="宽" value={selection.width}
        onCommit={width => actOnSelection(() => controller.resizeSelection(width, selection.height))} />
      <NumberField label="高" value={selection.height}
        onCommit={height => actOnSelection(() => controller.resizeSelection(selection.width, height))} />
    </>
  );
  const inkPosition = floatingKind === 'ink' && can('transform') && selection?.transform;
  const moveInk = (axis:4|5, value:number) => actOnSelection(async () => {
    const current = await controller.readSelection();
    if (current.transform) {
      current.transform[axis] = value;
      await controller.transformSelection(current.transform);
    }
  });
  const groupCommands = <>
    {can('group') && <DemoButton label="组合" icon="group" withLabel variant={landscape ? 'object' : undefined}
      onPress={() => actOnSelection(() => controller.group(), true)} />}
    {can('ungroup') && <DemoButton label="取消组合" icon="ungroup" withLabel variant={landscape ? 'object' : undefined}
      onPress={() => actOnSelection(() => controller.ungroup(), true)} />}
  </>;
  type ObjectCommand = keyof typeof DEMO_OBJECT_MENU;
  const selectionCommandsById: Partial<Record<ObjectCommand,()=>void>> = {};
  if (can('delete')) {
    selectionCommandsById.copy=()=>copy(false);
    selectionCommandsById.duplicate=()=>actOnSelection(()=>controller.duplicateSelection(),true);
    selectionCommandsById.cut=()=>copy(true);
    selectionCommandsById.delete=()=>actOnSelection(()=>controller.deleteSelection(),true);
  }
  if (can('order')) {
    selectionCommandsById.front=()=>actOnSelection(()=>controller.orderSelection(true),true);
    selectionCommandsById.back=()=>actOnSelection(()=>controller.orderSelection(false),true);
  }
  if (can('lock')) selectionCommandsById.lock=()=>actOnSelection(()=>controller.lockSelection(true),true);
  if (can('unlock')) selectionCommandsById.unlock=()=>actOnSelection(()=>controller.unlockSelection(),true);
  if (state && can('transform') && !selection?.groupScope) {
    selectionCommandsById.section=()=>actOnSelection(()=>controller.wrapInSection({
      objects:[...state.selected],title:'Section',generation:state.generation,selectionRevision:state.selectionRevision,
    }),true);
  }
  if (selection?.kind===9 && can('transform')) selectionCommandsById.enter=()=>actOnSelection(()=>controller.enterGroup(),true);
  if (clipboard && !unlockOnly) selectionCommandsById.paste=()=>actOnSelection(()=>controller.pasteObjects(clipboard),true);
  if (floatingKind==='shape' && editableObjectText && !hasShapeText) selectionCommandsById.edit=editSelectedText;
  // Shortcut sequences can outpace the menu's async selection snapshot.
  // Check capabilities again on the action queue before applying each command.
  useDemoObjectKeys(ready && selecting && selectedCount && !textSession && !crop && !activeContacts
    ? key=>run(async()=>{
      const current=await controller.readSelection();
      if (!current.count || (await controller.text.read()).phase) return;
      const capability=key==='front'||key==='back'?'order':'delete';
      if (!current.actions[selectionAction[capability]]?.available) return;
      switch(key){
        case 'copy': await copyObjects(false); break;
        case 'cut': await copyObjects(true); break;
        case 'paste': if (clipboard) await controller.pasteObjects(clipboard); break;
        case 'duplicate': await controller.duplicateSelection(); break;
        case 'front': case 'back': await controller.orderSelection(key==='front'); break;
        case 'delete': await controller.deleteSelection(); break;
      }
      setShapeMenu(undefined);
    }) : undefined);
  const menuActions=(Object.keys(DEMO_OBJECT_MENU) as ObjectCommand[]).map(icon=>{
    const action=selectionCommandsById[icon];
    if(!action)return null;
    const [label,shortcut]=DEMO_OBJECT_MENU[icon];
    return <Pressable key={icon} accessibilityRole="button" accessibilityLabel={label} onPress={action}
      style={({pressed})=>({flexDirection:'row',alignItems:'center',gap:10,minHeight:touch?44:35,paddingHorizontal:9,
        borderRadius:7,backgroundColor:pressed?chromeColors.tint:'transparent'})}>
      <ChromeIcon icon={icon} size={17} color={chromeColors.ink}/>
      <Text style={{flex:1,color:chromeColors.ink,fontSize:13,fontWeight:'500'}}>{label}</Text>
      {!!shortcut && <Text style={{fontSize:11,color:chromeColors.muted}}>{shortcut}</Text>}
    </Pressable>;
  });
  const objectActions = (
    <>
      {floatingKind === 'shape' && editableObjectText && !hasShapeText &&
        <DemoButton label="编辑文字" icon="edit" onPress={editSelectedText} />}
      {can('delete') && <DemoButton label="拷贝" icon={landscape ? 'copy' : undefined} onPress={() => copy(false)} />}
      {!unlockOnly && (can('delete') || clipboard) && (
        <DemoButton label="粘贴" icon={landscape ? 'paste' : undefined} disabled={!clipboard}
          description={clipboard ? undefined : '当前画板没有复制的对象'} onPress={() => {
          if (clipboard) run(() => controller.pasteObjects(clipboard));
        }} />
      )}
      {can('delete') && (
        <>
          <DemoButton label="复制副本" icon={landscape ? 'duplicate' : undefined}
            onPress={() => actOnSelection(() => controller.duplicateSelection(), true)} />
          <DemoButton label="剪切" icon={landscape ? 'cut' : undefined} onPress={() => copy(true)} />
        </>
      )}
      {can('order') && (
        <>
          <DemoButton label="置顶" icon={landscape ? 'front' : undefined}
            onPress={() => actOnSelection(() => controller.orderSelection(true), true)} />
          <DemoButton label="置底" icon={landscape ? 'back' : undefined}
            onPress={() => actOnSelection(() => controller.orderSelection(false), true)} />
        </>
      )}
      {can('lock') && <DemoButton label="锁定" icon={landscape ? 'lock' : undefined}
        onPress={() => actOnSelection(() => controller.lockSelection(true), true)} />}
      {can('unlock') && <DemoButton label="解锁" icon={landscape ? 'unlock' : undefined}
        onPress={() => actOnSelection(() => controller.unlockSelection(), true)} />}
      {selection?.kind === 9 && can('transform') && (
        <DemoButton label="进入组合" icon={landscape ? 'enter' : undefined}
          onPress={() => actOnSelection(() => controller.enterGroup(), true)} />
      )}
      {can('delete') && <DemoButton label="删除" icon={landscape ? 'delete' : undefined}
        onPress={() => actOnSelection(() => controller.deleteSelection(), true)} />}
    </>
  );
  const cropMinimum = crop ? Math.max(25, Math.ceil(100 * crop.scale * Math.max(crop.content.sourceRect[2], crop.content.sourceRect[3]) - 1e-8)) : 25;
  const contextTitle = crop ? '图片裁剪' : creating ? `新建默认 · ${toolName}`
    : selecting && selectedCount > 0 ? `已选 ${selectedCount} 个对象` : toolName;
  const status = !viewMounted ? '画布已分离，会话保留'
    : ready && state ? landscape ? importing ? '正在导入图片…' : editingGesture ? '正在处理…' : '就绪'
      : `${state.objects} objects · ${selectedCount} selected · 缩放 ${Math.round(state.camera.scale * 100)}%`
      : '正在连接画布…';
  const mapWidth = Math.min(ui(mapSize.width), Math.max(1, viewport.width - 38));
  const mapHeight = mapWidth * mapSize.height / mapSize.width;
  const mapViewport = minimap && state && demoMinimapViewport(minimap.bounds, state);
  const jumpOnMinimap = ({nativeEvent: {locationX, locationY}}: GestureResponderEvent) => {
    if (!minimap) return;
    focusPoint(...demoMinimapPoint(minimap.bounds, locationX / mapWidth, locationY / mapHeight));
  };
  const mapContent = <View testID="demo-minimap" style={[styles.minimap, {width:mapWidth, height:mapHeight}]}>
    {minimap ? <Pressable accessibilityRole="button" accessibilityLabel="点击地图移动视口" onPress={jumpOnMinimap}
      style={StyleSheet.absoluteFill}>
      <View pointerEvents="none" style={StyleSheet.absoluteFill}>
        <Image source={{uri:minimap.uri}} resizeMode="stretch" style={StyleSheet.absoluteFill} />
        {mapViewport && <View style={[styles.minimapViewport, {
          left:`${mapViewport.left * 100}%`, top:`${mapViewport.top * 100}%`,
          width:`${mapViewport.width * 100}%`, height:`${mapViewport.height * 100}%`,
        }]} />}
      </View>
    </Pressable> : <Text style={styles.hint}>{minimap === null ? '地图暂时无法显示'
      : overview?.bounds === null ? '画板为空' : '正在生成地图…'}</Text>}
  </View>;
  const activeTitle = demoBoardTitle(boardName);

  const connectorFields = connectors && <ConnectorFields value={connectors}
    setRouting={routing => changeConnector(target => controller.setConnectorRouting({...target, routing}))}
    setMarker={(side, marker) => changeConnector(target => controller.setConnectorDecoration(
      side === 'startMarker' ? {...target, startMarker: marker} : {...target, endMarker: marker}))} />;
  const formatCellText = (patch: FormatPatch) => {
    if (cellTarget) actOnSelection(() => controller.table.setCellStyle({
      ...cellTarget, format: typeof patch === 'function' ? patch() : patch,
    }));
  };
  const formatText = tableCellText ? formatCellText : formatSelectedText;
  const selectedTextColor: Color = selectedFormat?.color ?? [0,0,0,1];
  const quickTextColor = selectedFormat && <QuickPalette label="文字颜色" color={selectedTextColor}
    none={selectedTextColor[3] === 0} mixed={selectedFormatMixed}
    onChoose={next => formatText({color:next === 'none' ? [selectedTextColor[0],selectedTextColor[1],selectedTextColor[2],0] : parseColor(next,1)})}
    onCustom={next => formatText(() => ({color:parseColor(next,selectedTextColor[3] || 1)}))} />;
  const changeFillColor = (color: string, preserveAlpha: boolean) => changeAppearance(({fill,fillKind}) => ({
    fill:parseColor(color,preserveAlpha ? fill[3] || 1 : 1), ...(fillKind === 'none' ? {fillKind:'solid'} : {}),
  }));
  const quickRoughness = style?.writable && <QuickChoices label="线条风格" options={DEMO_QUICK_PARAMETERS.roughness}
    value={style.values.enabled ? style.values.roughness : 0}
    mixed={style.mixed.includes('roughness') || style.mixed.includes('enabled')}
    icon={landscape ? id => roughnessIcons[id as keyof typeof roughnessIcons] : undefined}
    onChoose={roughness => changeAppearance({enabled:roughness > 0,roughness})} />;
  const quickRadius = style?.writable && radiusAvailable && <QuickChoices label="圆角" options={DEMO_QUICK_PARAMETERS.cornerRadius}
    value={style.values.cornerRadius} mixed={style.mixed.includes('cornerRadius')}
    icon={landscape ? id => radiusIcons[id as keyof typeof radiusIcons] : undefined}
    onChoose={cornerRadius => changeAppearance({cornerRadius})} />;
  const tableColor = table?.editable && table.cells[0]?.fill;
  const tableFillMixed = Boolean(tableColor && table?.cells.some(cell =>
    cell.fill.some((part,index) => part !== tableColor[index])));
  const setTablePaint = (value: string) => {
    if (tableTarget) actOnSelection(() => controller.table.setFill({
      ...tableTarget, fill:value === 'none' ? [0,0,0,0] : parseColor(value,1),
    }));
  };
  const setCellPaint = (value: string) => {
    if (cellTarget) actOnSelection(() => controller.table.setCellStyle({
      ...cellTarget, fill:value === 'none' ? [0,0,0,0] : parseColor(value,1),
    }));
  };
  const tableFillField = tableColor && <ColorField label="表格填充" value={tableColor} onCommit={setTablePaint} />;
  const quickTableFill = tableColor && (landscape ? <>
    <QuickPalette label="表格填充" color={tableColor} none={tableColor[3] === 0} mixed={tableFillMixed}
      heading onChoose={setTablePaint} onCustom={setTablePaint} />
    {cellTarget && selectedCell && <QuickPalette label="单元格底色" color={selectedCell.fill}
      none={selectedCell.fill[3] === 0} heading onChoose={setCellPaint} onCustom={setCellPaint} />}
  </> : tableFillField);
  const horizontalAlignment = selectedFormat && <QuickChoices label="水平对齐" options={landscape ? alignments : DEMO_TEXT_ALIGNMENTS}
    value={selectedFormat.alignment} mixed={selectedFormatMixed}
    icon={landscape ? id => alignmentIcons[id] : undefined}
    onChoose={alignment => formatText({alignment})} />;
  const quickOpacity = style?.writable && <RangeField
    range={landscape ? ['透明度', 0, 100, 1] : DEMO_APPEARANCE_RANGES.opacity}
    value={landscape ? Math.round(style.values.opacity * 100) : style.values.opacity}
    sliderOnly unit={landscape ? '%' : ''} onCommit={opacity => changeAppearance({opacity:landscape ? opacity / 100 : opacity})} />;
  const positionFields = inkPosition && <>
    <NumberField label="位置 X" value={inkPosition[4]} onCommit={value => moveInk(4,value)} />
    <NumberField label="位置 Y" value={inkPosition[5]} onCommit={value => moveInk(5,value)} />
  </>;
  const imageSize = selectedImage?.editable && <>
    <NumberField label="图片宽度" value={selectedImage.content.width}
      onCommit={width => actOnSelection(() => controller.resizeImage(selectedImage.objectId,width,selectedImage.content.height))} />
    <NumberField label="图片高度" value={selectedImage.content.height}
      onCommit={height => actOnSelection(() => controller.resizeImage(selectedImage.objectId,
        height * selectedImage.content.width / selectedImage.content.height,height))} />
  </>;
  const tableFields = table?.editable && tableTarget && <>
    <TableFields table={table} controller={controller.table} apply={action => actOnSelection(action)} />
    <DemoButton label="清空表格文字" disabled={!table.cells.some(cell => cell.text)}
      onPress={() => actOnSelection(() => controller.table.clearContent(tableTarget),true)} />
  </>;
  const quickMenu = (() => {
    const values = style?.values, mixed = style?.mixed ?? [];
    const strokePaint = values?.strokeEnabled && values.stroke[3] ? paintColor(values.stroke,chromeTheme.paintMode) : chromeColors.ink;
    switch (activeShapeMenu) {
      case 'stroke':
        return values && strokeAvailable && <>
          <QuickPalette label="描边色" color={values.stroke} none={!values.strokeEnabled}
            mixed={mixed.includes('stroke') || mixed.includes('strokeEnabled')}
            onChoose={color => changeAppearance(color === 'none' ? {strokeEnabled:false} : {stroke:parseColor(color,1),strokeEnabled:true})}
            onCustom={color => changeAppearance(({stroke}) => ({stroke:parseColor(color,stroke[3] || 1),strokeEnabled:true}))} />
          <QuickChoices label="线宽" options={DEMO_QUICK_PARAMETERS.strokeWidth} value={values.strokeEnabled ? values.strokeWidth : undefined}
            mixed={mixed.includes('strokeWidth') || mixed.includes('strokeEnabled')}
            visual={landscape ? width => <StrokeChip width={width} paint={strokePaint} /> : undefined}
            onChoose={strokeWidth => changeAppearance({strokeWidth, strokeEnabled:true})} />
          <QuickChoices label="线型" options={DEMO_LINE_STYLES} value={values.strokeEnabled ? demoLineStyle(values) : undefined}
            mixed={mixed.includes('dash') || mixed.includes('strokeCap') || mixed.includes('strokeEnabled')}
            visual={landscape ? line => <StrokeChip line={line} paint={strokePaint} /> : undefined}
            onChoose={line => changeAppearance(({strokeWidth}) => ({...demoLineStylePatch(line,strokeWidth),strokeEnabled:true}))} />
          {landscape && floatingKind === 'connector' && <>{quickRoughness}{quickRadius}</>}
        </>;
      case 'routing':
        return connectorFields;
      case 'fill':
        return values && fillAvailable ? <>
          <QuickPalette label="填充色" color={values.fill} none={values.fillKind === 'none'}
            mixed={mixed.includes('fill') || mixed.includes('fillKind')}
            onChoose={color => color === 'none' ? changeAppearance({fillKind:'none'}) : changeFillColor(color,false)}
            onCustom={color => changeFillColor(color,true)} />
          <QuickChoices label="填充方式" options={landscape ? landscapeFillModes : DEMO_QUICK_FILL_MODES}
            value={!landscape && values.fillKind === 'none' ? undefined : values.fillKind}
            visual={landscape ? kind => <FillChip kind={kind} paint={values.fill[3] ? paintColor(values.fill,chromeTheme.paintMode) : chromeColors.ink}
              size={ui(22)} /> : undefined}
            mixed={mixed.includes('fillKind')} onChoose={fillKind => changeAppearance({fillKind})} />
          {landscape && quickOpacity}
        </> : quickTableFill;
      case 'textColor':
        return quickTextColor;
      case 'text':
        return <>
          {editableObjectText && <DemoButton label="编辑文字" icon={landscape ? 'edit' : undefined} onPress={editSelectedText} />}
          {selectedFormat && <>
            <QuickChoices label="字体" options={resolveDemoFontChoices(fonts)} value={selectedFormat.font}
              icon={landscape ? font => fonts.find(entry => entry.id === font)?.family === 'Excalifont'
                ? 'fontHanddrawn' : 'fontStandard' : undefined}
              mixed={selectedFormatMixed} onChoose={font => formatText({font})} />
            <QuickChoices label="字号" options={landscape ? fontSizes : DEMO_QUICK_PARAMETERS.fontSize} value={selectedFormat.fontSize}
              icon={landscape ? id => fontSizeIcons[id as keyof typeof fontSizeIcons] : undefined}
              mixed={selectedFormatMixed} onChoose={fontSize => formatText({fontSize})} />
            {!landscape && quickTextColor}
            {!landscape && horizontalAlignment}
            <View accessibilityLabel="文本样式" style={landscape ? styles.optionRow : styles.wrappingGroup}>
              {!landscape && <Text style={styles.text}>文本样式</Text>}
              {DEMO_TEXT_FORMATS.filter(({id}) => !tableCellText || id === 'bold').map(({id,label}) => (
                <DemoButton key={id} label={label} icon={landscape ? id : undefined}
                  active={!selectedFormatMixed && selectedFormat[id]}
                  onPress={() => formatText({[id]:!selectedFormat[id]})} />
              ))}
            </View>
          </>}
        </>;
      case 'alignment':
        return <>
          {horizontalAlignment}
          {(floatingKind === 'shape' || floatingKind === 'sticky') && <View style={styles.optionRow}>
            {([['顶部对齐','alignTop'],['垂直居中','alignMiddle'],['底部对齐','alignBottom']] as const).map(([label,icon]) =>
              <DemoButton key={icon} label={label} icon={icon} disabled description="当前 SDK 不支持垂直文字对齐" />)}
          </View>}
        </>;
      case 'more': {
        if (landscape) {
          return <>
            {floatingKind !== 'table' && <>{quickRoughness}{quickRadius}{!fillAvailable && quickOpacity}</>}
            {objectSize}{positionFields}{imageSize}{tableFields}
          </>;
        }
        const percent = floatingKind === 'connector';
        const scale = percent ? 100 : 1;
        return style?.writable && values && <>
          <QuickChoices label="线条风格" options={DEMO_QUICK_PARAMETERS.roughness}
            value={values.enabled ? values.roughness : 0}
            mixed={mixed.includes('roughness') || mixed.includes('enabled')}
            onChoose={roughness => changeAppearance({enabled:true,roughness})} />
          <RangeField range={['透明度',0,scale,percent ? 1 : .01]} value={values.opacity*scale}
            sliderOnly unit={percent ? '%' : ''} onCommit={value => changeAppearance({opacity:value/scale})} />
          {radiusAvailable && <QuickChoices label="圆角" options={DEMO_QUICK_PARAMETERS.cornerRadius} value={values.cornerRadius}
            mixed={mixed.includes('cornerRadius')} onChoose={cornerRadius => changeAppearance({cornerRadius})} />}
        </>;
      }
      case 'actions':
        return <View testID="object-actions" style={{gap:1,alignSelf:'stretch'}}>{menuActions}</View>;
      default:
        return null;
    }
  })();
  const openDebug = (tab: BoardDebugTab) => {
    setPlacingComment(false);
    setDockMenu(undefined);
    setShapeMenu(undefined);
    setDebugTab(tab);
    setParametersOpen(true);
    if (tab === 'diagnostics' && diagnosticsAvailable && !inlineDiagnostic) void diagnosticsHost?.open(controller);
  };
  const openBoardList = () => {
    if (!switchBoards) return;
    setDockMenu(undefined);
    if (isWindows || !landscape) setParametersOpen(false);
    setSwitchDialog(switchBoards());
  };
  const applyDrawingDefaults = async (preset: DemoDrawingPreset) => {
    await checkDemoBoardIdle(controller);
    await creationAppearance.applyPreset(preset,controller.text);
    setDrawingPreset(preset);
    setAppearanceRefresh(revision => revision + 1);
  };
  const showBoardHome = landscape && (!responsiveLayout || responsiveLayout.titleWidth >= chromeMetrics.cell * 3 + 12);
  const openNavigator = () => {
    if (landscape && dockMenu !== 'navigator') {
      setPageTab('pages');
      setParametersOpen(false);
    }
    toggleDock('navigator');
  };
  const currentZoom = state?.camera.scale ?? 1;
  const zoomText = `${Math.round(currentZoom * 100)}%`;
  const overflow = responsiveLayout?.overflow;
  const foldFit = isWindows ? viewport.width <= 1150 || windowsDock.compact : overflow?.includes('fit');
  const foldZoom = isWindows ? true : overflow?.includes('zoom');
  const navigationIconSize = landscape ? 16 : undefined;
  const navigationVariant = landscape ? 'footer' : undefined;
  const navigationDivider = [styles.chromeDivider, landscape && styles.tabletFooterContent];
  const historyButton = (id: 'undo' | 'redo', placement?: 'dock' | 'header') => <DemoButton label={board[id]} icon={id}
    variant={placement === 'dock' ? 'tool' : placement === 'header' ? 'header' : navigationVariant}
    toolSize={placement === 'dock' && compactWindows ? 40 : undefined}
    iconSize={placement === 'dock' ? compactWindows ? 22 : 26 : placement === 'header' ? 20 : navigationIconSize}
    disabled={!ready || !(id === 'undo' ? state?.canUndo : state?.canRedo)}
    onPress={() => run(() => controller[id]())} />;
  const zoomButton = ({id, label, factor}: (typeof DEMO_BOARD_ZOOM)[number], option = false) => <DemoButton label={label}
    icon={id === 'out' ? 'minus' : 'insert'} variant={option ? 'option' : navigationVariant}
    iconSize={option ? undefined : navigationIconSize} disabled={!ready}
    onPress={() => option ? choose(() => zoom(factor)) : zoom(factor)} />;
  const fitButton = (option = false) => <DemoButton label={board.fit} icon="fit"
    variant={option ? 'option' : navigationVariant} iconSize={option ? undefined : navigationIconSize} disabled={!ready}
    onPress={() => option ? choose(() => run(() => controller.fitContent())) : run(() => controller.fitContent())} />;
  const mapButton = <DemoButton label={DEMO_BOARD_CHROME.map} icon="map" variant={navigationVariant}
    buttonRef={isWindows ? mapTrigger : undefined}
    iconSize={navigationIconSize} expanded={landscape ? mapOpen : undefined} active={!landscape && mapOpen} disabled={!ready}
    onPress={() => {
      if (landscape) {
        if (dockMenu === 'zoom') setDockMenu(undefined);
        setShapeMenu(undefined);
        setMapPinned(open => !open);
      } else toggleDock('map');
    }} />;
  const menuAction = {variant:'menu',withLabel:true,iconSize:17} as const;
  const lineShape=activeShape?.id==='line' || activeShape?.id==='arrow';
  const defaultPaint=style?.values[lineShape?'stroke':'fill'];
  const chooseShapeColor=(value:string)=>{
    const color=parseColor(value,1);
    if (activeShape) changeAppearance(lineShape ? {stroke:color,strokeEnabled:true} : {fill:color,fillKind:'solid'});
    setShapeColors(false);
  };
  const shapeSwatch=<DemoButton label="图形颜色" swatch={defaultPaint ? hexColor(demoBoardColor(defaultPaint,chromeTheme.paintMode)) as QuickColor : 'none'}
    disabled={!defaultPaint || !activeShape} variant={landscape?'option':undefined} expanded={shapeColors}
    onPress={()=>setShapeColors(open=>!open)} />;
  const shapePalette=shapeColors && defaultPaint && <View style={{alignSelf:'center',paddingVertical:6}}>
    <QuickPalette label="图形颜色" color={defaultPaint} none={false} solidOnly onChoose={chooseShapeColor} onCustom={chooseShapeColor}/>
  </View>;
  const eraserSizes = (debug:boolean) => eraser === 'partialEraser' && (
    <View testID={debug?'eraser-debug-sizes':'eraser-sizes'} style={{gap:5}}>
      <Text style={{fontSize:12,color:chromeColors.muted}}>橡皮大小</Text>
      <View accessibilityLabel="橡皮大小" style={{flexDirection:'row',gap:4}}>
        {DEMO_ERASER_SIZES.map(size=>{
          const selected=eraserSize===size;
          return <Pressable key={size} testID={(debug?'eraser-debug-size-':'eraser-size-')+size}
            accessibilityRole="button" accessibilityLabel={size+' px'}
            accessibilityState={{selected,disabled:!ready}} disabled={!ready}
            {...(isWebDemo ? {'aria-pressed':selected} : {})}
            onPress={()=>setEraserSize(size)}
            style={({pressed})=>({flex:1,borderRadius:6,minHeight:debug && !touch ? 32 : 44,
              alignItems:'center',justifyContent:'center',
              backgroundColor:selected?chromeColors.tint:pressed?chromeColors.control:'transparent'})}>
            <View style={{width:size/4,height:size/4,borderRadius:size/8,
              backgroundColor:selected?chromeColors.tintInk:chromeColors.ink}} />
          </Pressable>;
        })}
      </View>
    </View>
  );
  const moreOpen = dockMenu === 'tools' || dockMenu === 'insert';
  const dockItems = {
    hand: {active: !creating && tool === tools.hand.toolCode, onPress: () => choose(() => selectTool('hand'))},
    select: {active: selecting, onPress: () => choose(() => selectTool('select'))},
    ink: {active: ink || erasing, onPress: () => toggleDock('pens', () => selectTool('ink'))},
    eraser: {active: erasing, onPress: () => toggleDock('eraser', () => selectTool(eraser))},
    shape: {active: Boolean(activeShape), onPress: () => toggleDock('shape', () => selectShape(preferredShape))},
    text: {active: !creating && tool === tools.text.toolCode, onPress: () => choose(() => selectTool('text'))},
    sticky: {active: creating && state.shape === 5, onPress: () => choose(() => selectShape('sticky'))},
    table: {active: activeInsert?.id==='table', onPress: () => choose(() => selectShape('table'))},
    section: {active: activeInsert?.id==='section', onPress: () => choose(() => selectShape('section'))},
    insert: {active: moreOpen || placingComment || Boolean(activeInsert) || (!creating && tool===tools.text.toolCode),
      onPress: () => moreOpen ? setDockMenu(undefined) : toggleDock('tools')},
    comment: {active:placingComment, onPress:() => choose(() => {
      if (localComment) setLocalComment(undefined);
      else setPlacingComment(!placingComment);
    })},
    board: {active: !landscape && dockMenu === 'board', onPress: () => toggleDock('board')},
  } satisfies Record<Exclude<DemoDockItem,'properties'> | 'sticky' | 'table' | 'section' | 'comment', {active: boolean; onPress: () => void}>;
  const pinOptions: readonly {id:WindowsDockTool;label:string;icon:DemoChromeIcon}[] = [
    {id:'hand',label:'平移',icon:'hand'}, {id:'select',label:'点选',icon:'select'},
    {id:'sticky',label:'便签',icon:'sticky'}, {id:'shape',label:'图形',icon:'shape'},
    {id:'comment',label:localComment?'移除评论':'评论',icon:'comment'}, {id:'table',label:'表格',icon:'table'},
    {id:'section',label:'分区',icon:'section'}, {id:'text',label:'文字',icon:'text'}, {id:'image',label:'图片',icon:'image'},
  ];
  const pinItemAction=(id:WindowsDockTool)=>id==='image'
    ? {active:false,onPress:()=>choose(()=>importImage())} : dockItems[id];
  const setDockEdge=(edge:WindowsDockEdge)=>{
    saveDockPreferences({edge});setDockMenu(undefined);setPinEditing(false);setDockPositionMenu(false);
    setDockDragging(false);setDockDragPoint(undefined);setPinDragging(undefined);
  };
  const togglePinned=(id:WindowsDockTool)=>{
    if(dockPreferences.pinned.includes(id))saveDockPreferences({pinned:dockPreferences.pinned.filter(value=>value!==id)});
    else if(windowsDock.canPin)saveDockPreferences({pinned:[...dockPreferences.pinned,id]});
  };
  const dropPinned=(id:WindowsDockTool,x:number,y:number)=>{
    dockInner.current?.measure((_x,_y,width,height,pageX,pageY)=>{
      const localX=x-pageX,localY=y-pageY;
      if(localX<0 || localY<0 || localX>width || localY>height)return;
      void Promise.all(windowsDock.visiblePinned.map(value=>new Promise<WindowsDockTool | undefined>(resolve=>{
        const view=pinViews.current[value];
        if(!view){resolve(undefined);return;}
        view.measure((_left,_top,w,h,px,py)=>resolve(x>=px && x<=px+w && y>=py && y<=py+h ? value : undefined));
      }))).then(hits=>{
        const replace=hits.find(value=>value!==undefined);
        if(!replace && !windowsDock.canPin && !dockPreferences.pinned.includes(id))return;
        const next=windowsDockPin(dockPreferences.pinned,id,replace);
        saveDockPreferences({pinned:[...next]});
      });
    });
  };
  const eraserPanel = (
    <View testID="eraser-parameters" style={{padding:landscape ? 7 : 5, gap:9}}>
      <View style={{flexDirection:'row',padding:2,gap:3,borderRadius:8,backgroundColor:chromeColors.control}}>
        {[...DEMO_ERASER_MODES].reverse().map(mode => {
          const selected = eraser === mode.id;
          return <Pressable key={mode.id} accessibilityRole="button" accessibilityLabel={mode.label}
            accessibilityState={{selected,disabled:!ready}} disabled={!ready}
            {...(isWebDemo ? {'aria-pressed':selected} : {})}
            onPress={()=>selectTool(mode.id as Tool)}
            style={({pressed})=>({flex:1,minHeight:touch||!landscape?44:32,alignItems:'center',justifyContent:'center',
              borderRadius:6,backgroundColor:selected?chromeColors.tint:'transparent',opacity:pressed ? 0.7 : 1})}>
            <Text style={{fontSize:13,fontWeight:selected?'600':'400',color:selected?chromeColors.tintInk:chromeColors.ink}}>{mode.label}</Text>
          </Pressable>;
        })}
      </View>
      {eraserSizes(false)}
      <Pressable testID="clear-ink" accessibilityRole="button" accessibilityLabel={undoClear?'撤销清空':'清空画板'}
        accessibilityHint={undoClear?'恢复刚清除的笔迹':'仅清除当前画板的笔迹，保留其他对象'}
        disabled={clearDisabled} accessibilityState={{disabled:clearDisabled}} onPress={clearAction}
        style={({pressed})=>({flexDirection:'row',alignItems:'center',gap:6,paddingTop:6,
          minHeight:touch||!landscape?44:34,borderTopWidth:1,borderTopColor:chromeColors.rule,opacity:clearDisabled ? 0.48 : pressed ? 0.7 : 1})}>
        <ChromeIcon icon={undoClear?'undo':'delete'} size={16} color={undoClear?chromeColors.tintInk:chromeColors.danger} />
        <Text style={{flex:1,fontSize:13,fontWeight:'500',color:undoClear?chromeColors.tintInk:chromeColors.danger}}>
          {undoClear?'撤销清空':'清空画板'}
        </Text>
        <Text style={{fontSize:11,color:chromeColors.muted}}>{undoClear?'已清除笔迹':'仅清除笔迹'}</Text>
      </Pressable>
    </View>
  );
  const penPalette = brush && <PenPalette key={selectedBrushId} scheme={preferences.palette} color={brush.color} onChoose={changeBrushColor} />;
  const rename = () => choose(() => { closeParameters(); nameDraft.current = boardName; setRenaming(true); });
  const dockContents = (
    <>
      {(dockMenu === 'eraser' || dockMenu === 'eraserTray') && eraserPanel}
      {dockMenu === 'brush' && !landscape && brush && brushColorField('颜色')}
      {landscape && (dockMenu==='inkWidth' || dockMenu==='brush') && brush && selectedBrushId ? (
        <>
          {isWindows && <Text style={[styles.parameterHeading,{marginBottom:4}]}>{brushChoice?.label ?? '画笔'}</Text>}
          <View style={[styles.widthRow,isWindows && {backgroundColor:chromeColors.control,padding:2,borderRadius:8}]}>
            {widthLevels.map((size,i)=>
              <Pressable key={size} accessibilityRole="button" accessibilityLabel={String(size)}
                accessibilityHint={`笔宽 ${size}`} accessibilityState={{selected:brush.size===size}}
                {...(isWindows && isWebDemo ? {'aria-pressed':brush.size===size} : {})}
                style={({pressed})=>[styles.widthChoice,isWindows && {backgroundColor:chromeColors.surface,borderWidth:1,borderColor:chromeColors.edge},
                  pressed && {backgroundColor:chromeColors.tint}, brush.size===size && {backgroundColor:'#5e6ad2'}]}
                onPress={()=>changeBrush(()=>({size}))}>
                {isWindows ? <View pointerEvents="none" style={{width:[1.5,2.5,4,5.5,7][i],height:22,borderRadius:4,
                  backgroundColor:brush.size===size ? '#ffffff' : chromeColors.ink}} /> :
                  <WidthSample index={i} color={brush.size===size ? '#ffffff' : chromeColors.ink} />}
              </Pressable>)}
          </View>
          <View style={{borderTopColor:chromeColors.edge,borderTopWidth:1,paddingTop:6,alignItems:'center'}}>
            {penPalette}
          </View>
        </>
      ) : (dockMenu === 'inkWidth' || dockMenu === 'brush' && !landscape) && brush && (
        <>
          <QuickChoices label="笔宽" options={brushWidths ?? DEMO_QUICK_PARAMETERS.strokeWidth}
            value={brush.size}
            visual={landscape ? size => <View pointerEvents="none" style={{
              width:ui(27),height:ui(Math.min(14,2 + Math.sqrt(size))),borderRadius:ui(8),backgroundColor:chromeColors.ink,
            }} /> : undefined}
            onChoose={size => changeBrush(() => ({size}))} />
          {landscape ? <ValueInput label="笔宽数值" numeric value={String(brush.size)}
            onCommit={value => changeBrush(config => demoBrushFieldPatch(config,'size',Number(value)))} /> :
            (!brushWidths || brush.family > DEMO_BRUSH_FAMILIES.marker) && <NumberField label="笔宽" value={brush.size}
            integerMax={DEMO_BRUSH_RANGES.size[2]} onCommit={size => changeBrush(() => ({size}))} />}
          <DemoButton label="全部笔刷参数" onPress={() => openDebug('parameters')} />
        </>
      )}
      {dockMenu === 'shape' && <>
        {isWindows && <Text style={[styles.parameterHeading,{margin:6}]}>图形</Text>}
        {shapePalette}
        <View style={landscape ? styles.optionRow : styles.wrappingGroup}>
          {(landscape ? DEMO_GEOMETRY_TOOLS : shapeChoices).map(shape => (
            <DemoButton key={shape.id} label={shape.label} icon={landscape ? shape.id : undefined}
              active={landscape ? (activeShape?.id ?? preferredShape) === shape.id : creating && state.shape === shape.shapeCode}
              disabled={!ready}
              onPress={() => {setShapeColors(false);selectShape(shape.id as Shape)}} />
          ))}
          <View style={styles.chromeDivider} />{shapeSwatch}
        </View>
      </>}
      {landscape && dockMenu === 'tools' && (
        <View style={styles.commandList}>
          {isWindows ? pinOptions.filter(item=>!windowsDock.visiblePinned.includes(item.id)).map(item=>{
            const pinned=dockPreferences.pinned.includes(item.id);
            return <View key={item.id} style={{flexDirection:'row',alignItems:'center'}}>
              <View style={{flex:1}}><DemoButton label={item.label} icon={item.icon} variant="menu" withLabel
                disabled={!ready || item.id==='image' && (!files.pickImage || importing)} {...pinItemAction(item.id)} /></View>
              <DockGrip testID={'pin-'+item.id} active={pinned} label={(pinned?'取消固定':'固定')+item.label}
                hint={pinned?'点击取消固定；也可拖到工具栏调整位置':'点击固定，或拖到工具栏添加或替换'}
                color={chromeColors.icon} style={{width:44,height:40}} onTap={()=>togglePinned(item.id)}
                onBegin={(x,y)=>{pinDragStart.current={x:x-viewport.x,y:y-viewport.y};}}
                onMove={(dx,dy)=>setPinDragging({id:item.id,x:pinDragStart.current.x+dx,y:pinDragStart.current.y+dy})}
                onCancel={()=>setPinDragging(undefined)} onDrop={(x,y)=>{setPinDragging(undefined);dropPinned(item.id,x,y);}} />
            </View>;
          }) : <>
            <DemoButton label={localComment?'Remove comment':'Comment'} icon="comment" variant="menu" withLabel disabled={!ready} {...dockItems.comment} />
            <DemoButton label="Table" icon="table" variant="menu" withLabel disabled={!ready} {...dockItems.table} />
            <DemoButton label="Section" icon="section" variant="menu" withLabel disabled={!ready} {...dockItems.section} />
            <DemoButton label="Text" icon="text" variant="menu" withLabel disabled={!ready} {...dockItems.text} />
          </>}
          {isWindows && !windowsDock.canPin && <Text style={[styles.hint,{paddingHorizontal:8}]}>空间不足时可拖到已有快捷位替换。</Text>}
          {(!isWindows || !windowsDock.visiblePinned.includes('image')) && <DemoButton label={isWindows?'插入文件':'Insert'} icon="insertFile" variant="menu" withLabel disabled={!ready} onPress={()=>setDockMenu('insert')} />}
          {isWindows && <>
            <DemoButton label="工具栏位置" icon="more" variant="menu" withLabel expanded={dockPositionMenu}
              onPress={()=>setDockPositionMenu(open=>!open)} />
            {dockPositionMenu && <View style={{paddingLeft:12}}>
              {([['top','上方'],['right','右侧'],['bottom','下方'],['left','左侧']] as const).map(([edge,label])=>
                <DemoButton key={edge} label={'停靠到'+label} variant="menu" active={dockPreferences.edge===edge} onPress={()=>setDockEdge(edge)} />)}
              {windowsDock.compact && <Text style={styles.hint}>窗口放大后恢复所选位置</Text>}
            </View>}
          </>}
        </View>
      )}
      {dockMenu === 'insert' && (
        <View style={styles.commandList}>
          {landscape && <DemoButton label={isWindows?'返回更多工具':'Insert'} icon="chevronLeft" variant="menu" withLabel onPress={()=>setDockMenu('tools')} />}
          <DemoButton label="图片" icon="image" variant="menu" withLabel
            disabled={!ready || !files.pickImage || importing} onPress={() => choose(() => importImage())} />
          {!isWindows && <DemoButton label="PDF" icon="pdf" variant="menu" withLabel disabled description="当前宿主未提供 PDF 导入" />}
        </View>
      )}
      {dockMenu === 'board' && (
        <View style={styles.boardMenu}>
          {onCreateBoard && <DemoButton {...menuAction} icon="circledPlus" label={DEMO_BOARD_CHROME.create} disabled={!ready}
            onPress={() => choose(() => setCreatingBoard(true))} />}
          {onOpenProject && <DemoButton {...menuAction} icon="insertFile" label="打开 .axiom 工程" disabled={!ready}
            onPress={() => choose(() => {
              setError('');
              void onOpenProject().catch(cause => setError(errorMessage(cause)));
            })} />}
          {switchBoards && !showBoardHome && <DemoButton {...menuAction} icon="home" label={DEMO_BOARD_CHROME.switchBoard} disabled={!ready} onPress={openBoardList} />}
          {isWindows && <DemoButton {...menuAction} icon="edit" label="重命名画板" disabled={!ready} onPress={rename} />}
          <DemoButton {...menuAction} icon="table" label={board.background} disabled={!ready} onPress={() => run(async () => {
            const view=await paperView.refresh();
            showPaper(view);
            setBackground(view.displayed);
          })} />
          {isWindows && <DemoButton {...menuAction} icon="insertFile" label="导入图片" disabled={!ready || !files.pickImage || importing}
            onPress={() => choose(() => importImage())} />}
          <DemoButton {...menuAction} icon="image" label={board.export} disabled={!ready || !shareImage}
            onPress={() => isWindows ? choose(() => setExporting(true)) : setExporting(true)} />
          {isWindows && windowsDock.compact && <>
            <DemoButton {...menuAction} icon="map" label="视口与缩放" disabled={!ready} onPress={() => toggleDock('zoom')} />
            <DemoButton {...menuAction} icon="pages" label="页面导航" disabled={!ready} onPress={openNavigator} />
          </>}
          {isWindows && <DemoButton {...menuAction} label={localLive ? 'Codex 本机连接' : '设备连接'} disabled={!ready}
            onPress={() => choose(() => setLiveOpen(true))} />}
          {isWindows && <>
            <DemoButton {...menuAction} label={dockHidden ? '显示笔盘' : '隐藏笔盘'}
              onPress={() => choose(() => {setPinEditing(false); setDockHidden(value=>!value);})} />
            <DemoButton {...menuAction} label={compactWindows ? '标准界面' : '紧凑界面'}
              onPress={() => choose(() => setDensePreference(!compactWindows))} />
            <DemoButton {...menuAction} label={showSlowCursor ? '隐藏绘图光标' : '显示绘图光标'}
              onPress={() => choose(() => setShowSlowCursor(value=>!value))} />
          </>}
          {onOpenDiagnostics && !hasInlineDiagnostics &&
            <DemoButton {...menuAction} icon="parameters" label="诊断" debug={landscape} disabled={!ready} onPress={() => choose(onOpenDiagnostics)} />}
          <DemoButton {...menuAction} icon="redo" label={viewMounted ? board.detach : '重新挂载'} onPress={() => choose(() => setViewMounted(current => !current))} />
          <View style={{backgroundColor:chromeColors.rule,height:1,marginVertical:3}} />
          <DemoButton {...menuAction} label={DEMO_BOARD_CHROME.settings} icon="settings" disabled={!ready || !!crop}
            onPress={() => choose(() => setSettingsOpen(true))} />
        </View>
      )}
      {dockMenu === 'map' && mapContent}
      {dockMenu === 'zoom' && <>
        {isWindows && (viewport.width <= 1150 || windowsDock.compact) && <DemoButton {...menuAction} icon="map" label="地图" disabled={!ready}
          onPress={() => {setDockMenu(undefined); setMapPinned(open=>!open);}} />}
        {DEMO_ZOOM_PRESETS.map(({id,label}) => (
          <DemoButton key={id} label={label} active={demoZoomPreset(currentZoom) === id}
            onPress={() => choose(() => zoom(id,true))} />
        ))}
        {(foldZoom || foldFit) && <View style={styles.overflowRow}>
          {foldZoom && DEMO_BOARD_ZOOM.map(item => <React.Fragment key={item.id}>{zoomButton(item,true)}</React.Fragment>)}
          {foldFit && fitButton(true)}
        </View>}

      </>}
      {dockMenu === 'navigator' && (
        <>
          <View style={styles.wrappingGroup}>
            {DEMO_PAGE_TABS.map(({id, label}) => <DemoButton key={id} label={label} active={id === pageTab} onPress={() => setPageTab(id)} />)}
          </View>
          {pageTab === 'pages' && <Text style={styles.text}>{DEMO_BOARD_CHROME.page} · {activeTitle}</Text>}
          {pageTab === 'comments' && (pageComments.length ? pageComments.map(({id, title, point}) => (
            <DemoButton key={id} label={title} truncate onPress={() => choose(() => focusPoint(...point))} />
          )) : <Text style={styles.hint}>暂无评论</Text>)}
          {pageTab === 'sections' && (overview?.sections.length ? overview.sections.map(({objectId, title}) => (
            <DemoButton key={objectId} label={title || '未命名分区'} truncate
              onPress={() => choose(() => run(() => controller.fitObject(objectId)))} />
          )) : <Text style={styles.hint}>{overview ? '暂无分区' : '正在读取分区…'}</Text>)}
        </>
      )}

    </>
  );

  const shapeChoice = activeShape ?? shapeChoices.find(({id}) => id === preferredShape);

  const toolbarChoices: Partial<Record<Exclude<DemoDockItem, 'board' | 'properties'> | 'sticky' | 'table' | 'section' | 'comment',
    {icon?: DemoChromeIcon; label?: string}>> = {
    select: {icon:'select', label:DEMO_POINT_HINT},
    ink: erasing ? {icon:'eraser', label:'橡皮擦'} : {icon: brushChoice?.id, label: brushChoice?.label},
    shape: {icon: landscape ? 'shape' : shapeChoice?.id, label: shapeChoice?.label},
    insert: {icon:'insert'},
    comment: {label:localComment ? '移除评论标记' : placingComment ? '取消放置评论' : '添加本地评论标记'},
  };
  // The measured iPad viewport is inside the safe area. Count the bottom inset toward the margin.
  const safeBottom = Math.max(0, windowHeight - (viewport.y + viewport.height));
  const dockGutter = compactWindows ? 14 : responsiveLayout?.gutter ?? 8;
  const dockBottom = isIPad && tabletLandscape ? Math.max(0, dockGutter - safeBottom) : isWindows ? (viewport.height < 400 ? 8 : 20) : landscape ? dockGutter : dockTop;
  const brushTrayWidth = isWindows ? windowsDock.penWidth : 189;
  const dockWidth = isWindows ? windowsDock.width : brushTrayWidth + 5 * 46 + 2 * 17 + 7 * 3 + 2 * 14;
  const showPageArrows = responsiveLayout?.pageArrowsFit ?? true;
  const railHeight = compactWindows ? 38 : landscape ? chromeMetrics.railHeight : navigationHeight;
  const topStacked = responsiveLayout?.topStacked ?? false;
  const windowsNavWidth = viewport.width > 1150 ? 144 : 76;
  const bottomStacked = isWindows ? false : !!responsiveLayout && (responsiveLayout.bottomStacked ||
    (viewport.width - dockWidth)/2 < Math.max(responsiveLayout.navigationWidth,responsiveLayout.pageWidth) + dockGutter + chromeGap);
  const dockFrame=windowsDockFrame(windowsDock,viewport.width,viewport.height,dockGutter,dockBottom);
  const pinOverDock=!!pinDragging && pinDragging.x>=dockFrame.x && pinDragging.x<=dockFrame.x+dockFrame.width &&
    pinDragging.y>=dockFrame.y && pinDragging.y<=dockFrame.y+dockFrame.height;
  const toolBottom = isWindows ? viewport.height-dockFrame.y-dockFrame.height : dockBottom + (bottomStacked ? railHeight + chromeGap : 0);
  const basePanelTop = landscape ? dockTop + railHeight + chromeGap : narrow.top;
  const dockVisualFrame=windowsDockVisualFrame(dockFrame,windowsDock.edge);
  const penOverhang=windowsDock.vertical ? dockVisualFrame.width-dockFrame.width : dockVisualFrame.height-dockFrame.height;
  const panelTop = isWindows && !dockHidden && windowsDock.edge==='top' ? Math.max(basePanelTop,dockFrame.y+dockFrame.height+penOverhang+chromeGap) : basePanelTop;
  const dockLeftInset=isWindows && !dockHidden && windowsDock.edge==='left' ? dockGutter+dockVisualFrame.width+chromeGap : 0;
  const dockRightInset=isWindows && !dockHidden && windowsDock.edge==='right' ? dockGutter+dockVisualFrame.width+chromeGap : 0;
  const toolbarMenu = dockMenu==='shape' || moreOpen;
  const widthMenu = dockMenu==='inkWidth' || dockMenu==='brush';
  const actionBottom = isWindows ? (!dockHidden && windowsDock.edge==='bottom' ? viewport.height-dockFrame.y+penOverhang+chromeGap : dockBottom+railHeight+chromeGap)
    : toolBottom + 68 + chromeGap;
  const bottomInset = landscape ? actionBottom + (footerVisible ? footerHeight + chromeGap : 0) : narrow.bottom;
  const bottomPanel = toolbarMenu || penOptions(dockMenu) || dockMenu === 'map' || dockMenu === 'zoom';
  const saveName = (value: string) => {
    const name = value.trim();
    setBoardName(name);
    onNameChange?.(name);
    setRenaming(false);
  };

  const showParameters = ready && parametersOpen && !crop;
  const activeDebugTab = debugTab;
  const panelWidth = 304;
  const parameterWidth = landscape ? Math.max(1, Math.min(ui(panelWidth),
    isWindows ? Math.max(1,(viewport.width-dockRightInset-dockLeftInset) * .46) : viewport.width - 48)) : narrow.sheetWidth;
  const showDockPanel = Boolean(dockMenu && dockMenu !== 'pens' && (!isWindows || !textSession));
  const boardMenu = showDockPanel && dockMenu === 'board';
  const navigator = showDockPanel && dockMenu === 'navigator';
  const verticalRoom = viewport.height-panelTop-bottomInset;
  const dockPanelMaxHeight = Math.max(0, verticalRoom);
  const windowsToolPanel=isWindows && (toolbarMenu || widthMenu || dockMenu==='eraserTray' || dockMenu==='eraser');
  const sidePanelTop=Math.max(basePanelTop,Math.min(dockFrame.y,Math.max(basePanelTop,viewport.height-dockBottom-220)));
  const windowsPanelPosition:StyleProp<ViewStyle> = !windowsToolPanel ? undefined : windowsDock.vertical ? {
    top:sidePanelTop,bottom:undefined,left:windowsDock.edge==='left'?dockFrame.x+dockFrame.width+penOverhang+chromeGap:dockGutter,
    right:windowsDock.edge==='right'?viewport.width-dockFrame.x+penOverhang+chromeGap:dockGutter,
    alignItems:windowsDock.edge==='left'?'flex-start':'flex-end',paddingRight:0,
  } : {
    top:windowsDock.edge==='top'?dockFrame.y+dockFrame.height+penOverhang+chromeGap:undefined,
    bottom:windowsDock.edge==='bottom'?viewport.height-dockFrame.y+penOverhang+chromeGap:undefined,
    left:dockGutter,right:Math.max(dockGutter,viewport.width-dockFrame.x-dockFrame.width),alignItems:'flex-end',paddingRight:0,
  };
  const windowsPanelHeight=Math.max(0,windowsDock.vertical ? viewport.height-sidePanelTop-dockBottom
    : windowsDock.edge==='top' ? viewport.height-dockFrame.y-dockFrame.height-penOverhang-chromeGap-dockBottom-railHeight
      : dockFrame.y-basePanelTop-penOverhang-chromeGap);
  const compactParameters = landscape && !isWindows && showParameters && floatingKind && selection?.bounds && !activeContacts && !textSession &&
    viewport.width-parameterWidth-8 < ui(281) && verticalRoom >= 210
    ? {maxQuickHeight:Math.max(0,verticalRoom-footerHeight-ui(156))} : undefined;
  const parameterTop = panelTop + (compactParameters ? footerHeight+8+(quickMenu ? Math.min(quickHeight,compactParameters.maxQuickHeight)+6 : 0) : 0);
  const closeParameters = () => {
    setParametersOpen(false);
  };
  const dismissSelectionMenu = (restoreFocus: boolean) => {
    const trigger = activeSelectionTrigger.current;
    setShapeMenu(undefined);
    if (restoreFocus && trigger) requestAnimationFrame(() => {
      const popup = selectionPopupRef.current;
      const tag = isWindows && popup ? findNodeHandle(trigger) : null;
      if (popup && tag != null) focusSelectionTrigger(popup, tag);
      else trigger.focus();
    });
  };
  const showCompact = (page?:CompactMenu) => {
    setPlacingComment(false);
    closeParameters();
    setShapeMenu(undefined);
    if (page === 'navigator') setPageTab('pages');
    setDockMenu(page);
  };
  useDemoSelectionEscape(placingComment ? () => setPlacingComment(false) : activeShapeMenu ? () => dismissSelectionMenu(true) :
    landscape && dockMenu ? () => setDockMenu(penOptions(dockMenu) ? 'pens' : undefined) :
    !landscape && (dockMenu || parametersOpen) ? () => showCompact() : undefined);
  const onCanvasPress = () => {
    if (!landscape) closeParameters();
    setDockMenu(current => landscape && current === 'navigator' ? current : undefined);
    setShapeMenu(undefined);
  };
  const openParameterSection = (name: SelectionMenu) => {
    setDockMenu(undefined);
    if (!landscape) {
      setDebugTab('parameters');
      setParametersOpen(true);
      setParameterSection({name:name === 'textColor' || name === 'alignment' ? 'text' : name});
    }
    if (shapeTargetKey) setShapeMenu(shapeMenu?.name === name && shapeMenu.key === shapeTargetKey
      ? undefined : {name, key:shapeTargetKey});
  };
  const debugStyles = consoleStyles[chromeTheme.mode];
  const debugColors = DEMO_DEBUG_THEME[chromeTheme.mode];
  const renderParameterSection = (title: string, children: ReactNode, name?: ShapeMenu) => children && (
    <View style={debugStyles.parameterSection} onLayout={name ? ({nativeEvent:{layout}}) => {
      parameterOffsets.current[name] = layout.y;
    } : undefined}>
      <DebugHeading title={title} detail={title==='画笔' ? (brushChoice?.label ?? '画笔')+' · 下一笔' : undefined}/>
      {children}
    </View>
  );
  const choosePreviewPaint = (hex: string) =>
    changeInkPreviewColor(() => parseColor(hex, lastFixedInkPreviewColor.current[3]));
  const previewColorControls = inkPreviewColor !== undefined && <>
    <QuickChoices label="显示颜色" options={DEMO_INK_PREVIEW_MODES}
      value={inkPreviewColor ? 'fixed' : 'canonical'} onChoose={mode =>
        changeInkPreviewColor(() => mode === 'canonical' ? null : lastFixedInkPreviewColor.current)} />
    {inkPreviewColor && <DebugPreviewPaint color={inkPreviewColor} choose={choosePreviewPaint}
      opacity={percent => changeInkPreviewColor(() => {
        const [r,g,b] = lastFixedInkPreviewColor.current;
        return [r,g,b,percent/100];
      })}/>}
  </>;
  const brushProperties = showParameters && ink && brush && <>
    <Text style={debugStyles.hint}>{brushControls.hint}</Text>
    {selectedBrushId === 'round' && roundModes.length > 0 &&
      <QuickChoices label="圆笔类型" options={roundModes} value={brush.roundMode} onChoose={changeRoundMode} />}
    <View style={debugStyles.debugLine}>
      <Text style={[debugStyles.hint,{flex:1}]}>墨色</Text>
      <View style={debugStyles.debugStat}>
        <View style={[debugStyles.swatch,{backgroundColor:visibleInk ? hexColor(visibleInk) : 'transparent'}]}/>
        <ValueInput label="笔迹颜色" value={visibleInk ? hexColor(visibleInk) : ''} color onCommit={changeBrushColor}/>
      </View>
      {brushControls.ranges.includes('colorAlpha') && <View style={debugStyles.debugStat}>
        <ValueInput label="颜色 Alpha数值" numeric compact value={String(Number(brush.color[3].toFixed(3)))}
          onCommit={text=>text && changeBrush(config=>demoBrushFieldPatch(config,'colorAlpha',Number(text)))}/>
        <Text style={debugStyles.hint}>α</Text>
      </View>}
    </View>
    <View style={[debugStyles.debugLine,{flexWrap:'wrap'}]}>
      {brushControls.ranges.filter(k=>['size','opacity','markerAngle','markerFlatness'].includes(k)).map(key=>{
        const value = key==='markerAngle' ? brush.markerAngle*180/Math.PI
          : key==='markerFlatness' ? brush.markerFlatness : key==='opacity' ? brush.opacity : brush.size;
        return <View key={key} style={{flexBasis:'46%',flexGrow:1,gap:5}}>
          <Text style={debugStyles.hint}>{DEMO_BRUSH_RANGES[key][0]}</Text>
          <View style={debugStyles.debugStat}>
            <ValueInput numeric label={DEMO_BRUSH_RANGES[key][0]+'数值'} value={String(Number(value.toFixed(5)))}
              onCommit={text=>text && changeBrush(config=>demoBrushFieldPatch(config,key,Number(text)))}/>
            <Text style={debugStyles.hint}>{key==='size'?'px':key==='markerAngle'?'°':''}</Text>
          </View>
        </View>;
      })}
    </View>
    {brushControls.pressure && <QuickChoices label="压力来源" options={DEMO_PRESSURE_SOURCES}
      value={brush.pressureSource} onChoose={pressureSource=>changeBrush(()=>({pressureSource}))} />}
    {brushControls.options.filter(o=>o.key==='pressureModel').map(o=>'choices' in o &&
      <QuickChoices key={o.key} label={o.label} options={o.choices} value={brush[o.key]}
        onChoose={value=>changeBrush(()=>({[o.key]:value}))}/>)}
    {(['宽度与轨迹','起笔与收笔'] as const).map((label,index)=>{
      const belongs=(key:string)=>/^(start|end)/.test(key)===Boolean(index);
      const ranges=brushControls.ranges.filter(k=>belongs(k));
      const options=brushControls.options.filter(o=>o.key!=='pressureModel' && belongs(o.key));
      if(!ranges.length && !options.length)return null;
      return <DebugDisclosure key={selectedBrushId+label} label={label}>
        {ranges.map(brushField)}
        {options.map(option=>'choices' in option ? (
          <QuickChoices key={option.key} label={option.label} description={DEMO_BRUSH_DESCRIPTIONS[option.key]}
            options={option.choices} value={brush[option.key]}
            onChoose={value=>changeBrush(()=>({[option.key]:value}))}/>
        ) : (
          <View key={option.key}>
            <DemoButton label={option.label} description={DEMO_BRUSH_DESCRIPTIONS[option.key]} active={brush[option.key]}
              onPress={()=>changeBrush(config=>({[option.key]:!config[option.key]}))} />
            <Text style={debugStyles.hint}>{DEMO_BRUSH_DESCRIPTIONS[option.key]}</Text>
          </View>
        ))}
      </DebugDisclosure>;
    })}
  </>;
  const toggleVideo = () => {
    if (!state || !DemoVideo) return;
    const {surface,camera}=state;
    const width=Math.max(1,Math.min(560,surface.width-32,(surface.height-144)*16/9));
    setVideoAnchor(videoAnchor ? undefined : {
      x:((surface.width-width)/2-camera.x)/camera.scale,
      y:((surface.height-width*9/16)/2-camera.y)/camera.scale,
      width:width/camera.scale,
    });
    closeParameters();
  };
  const commonTabs = DEMO_DEBUG_TABS.filter(({id}) => id !== 'diagnostics' || diagnosticsAvailable);
  const hostTabs: {id:BoardDebugTab; label:string}[] = [];
  if (canvasResolution) hostTabs.push({id:'canvasResolution', label:'画布分辨率'});
  if (inkPreview) hostTabs.push({id:'inkPreview', label:'笔迹加速'});
  const pendingDebug = importing || editingGesture;
  const propertyPanel = showParameters && (
    <DebugScope.Provider value>
    <ChromePanel testID="demo-parameters" style={[debugStyles.panel, debugStyles.parameterPanel, {width:parameterWidth},!landscape && {flex:1}]}>
      <View style={debugStyles.parameterHeader}>
        <View style={debugStyles.parameterTitle}>
          <Text style={debugStyles.dialogTitle}>诊断调试台</Text>
          <View style={debugStyles.debugLine}>
            <View style={[debugStyles.debugDot,pendingDebug && {backgroundColor:'#F2AC45'}]} />
            <Text style={debugStyles.hint}>{pendingDebug ? '正在处理…' : '就绪'}</Text>
            <Text style={[debugStyles.hint,{paddingLeft:7,borderLeftWidth:1,borderColor:debugColors.edge}]}>
              {state?.objects ?? 0} 个对象 · {selectedCount ? '已选 '+selectedCount : '未选对象'}
            </Text>
          </View>
        </View>
        <Pressable accessibilityLabel="关闭参数" accessibilityRole="button" hitSlop={5} onPress={closeParameters}
          style={({pressed})=>[debugStyles.debugClose,pressed && {backgroundColor:debugColors.control}]}>
          <ChromeIcon icon="close" size={16} color={debugColors.muted} />
        </Pressable>
      </View>
      <View style={debugStyles.debugTabs}>
        {[commonTabs,hostTabs].map((tabs,index) => tabs.length>0 && <View key={index} style={debugStyles.debugTabRow}>
          {tabs.map(({id,label}) => <Pressable key={id} accessibilityLabel={label} accessibilityRole="button"
            accessibilityState={{selected:activeDebugTab===id}} onPress={()=>openDebug(id)}
            style={({pressed})=>[debugStyles.debugTabButton,activeDebugTab===id && {borderBottomColor:debugColors.selection},
              pressed && {backgroundColor:debugColors.tint}]}>
            <Text style={activeDebugTab===id ? [debugStyles.text,{fontWeight:'600'}] : debugStyles.hint}>{label}</Text>
          </Pressable>)}
        </View>)}
      </View>
      {activeDebugTab === 'inkPreview' && inkPreview && <ScrollView keyboardShouldPersistTaps="handled"
        contentContainerStyle={styles.parameterContent}>
        <NativeInkPreviewControls key={demoControllerKey(controller)} preview={inkPreview} brush={ink ? brush : null} />
      </ScrollView>}
      {activeDebugTab === 'canvasResolution' && <ScrollView keyboardShouldPersistTaps="handled" contentContainerStyle={styles.parameterContent}>
        <CanvasResolutionControls controller={controller} ready={ready} width={state?.surface.width ?? 0}
          height={state?.surface.height ?? 0} displayScale={windowsCanvasScale} />
      </ScrollView>}
      {activeDebugTab === 'diagnostics' && <ScrollView keyboardShouldPersistTaps="handled" contentContainerStyle={styles.parameterContent}>
        {inlineDiagnostic && diagnosticsHost
          ? <DiagnosticsDialog key={demoControllerKey(controller)} {...inlineDiagnostic} files={files} restore={diagnosticsHost.restore}
              video={DemoVideo && ready ? {inserted:!!videoAnchor,toggle:toggleVideo} : undefined} />
          : <Text style={styles.hint}>{error || '正在读取诊断…'}</Text>}
      </ScrollView>}
      {activeDebugTab === 'drawing' && <ScrollView keyboardShouldPersistTaps="handled" contentContainerStyle={styles.parameterContent}>
        <DrawingPresetDialog initial={drawingPreset} fonts={fonts} apply={applyDrawingDefaults} />
      </ScrollView>}
      {activeDebugTab === 'parameters' && <ScrollView ref={parameterScroll} keyboardShouldPersistTaps="handled" contentContainerStyle={styles.parameterContent}>
        <ParameterForm.Provider value>
          <InkPreviewParameters key={demoControllerKey(controller)} preview={inkPreview} holdMs={inkPreviewHoldMs}
            onChangeHold={ms => run(async () => {
              if (!Number.isInteger(ms) || ms < 0 || ms > 1000) throw new Error('请输入 0–1000 之间的整数毫秒数');
              setInkPreviewHoldMs(await controller.diagnostics.setInkPreviewHoldMs(ms));
            })}>
            {previewColorControls}
          </InkPreviewParameters>
          <React.Fragment key={parameterScope}>
            {!ink && <Text style={[debugStyles.hint,{marginTop:10}]}>{contextTitle}</Text>}
            {renderParameterSection('画笔',brushProperties)}
            {selecting && !selectedCount && <Text style={styles.hint}>{DEMO_POINT_HINT}</Text>}
            {renderParameterSection('工具选项', erasing && (
              <View style={{gap:9}}>
                <QuickChoices label="擦除方式" options={[...DEMO_ERASER_MODES].reverse()} value={eraser} onChoose={mode => selectTool(mode as Tool)} />
                {eraserSizes(true)}
              </View>
            ))}
            {renderParameterSection(DEMO_PARAMETER_SECTIONS.fill,style && fillAvailable ?
              <ShapeFields menu="fill" appearance={style} change={changeAppearance} /> : tableFillField,'fill')}
            {renderParameterSection(DEMO_PARAMETER_SECTIONS.stroke,style && strokeAvailable &&
              <ShapeFields menu="stroke" appearance={style} change={changeAppearance} />,'stroke')}
            {renderParameterSection(DEMO_PARAMETER_SECTIONS.routing,connectorFields,'routing')}
            {renderParameterSection(floatingKind === 'ink' ? '位置' : DEMO_PARAMETER_SECTIONS.more,
              (style?.writable || objectSize || inkPosition || selectedImage?.editable || table?.editable) && (
              <>
                {style?.writable && <ShapeFields menu="more" appearance={style} radius={radiusAvailable} change={changeAppearance} />}
                {objectSize}
                {positionFields}
                {imageSize}
                {tableFields}
              </>
            ),'more')}
            {renderParameterSection(DEMO_PARAMETER_SECTIONS.text, creatingText && textDefaults ? (<>
              <QuickChoices label="字体" options={resolveDemoFontChoices(fonts)} value={textDefaults.font ?? undefined}
                onChoose={font => changeTextDefaults({font})} />
              <ColorField label="文字颜色" value={textDefaults.color}
                onCommit={value => changeTextDefaults({color:parseColor(value,textDefaults.color[3])})} />
            </>) : !textSession && (selectedFormat || can('transform') && editsObjectText) && (<>
              {selectedFormat && <TextFields cell={Boolean(tableCellText)} value={selectedFormat} fonts={fonts} onFormat={formatText} />}
              {(editsObjectText || hasShapeText) && <DemoButton label="编辑文字" onPress={editSelectedText} />}
            </>),'text')}
            {renderParameterSection(DEMO_PARAMETER_SECTIONS.actions,actionsAvailable && !unlockOnly &&
              <View style={styles.wrappingGroup}>{groupCommands}{objectActions}</View>,'actions')}
            {!brushProperties && !selecting && !erasing && !creatingText && !style?.writable && !objectSize && !actionsAvailable && (
              <Text style={styles.hint}>{tool === tools.hand.toolCode ? '拖动画板移动视角' : '选择工具或对象以调整参数'}</Text>
            )}
            {error ? <Text style={styles.errorText}>{error}</Text> : null}
          </React.Fragment>
        </ParameterForm.Provider>
      </ScrollView>}
    </ChromePanel>
    </DebugScope.Provider>
  );

  const inGroup = Boolean(selection?.groupScope && !crop);
  const exitGroup = inGroup && <DemoButton label="退出组合" icon="leave" withLabel variant={landscape ? 'object' : undefined}
    onPress={() => {
      setDockMenu(undefined);
      actOnSelection(() => controller.leaveGroup(), true);
    }} />;
  const compactGrouping = !landscape && !dockMenu && !showParameters && !crop && (inGroup || can('group') || can('ungroup'));
  const showSelectionToolbar = (inGroup || (floatingKind && selection?.bounds)) && shapeTargetKey && state && !activeContacts && !textSession &&
    (landscape ? inGroup || crop || unlockOnly || menus.length || selectedImage?.available || editableObjectText : compactGrouping);
  const selectionCommands = <>
    {!crop && !unlockOnly && groupCommands}
    {crop && (
      <>
        <RangeField key={crop.token} range={['图片缩放 (%)', cropMinimum, 400, 1]} value={Math.round(crop.scale * 100)}
          disabled={cropMinimum >= 400} onCommit={percent => zoomCrop(crop.token, percent)} />
        <DemoButton label="完成裁剪" icon={landscape ? 'done' : undefined} variant={landscape ? 'object' : undefined}
          primary onPress={() => runCropAction(() => controller.commitCrop(crop.token))} />
        <DemoButton label="取消裁剪" icon={landscape ? 'cancel' : undefined} variant={landscape ? 'object' : undefined}
          onPress={() => runCropAction(() => controller.cancelCrop(crop.token))} />
      </>
    )}
    {unlockOnly && <DemoButton label="解锁" icon="unlock" variant="object"
      onPress={() => actOnSelection(() => controller.unlockSelection(), true)} />}
    {!crop && !unlockOnly && editsObjectText && editableObjectText && !selectedFormat &&
      <DemoButton label="编辑文字" icon="edit" variant="object" onPress={editSelectedText} />}
    {!crop && !unlockOnly && floatingKind === 'image' && selection && selectedImage?.available && (
      <>
        <DemoButton label="替换图片" icon={landscape ? 'replace' : undefined} variant={landscape ? 'object' : undefined}
          disabled={!selectedImage.editable || !files.pickImage || importing}
          description={!files.pickImage ? '当前宿主未提供图片选择' : undefined}
          onPress={() => importImage({objectId: selectedImage.objectId, generation: selection.generation, selectionRevision: selection.selectionRevision})} />
        <DemoButton label="裁剪" icon={landscape ? 'crop' : undefined} variant={landscape ? 'object' : undefined}
          disabled={!selectedImage.editable} onPress={() => startCrop(selectedImage.objectId)} />
        <DemoButton label="下载原图" icon={landscape ? 'download' : undefined} variant={landscape ? 'object' : undefined}
          disabled={!files.shareImage} description={!files.shareImage ? '当前宿主未提供文件分享' : undefined}
          onPress={downloadSelectedImage} />
      </>
    )}
    {!unlockOnly && floatingKind === 'table' && table?.editable && tableTarget && cellTarget && (
      <>
        <DemoButton label="添加行" icon={landscape ? 'addRow' : undefined} variant={landscape ? 'object' : undefined}
          disabled={table.rows.length >= 64 || (table.rows.length+1)*table.columns.length > 1024}
          onPress={() => actOnSelection(() => controller.table.insertRow({...tableTarget, index: tableRow + 1}))} />
        <DemoButton label="添加列" icon={landscape ? 'addColumn' : undefined} variant={landscape ? 'object' : undefined}
          disabled={table.columns.length >= 64 || table.rows.length*(table.columns.length+1) > 1024}
          onPress={() => actOnSelection(() => controller.table.insertColumn({...tableTarget, index: tableColumn + 1}))} />
        <DemoButton label="编辑文字" icon={landscape ? 'edit' : undefined} variant={landscape ? 'object' : undefined}
          onPress={() => actOnSelection(() => controller.table.edit(cellTarget),true)} />
      </>
    )}
  </>;
  const badge = useInkBadge(ink && ready && !crop && selectedBrushId && selectedBrushId !== 'laser' ? inkPreview : undefined,
    selectedBrushId ?? 'round', brush ? brush.opacity * brush.color[3] : 0);
  const openEraser = () => {
    if (!erasing) choose(()=>selectTool(eraser));
    else if (landscape) toggleDock('eraserTray');
    else showCompact(dockMenu==='pens' ? undefined : 'pens');
  };
  const rack = <PenRack brushes={brushes} storage={demoSettings} erasing={erasing} dark={chromeTheme.mode==='dark'}
    width={landscape ? brushTrayWidth : viewport.width-128} fixedSlotWidth={isWindows} penSlot={windowsDock.penSlot} desktopHover={isWindows}
    edge={isWindows ? windowsDock.edge : undefined} ready={ready && !crop}
    active={ink ? selectedBrushId : undefined} color={id=>{
      const value = id===selectedBrushId ? brush?.color : brushTray.readColor(id);
      return value ? hexColor(demoBoardColor(value,chromeTheme.paintMode)) : demoBoardSwatch(DEMO_BRUSH_NIB_COLORS[id],chromeTheme.mode);
    }}
    badge={badge && <View testID={'ink-badge-'+badge} pointerEvents="none" style={{position:'absolute',top:5,right:3,
      width:6,height:6,borderRadius:3,backgroundColor:badge==='ready'?'#359980':'#c78a38'}}/>}
    select={pen=>{
      if (ink && pen.id===selectedBrushId) {
        if (landscape) toggleDock('inkWidth');
        else showCompact(dockMenu==='pens'?undefined:'pens');
      } else choose(()=>selectBrush(pen));
    }} erase={openEraser} />;
  const dockEdgeKey=(key:string)=>{
    const edges:Record<string,WindowsDockEdge>={ArrowUp:'top',ArrowRight:'right',ArrowDown:'bottom',ArrowLeft:'left',
      top:'top',right:'right',bottom:'bottom',left:'left'};
    if(edges[key])setDockEdge(edges[key]);
  };
  const setPenCapacity=(value:number,commit:boolean)=>{
    const next=Math.max(1,Math.min(9,resizeLimit.current,Math.round(value)));
    resizeCurrent.current=next;setResizePreview(commit ? undefined : next);
    if(commit)saveDockPreferences({penSlots:next});
  };
  const startPenResize=()=>{
    resizeStart.current=Math.max(1,Math.floor(windowsDock.penWidth/windowsDock.penSlot));
    resizeCurrent.current=resizeStart.current;
    resizeLimit.current=Math.max(resizeStart.current,Math.min(windowsDock.vertical && windowsDock.visiblePinned.length>4 ? 4 : 9,
      Math.floor((windowsDock.available-(windowsDock.length-windowsDock.penWidth))/windowsDock.penSlot)));
  };
  const pinButton=(id:WindowsDockTool)=>{
    const item=pinOptions.find(value=>value.id===id)!;
    return <View key={id} ref={view=>{pinViews.current[id]=view;}} collapsable={false}
      style={{width:windowsDock.cell,height:windowsDock.cell,alignItems:'center',justifyContent:'center',
        ...(id==='select' ? {} : windowsDock.vertical ? {marginBottom:windowsDock.gap} : {marginRight:windowsDock.gap})}}>
      <DemoButton label={item.label} icon={item.icon} variant="tool" toolSize={windowsDock.cell} iconSize={id==='shape'?(compactWindows?28:32):id==='select'?25:24}
        buttonRef={id==='shape'?shapeTrigger:undefined} expanded={id==='shape'?dockMenu==='shape':undefined}
        {...pinItemAction(id)} disabled={!ready || !!crop || id==='image' && (!files.pickImage || importing)} />
      {pinEditing && <Pressable testID={'unpin-'+id} accessibilityRole="button" accessibilityLabel={'取消固定'+item.label}
        onPress={()=>togglePinned(id)} style={{position:'absolute',right:0,top:0,width:23,height:23,borderRadius:12,
          backgroundColor:chromeColors.surface,borderWidth:1,borderColor:chromeColors.edge,alignItems:'center',justifyContent:'center'}}>
        <ChromeIcon icon="minus" color={chromeColors.ink} size={13} />
      </Pressable>}
    </View>;
  };
  const objectName = {
    shape:'图形', sticky:'便签', text:'文字', ink:'笔迹', connector:'连线', image:'图片', table:'表格', selection:'对象',
  }[floatingKind ?? 'selection'];
  const narrowControls = !landscape && (crop ? (
    <View pointerEvents="box-none" style={[styles.dockFrame,styles.chromeFrame,{bottom:16}]}>
      <View style={[styles.panel,{width:narrow.sheetWidth,marginHorizontal:0,maxHeight:viewport.height-24}]}>
        <ScrollView contentContainerStyle={styles.parameterContent} keyboardShouldPersistTaps="handled">
          {selectionCommands}
        </ScrollView>
      </View>
    </View>
  ) : (
    <CompactChrome preferences={preferences} width={viewport.width} height={viewport.height} darkMode={chromeTheme.mode==='dark'}
      ready={ready} menu={compactMenu(dockMenu)} show={showCompact} title={activeTitle}
      rename={rename} openConsole={() => openDebug('parameters')} consoleOpen={showParameters}
      icon={(icon,color,size,tilted,accent)=><ChromeIcon {...{icon,color,size,tilted,accent}} />}
      navigation={<>{mapButton}<DemoButton label={zoomText} accessibilityLabel={'缩放比例 '+zoomText}
        onPress={()=>showCompact('zoom')} /></>}
      history={<>{historyButton('undo')}{historyButton('redo')}</>}
      tools={dockItems}
      selected={objectsSelected ? selectedCount > 1 ? '编辑已选的 '+selectedCount+' 个对象' : '编辑'+objectName : undefined}
      currentShape={activeShape?.id} selectShape={id=>{setShapeColors(false);selectShape(id)}} shapeSwatch={shapeSwatch} shapePalette={shapePalette}
      rack={rack} brush={brushChoice} size={brush?.size} erasing={erasing} eraserPanel={eraserPanel}
      setWidth={size=>changeBrush(()=>({size}))}
      penPalette={penPalette}>
      {dockMenu === 'history' ? <>
        <View style={styles.wrappingGroup}>
          {mapButton}{zoomButton(DEMO_BOARD_ZOOM[0])}
          <DemoButton label={zoomText} accessibilityLabel={'缩放比例 '+zoomText} onPress={()=>showCompact('zoom')} />
          {zoomButton(DEMO_BOARD_ZOOM[1])}{fitButton()}
        </View>

      </> : dockMenu === 'objects' ? <>
        <View style={styles.wrappingGroup}>
          {exitGroup}
          {selectionCommands}
          {!unlockOnly && menus.map(name => name !== 'alignment' &&
            <DemoButton key={name} label={name==='actions'?'More actions':DEMO_PARAMETER_SECTIONS[name]} active={activeShapeMenu===name}
              onPress={()=>setShapeMenu(shapeTargetKey && name!==activeShapeMenu ? {name,key:shapeTargetKey} : undefined)} />)}
        </View>
        {quickMenu && <View style={{gap:8,marginVertical:8}}>{quickMenu}</View>}
        {!unlockOnly && <DemoButton label="详细参数" onPress={()=>openDebug('parameters')} />}
      </> : <>
        {dockContents}
      </>}
    </CompactChrome>
  ));

  const codexMount = ready && state
    ? [state.documentId, state.target.runtimeEpoch, state.target.viewId, viewBasis].join(':') : undefined;
  const chrome = (
    <>
      {isWindows && <WindowsCodexPrompt mount={codexMount}
        controller={controller} isCurrentBoard={isCurrentBoard} Button={DemoButton} colors={chromeColors}
        viewportWidth={viewport.width} viewportHeight={viewport.height} topInset={panelTop} bottomInset={bottomInset}
        leftInset={dockLeftInset} rightInset={dockRightInset}
        railBottom={dockBottom} railHeight={railHeight} bottomDock={!dockHidden && windowsDock.edge==='bottom'}
        railLeftInset={windowsDock.compact ? dockGutter : dockGutter + windowsNavWidth + chromeGap}
        railRightInset={windowsDock.showPages ? dockGutter + (responsiveLayout?.pageWidth ?? 120) + chromeGap : dockGutter}
        externalState={localLive?.state} externalStatus={slowDraw.status}
        onCommitted={promptDrawing.onCommitted} onDrawingState={promptDrawing.onDrawingState} compact={compactWindows}
        visible={!!codexMount && surfaceEnabled && !dockDragging && !pinDragging && !dockMenu && !mapOpen && !propertyPanel &&
          !showSelectionToolbar && !placingComment && !crop && !textSession && !settingsOpen && !liveOpen && !exporting &&
          !importing && !creatingBoard && !switchDialog && !renaming && !background} />}
      {(hasNativePopup && landscape ? surfaceEnabled && viewMounted && state : showSelectionToolbar) ? (
        <SelectionToolbar selection={showSelectionToolbar ? selection : undefined} camera={state?.camera} viewport={viewport}
          topInset={panelTop} bottomInset={bottomInset} leftInset={dockLeftInset}
          rightInset={Math.max(dockRightInset,showParameters || dockMenu === 'navigator' ? parameterWidth + (dockRightInset || dockGutter) : 0)}
          menus={compactGrouping || crop || unlockOnly || !objectsSelected ? [] : menus} activeMenu={activeShapeMenu} appearance={style}
          tableFill={tableColor ? {color:tableColor,mixed:tableFillMixed} : undefined}
          textColor={selectedFormat && !selectedFormatMixed ? selectedTextColor : undefined}
          onOpen={openParameterSection} onDismiss={dismissSelectionMenu} activeTrigger={activeSelectionTrigger} quick={quickMenu}
          popupRef={selectionPopupRef} compact={compactParameters} onQuickLayout={setQuickHeight} exitGroup={exitGroup}>
          {compactGrouping ? groupCommands : selectionCommands}
        </SelectionToolbar>
      ) : null}

      {landscape ? <>
      <View style={[styles.chromeLeft, styles.documentTools, {top:dockTop,left:dockGutter,
        maxWidth: responsiveLayout?.titleWidth}, editorChrome && {alignItems:'flex-start'}]}>
        <DemoChromeBar shellStyle={[styles.headerShell,compactWindows && {height:40}]} style={[styles.chromeDock, styles.identity,
          compactWindows && {height:40}, {maxWidth:responsiveLayout?.titleWidth ?? (landscape ? 215 : '100%')}]}
          testID="demo-board-identity">
          {landscape && showBoardHome && switchBoards && <DemoButton label="返回画板列表" icon="home" variant="header"
            disabled={!ready} onPress={openBoardList} />}
          <DemoButton label={activeTitle} accessibilityLabel={`${DEMO_BOARD_CHROME.rename}（${activeTitle}）`}
            variant={landscape ? 'header' : undefined} truncate
            onPress={rename} />
          <DemoButton label={DEMO_BOARD_CHROME.menu} icon={isWindows ? (dockMenu === 'board' ? 'chevronUp' : 'chevron') : landscape ? 'more' : 'menu'}
            buttonRef={isWindows ? boardTrigger : undefined} variant={landscape ? 'header' : undefined} expanded={landscape ? dockMenu === 'board' : undefined} {...dockItems.board} />
        </DemoChromeBar>
        {landscape && !topStacked && (!isWindows || !ready || importing || !!error) &&
          <Status text={status} error={error} inline />}
      </View>
      <View style={[styles.chromeRight, {top:dockTop,right:dockGutter}]}
        onLayout={({nativeEvent:{layout}})=>{setRightChromeWidth(value=>value===layout.width?value:layout.width);refreshWindowsChrome?.();}}>
        {isWindows && !dockHidden && windowsDock.historyTop && <ChromePanel radius={16} testID="demo-history"
          style={[styles.panel, {marginHorizontal:0,height:46,paddingHorizontal:4,flexDirection:'row',alignItems:'center'}]}>
          {historyButton('undo','header')}{viewport.width > 390 && historyButton('redo','header')}
        </ChromePanel>}
        <DemoChromeBar shellStyle={[styles.headerShell,compactWindows && {height:40}]} style={[styles.chromeDock, styles.headerGroup,compactWindows && {height:40},
          isWindows && {width:80}]}
          testID="demo-parameters-entry">
          <DemoButton label={DEMO_BOARD_CHROME.parameters} icon="parameters" buttonRef={isWindows ? debugTrigger : undefined} variant="header" debug={!isWindows && !editorChrome} expanded={showParameters} disabled={!ready || !!crop}
            onPress={() => parametersOpen ? closeParameters() : openDebug('parameters')} />
          {isWindows ? <DemoButton label="导入图片" icon="image" variant="header" disabled={!ready || !files.pickImage || importing}
            onPress={() => choose(() => importImage())} /> :
            <DemoButton label={DEMO_BOARD_CHROME.share} icon="share" variant="header" disabled description="当前宿主未接入画板分享" />}
        </DemoChromeBar>
      </View>
      {isWindows ? !dockHidden && <View pointerEvents="box-none" testID="windows-dock-frame" onLayout={refreshWindowsChrome}
        style={{position:'absolute',zIndex:6,left:dockFrame.x,top:dockFrame.y,width:dockFrame.width,height:dockFrame.height}}>
        <DemoChromeBar testID="demo-dock" style={windowsDock.vertical
          ? {width:windowsDock.thickness,height:windowsDock.length,paddingHorizontal:0,paddingTop:4,paddingBottom:12}
          : {width:windowsDock.length,height:windowsDock.thickness,paddingLeft:4,paddingRight:12}}
          shellStyle={{...(windowsDock.vertical
            ? {height:'100%',top:0,left:windowsDock.edge==='right'?2:0,right:windowsDock.edge==='left'?2:0}
            : {height:windowsDock.thickness-2,top:windowsDock.edge==='bottom'?2:0}),opacity:dockDragging ? .65 : 1,
            ...(pinOverDock ? {borderWidth:2,borderColor:chromeColors.selection} : {})}}>
          <View ref={dockInner} collapsable={false} style={[windowsDock.vertical
            ? {width:windowsDock.thickness,flexDirection:'column',alignItems:'center'}
            : {height:windowsDock.thickness,flexDirection:'row',alignItems:'center'},dockDragging && {opacity:.2}]}>
            {windowsDock.showHandle && <DockGrip gripRef={dockHandle} active={pinEditing} testID="dock-move-handle" label="移动工具栏"
              hint="拖动到画板边缘停靠；点击编辑固定工具，也可用方向键移动" color="#828897"
              horizontalDots={windowsDock.vertical} style={windowsDock.vertical?{width:54,height:44}:{width:32,height:46}}
              actions={[{name:'top',label:'停靠上方'},{name:'right',label:'停靠右侧'},
                {name:'bottom',label:'停靠下方'},{name:'left',label:'停靠左侧'}]}
              onKey={dockEdgeKey} onTap={()=>setPinEditing(value=>!value)}
              onBegin={(x,y)=>{dockDragStart.current={x:x-viewport.x,y:y-viewport.y};}}
              onMove={(dx,dy)=>{setDockDragging(true);setDockDragPoint({x:dockDragStart.current.x+dx,y:dockDragStart.current.y+dy});}}
              onCancel={()=>{setDockDragging(false);setDockDragPoint(undefined);}}
              onDrop={(x,y)=>setDockEdge(windowsDockEdgeAt(x-viewport.x,y-viewport.y,viewport.width,viewport.height))} />}
            {windowsDock.visiblePinned.filter(id=>id==='select').map(pinButton)}
            {!windowsDock.compact && <View style={[styles.chromeDivider,windowsDock.vertical
              ? {width:30,height:1,marginTop:5,marginBottom:compactWindows?6:15} : {height:30,marginLeft:5,marginRight:compactWindows?6:15}]} />}
            {rack}
            {!windowsDock.compact && <DockGrip testID="dock-resize-handle" label="调整显示画笔数量"
              hint="沿笔盘拖动，或使用方向键增减显示的画笔" color={chromeColors.muted}
              style={windowsDock.vertical?{width:54,height:25}:{width:25,height:54}}
              separator={windowsDock.vertical?'vertical':'horizontal'} onBegin={startPenResize}
              onMove={(dx,dy)=>setPenCapacity(resizeStart.current+(windowsDock.vertical?dy:dx)/windowsDock.penSlot,false)}
              onDrop={()=>setPenCapacity(resizeCurrent.current,true)} onCancel={()=>setResizePreview(undefined)}
              actions={[{name:'increment',label:'增加画笔'},{name:'decrement',label:'减少画笔'}]}
              onKey={key=>{startPenResize();setPenCapacity(resizeStart.current+(['ArrowRight','ArrowDown','increment'].includes(key)?1:-1),true);}} />}
            {windowsDock.visiblePinned.filter(id=>id!=='select').map(pinButton)}
            <View style={{width:windowsDock.cell,height:windowsDock.cell,alignItems:'center',justifyContent:'center'}}>
              <DemoButton label="插入" icon={moreOpen?'close':'insert'} buttonRef={moreTrigger} variant="tool" toolSize={windowsDock.cell} iconSize={compactWindows ? 25 : 29}
                expanded={moreOpen} {...dockItems.insert} active={dockItems.insert.active} disabled={!ready || !!crop} />
            </View>
          </View>
        </DemoChromeBar>
      </View> : <View pointerEvents="box-none" style={[styles.dockFrame, styles.chromeFrame, {bottom: toolBottom,flexDirection:'row',justifyContent:'center',gap:chromeGap}]} onLayout={refreshWindowsChrome}>
        <DemoChromeBar testID="demo-dock" style={{height:68,paddingHorizontal:14}}
          shellStyle={{height:68,top:0}}>
          <View style={{height:68,flexDirection:'row',alignItems:'center',gap:3}}>
            {(['hand','select','ink','sticky','shape','insert'] as const).filter(id=>!isWindows ||
              (id==='ink' || id==='insert' || id==='select' && windowsDock.showSelect || id==='shape' && windowsDock.showShape)).map(id=>{
              if (id==='ink') return <React.Fragment key={id}>
                {(!isWindows || !windowsDock.phone) && <View style={[styles.chromeDivider,{marginHorizontal:8}]}/>}
                {rack}
                {(!isWindows || !windowsDock.phone) && <View style={[styles.chromeDivider,{marginHorizontal:8}]}/>}
              </React.Fragment>;
              const item=DEMO_LANDSCAPE_TOOLS.find(t=>t.id===id)!;
              const choice=toolbarChoices[id];
              return <View key={id} style={{width:46,alignItems:'center'}}>
                <DemoButton label={item.label} description={choice?.label} icon={id==='insert' && moreOpen?'close':choice?.icon ?? id}
                  buttonRef={isWindows && id==='insert' ? moreTrigger : isWindows && id==='shape' ? shapeTrigger : undefined}
                  variant="tool" iconSize={isWindows ? 24 : 21} expanded={id==='insert'?moreOpen:id==='shape'?dockMenu===id:undefined}
                  {...dockItems[id]} active={dockItems[id].active && (id==='insert'||!moreOpen)} disabled={!ready || !!crop}/>
              </View>;
            })}
          </View>
        </DemoChromeBar>
      </View>}
      {isWindows && dockDragging && dockDragPoint && <ChromePanel testID="dock-drag-preview" pointerEvents="none" radius={14}
        style={[styles.panel,{position:'absolute',zIndex:9,marginHorizontal:0,width:54,height:54,
          left:Math.max(0,Math.min(viewport.width-54,dockDragPoint.x-27)),top:Math.max(0,Math.min(viewport.height-54,dockDragPoint.y-27)),
          alignItems:'center',justifyContent:'center'}]}>
        <ChromeIcon icon={erasing?'eraser':selectedBrushId ?? 'round'} color={chromeColors.icon} size={28} />
      </ChromePanel>}
      {isWindows && pinDragging && <ChromePanel testID="pin-drag-preview" pointerEvents="none" radius={14}
        style={[styles.panel,{position:'absolute',zIndex:9,marginHorizontal:0,width:120,height:46,
          left:Math.max(0,Math.min(viewport.width-120,pinDragging.x-60)),top:Math.max(0,Math.min(viewport.height-46,pinDragging.y-23)),
          flexDirection:'row',gap:8,alignItems:'center',justifyContent:'center',borderColor:chromeColors.selection}]}>
        <ChromeIcon icon={pinOptions.find(item=>item.id===pinDragging.id)?.icon ?? 'shape'} color={chromeColors.icon} size={20} />
        <Text style={styles.text}>{pinOptions.find(item=>item.id===pinDragging.id)?.label}</Text>
      </ChromePanel>}
      {isWindows && !dockHidden && !windowsDock.historyTop && <ChromePanel radius={16} testID="demo-history"
        style={[styles.panel,{position:'absolute',zIndex:6,
          left:windowsDock.vertical ? dockFrame.x+(compactWindows ? 8 : 10) : dockFrame.x+dockFrame.width+8,
          top:windowsDock.vertical ? dockFrame.y+dockFrame.height+8 : dockFrame.y+11,
          marginHorizontal:0,flexDirection:windowsDock.vertical?'column':'row',alignItems:'center',
          ...(windowsDock.vertical?{width:compactWindows ? 42 : 48,height:compactWindows ? 82 : 94}:{}),
          backgroundColor:chromeColors.workspace,borderColor:chromeColors.workspace,boxShadow:'none'}]}>
        {historyButton('undo','dock')}{historyButton('redo','dock')}
      </ChromePanel>}
      {(!isWindows || !windowsDock.compact) &&
      <DemoChromeBar alignBottom shellStyle={compactWindows ? {height:railHeight} : undefined} style={[styles.chromeDock, styles.chromeLeft, styles.navigationRow, {
        bottom:dockBottom,left:dockGutter,height:railHeight,
      }, isWindows ? {width:windowsNavWidth} : responsiveLayout && {width:responsiveLayout.navigationWidth}]} testID="demo-board-navigation">
        {(!isWindows || viewport.width > 1150) && <>{mapButton}<View style={navigationDivider} /></>}
        {!foldZoom && zoomButton(DEMO_BOARD_ZOOM[0])}
        <DemoButton label={zoomText} accessibilityLabel={`缩放比例 ${zoomText}`} variant={navigationVariant} submenu
          buttonRef={isWindows ? zoomTrigger : undefined} disabled={!ready} expanded={dockMenu === 'zoom'} onPress={() => toggleDock('zoom')} />
        {!foldZoom && zoomButton(DEMO_BOARD_ZOOM[1])}
        {!foldFit && fitButton()}
        {!isWindows && <><View style={navigationDivider} />
          <View testID="demo-history" style={{flexDirection:'row',alignItems:'center',gap:chromeMetrics.railGap}}>
            {historyButton('undo')}{historyButton('redo')}
          </View></>}
      </DemoChromeBar>}
      {landscape && (!isWindows || windowsDock.showPages) && <DemoChromeBar alignBottom shellStyle={compactWindows ? {height:railHeight} : undefined} style={[styles.chromeDock, styles.pageNavigation, {
        right:dockGutter,bottom:dockBottom,
      }, responsiveLayout && {width:responsiveLayout.pageWidth,height:railHeight}]} testID="demo-page-navigation">
        {showPageArrows && <DemoButton label="上一页" icon="chevronLeft" variant={navigationVariant} iconSize={navigationIconSize} disabled />}
        <Text style={[styles.zoomLevel, styles.tabletFooterContent]} numberOfLines={1}
          accessibilityLabel="第 1 页，共 1 页">1 / 1</Text>
        {showPageArrows && <DemoButton label="下一页" icon="chevronRight" variant={navigationVariant} iconSize={navigationIconSize} disabled />}
        <View style={navigationDivider} />
        <DemoButton label={DEMO_BOARD_CHROME.navigator} icon="pages" variant={navigationVariant} iconSize={navigationIconSize}
          expanded={dockMenu === 'navigator'} disabled={!ready} onPress={openNavigator} />
      </DemoChromeBar>}
      {landscape && mapOpen && <ChromePanel radius={7} style={[styles.panel, styles.mapPanel, {
        left:dockLeftInset || dockGutter, bottom:bottomStacked || (isWindows && viewport.width <= 1150) ? actionBottom : dockBottom + railHeight + chromeGap,
      }]}>
        {isWindows && (viewport.width <= 1150 || windowsDock.compact) && <View style={{alignSelf:'flex-end'}}>
          <DemoButton label="关闭地图" icon="close" variant="header" onPress={() => {
            setMapPinned(false);
            requestAnimationFrame(() => (windowsDock.compact ? boardTrigger : zoomTrigger).current?.focus());
          }} />
        </View>}
        {mapContent}
      </ChromePanel>}
      {dockMenu && showDockPanel && (
        <View pointerEvents="box-none" onLayout={refreshWindowsChrome} onAccessibilityEscape={() => setDockMenu(undefined)}
          style={[styles.dockFrame, styles.panelFrame,
          bottomPanel ? {bottom: landscape && dockMenu === 'zoom' && !bottomStacked ? dockBottom + railHeight + chromeGap
            : widthMenu ? bottomInset-2 : bottomInset}
            : {top:panelTop},
          (widthMenu || dockMenu === 'eraserTray') && {paddingRight:49},
          moreOpen && {alignItems:'flex-end',right:isWindows && windowsDock.phone ? dockGutter : Math.max(8,(viewport.width-dockWidth)/2)},
          isWindows && dockMenu === 'shape' && {alignItems:'flex-end',right:windowsDock.phone ? dockGutter : Math.max(8,(viewport.width-dockWidth)/2+40)},
          isWindows && windowsDock.phone && (widthMenu || dockMenu === 'eraserTray') && {alignItems:'flex-end',right:dockGutter,paddingRight:0},
          (boardMenu || dockMenu === 'map') && [styles.leftPanel, (editorChrome || isWindows) && {left:boardMenu && dockLeftInset ? dockLeftInset : dockGutter}],
          navigator && styles.rightPanel,
          landscape && navigator && {bottom:bottomInset,right:dockRightInset || dockGutter},
          landscape && dockMenu === 'zoom' && [styles.leftPanel,{left:dockGutter + 8 + chromeMetrics.cell * (foldZoom ? 1 : 2)}],
          windowsPanelPosition]}>
          <ChromePanel key={dockMenu} radius={moreOpen ? 17 : dockMenu === 'map' ? 7 : 9} style={[styles.panel, styles.dockPanel, {
            maxWidth: Math.min(ui(520), Math.max(1, viewport.width - 2 * dockGutter - (windowsToolPanel && windowsDock.vertical ? 76 : 0))),
            maxHeight: windowsToolPanel ? windowsPanelHeight : dockPanelMaxHeight,
          }, landscape && navigator && {width:parameterWidth,flex:1}, isWindows && dockMenu === 'zoom' && {width:124},
          dockMenu === 'map' && styles.mapDockPanel,
          (dockMenu === 'eraserTray' || dockMenu === 'eraser') && {width:276},
          widthMenu && {width:chromeMetrics.cell>=44 ? 292 : 248},
          moreOpen && {width:isWindows ? 230 : 174,borderRadius:17},
          glassChrome && styles.glassSurface]} testID="demo-dock-panel">
            {glassChrome && <DemoGlassBackdrop cornerRadius={9} />}
            <ScrollView style={styles.dialogScroll} contentContainerStyle={widthMenu ? styles.widthContent : toolbarMenu && editorChrome ? styles.toolMenuContent : styles.dockPanelContent}
              keyboardShouldPersistTaps="handled">
              {landscape && navigator && <View style={styles.parameterHeader}>
                <Text style={styles.parameterHeading}>页面导航</Text>
                <DemoButton label="关闭页面导航" icon="close" onPress={() => setDockMenu(undefined)} />
              </View>}
              <ChromeOptions.Provider value={landscape}>{dockContents}</ChromeOptions.Provider>
            </ScrollView>
          </ChromePanel>
        </View>
      )}
      {footerVisible && (
        <View pointerEvents="box-none" style={[styles.dockFrame, styles.actionFrame, {bottom: actionBottom}]} onLayout={refreshWindowsChrome}>
          <ChromePanel style={[styles.panel, styles.actionDock]} testID="demo-object-actions">
            <ScrollView horizontal keyboardShouldPersistTaps="handled" contentContainerStyle={styles.dockContent}>
              {objectActions}
            </ScrollView>
          </ChromePanel>
        </View>
      )}
      </> : narrowControls}
      {(!landscape || topStacked) && (!ready || importing || !!error) && (
        <View pointerEvents="none" style={[styles.statusPosition, {bottom:bottomInset}]}>
          <Status text={status} error={error} compact />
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
            showPaper(await paperView.apply(value));
            setBackground(undefined);
            setDockMenu(undefined);
          }} />
      )}
      {exporting && shareImage && (
        <ExportDialog onClose={() => setExporting(false)} onExport={async options => {
          const image = await controller.exportImage(options);
          const filename = 'axiom-board.' + (image.mimeType === 'image/png' ? 'png' : options.format === 'jpeg' ? 'jpeg' : 'jpg');
          await shareImage(filename, image.bytes);
        }} />
      )}
      {settingsOpen && <EditorSettings dark={chromeTheme.mode==='dark'} touch={touch} compact={!landscape}
        close={()=>setSettingsOpen(false)} preferences={preferences} build={build}
        glass={landscape && NativeDemoGlass ? chromeTheme.glassEnabled : undefined}
        toggleTheme={()=>run(async()=>{
          const view=await paperView.switchTheme(chromeTheme.mode==='dark'?'light':'dark');
          showPaper(view);
          demoSettings.set({'axiom.demo.theme':view.appearance});
        })} setGlass={chromeTheme.setGlassEnabled}
        icon={(icon,color)=><ChromeIcon icon={icon} size={16} color={color} />} />}
      {liveOpen && surfaceEnabled && (localLive ?
        <DemoDialog title="Codex 本机连接" onClose={() => setLiveOpen(false)}>
          <WindowsLoopbackLiveControls live={localLive} Button={DemoButton} textStyle={styles.text} onClose={() => setLiveOpen(false)}
            busy={promptDrawing.working} cursorEnabled={showSlowCursor} onToggleCursor={() => setShowSlowCursor(value => !value)} />
        </DemoDialog> : <DemoLiveDialog controller={controller} onClose={() => setLiveOpen(false)} />)}
      {creatingBoard && onCreateBoard && <DrawingPresetDialog initial={preferences.preset}
        onClose={() => setCreatingBoard(false)} apply={onCreateBoard} />}
      {switchDialog && <DemoDialog title={DEMO_BOARD_CHROME.switchBoard} onClose={() => setSwitchDialog(undefined)}>
        {switchDialog.map(board => <DemoButton key={board.key} label={demoBoardTitle(board.name)} active={board.current}
          onPress={() => run(async () => {await board.select(); setSwitchDialog(undefined);})} />)}
      </DemoDialog>}
      {propertyPanel && (!isWindows || !textSession) && (
        <KeyboardAvoidingView pointerEvents="box-none" behavior={isIOS ? 'padding' : undefined} onLayout={refreshWindowsChrome}
          style={[styles.parameterFrame, {top:parameterTop,bottom:bottomInset,right:dockRightInset || dockGutter},
            !landscape && narrow.fullHeightConsole && {top:8,bottom:8}]}>
          {propertyPanel}
        </KeyboardAvoidingView>
      )}
      {editor?.token.session === textSession && editor && (
        <TextEditDialog key={textSession} snapshot={editor} fonts={fonts}
          onFormat={patch => editText(async () => {
            await controller.text.selectAll();
            await controller.text.format(typeof patch === 'function' ? patch() : patch);
          })}
          onApply={finishText} onCancel={() => editText(() => controller.text.escape())} />
      )}
    </>
  );

  const placeComment = ({nativeEvent}: GestureResponderEvent) => {
    if (!state || !placingComment) return;
    // Web Pressable delivers a click with offsets relative to the canvas cover.
    const {offsetX,offsetY,locationX,locationY}=nativeEvent as typeof nativeEvent & {offsetX?:number;offsetY?:number};
    const {x,y,scale}=state.camera;
    const point: [number,number]=[((offsetX ?? locationX)-x)/scale,((offsetY ?? locationY)-y)/scale];
    if (!point.every(Number.isFinite)) return;
    setLocalComment({id:'demo-local',title:'评论标记',point});
    setPlacingComment(false);
  };
  const measureViewport = ({nativeEvent: {layout}}: LayoutChangeEvent) => {
    setViewport(layout);
    refreshWindowsChrome?.();
  };
  return (
    <View ref={isWindows ? windowsChrome.root : undefined} collapsable={isWindows ? false : undefined}
      style={styles.root} onLayout={isWindows ? measureViewport : isIPad ? ({nativeEvent:{layout}}) => setWindowHeight(layout.height) : undefined}
      {...(isWindows && (activeShapeMenu || dockMenu || mapOpen || showParameters || pinEditing) ? {onKeyDown: (event: {nativeEvent: {key: string}; stopPropagation:()=>void}) => {
        if (event.nativeEvent.key !== 'Escape') return;
        event.stopPropagation();
        if (activeShapeMenu) { dismissSelectionMenu(true); return; }
        if (!dockMenu && pinEditing) {setPinEditing(false);requestAnimationFrame(()=>dockHandle.current?.focus());return;}
        const trigger = dockMenu === 'board' ? boardTrigger : dockMenu === 'zoom' ? (windowsDock.compact ? boardTrigger : zoomTrigger)
          : dockMenu === 'shape' && windowsDock.showShape ? shapeTrigger : dockMenu ? moreTrigger
            : mapOpen ? (viewport.width <= 1150 || windowsDock.compact ? (windowsDock.compact ? boardTrigger : zoomTrigger) : mapTrigger) : debugTrigger;
        if (dockMenu) setDockMenu(undefined);
        else if (mapOpen) setMapPinned(false);
        else if (showParameters) closeParameters();
        requestAnimationFrame(() => trigger.current?.focus());
      }} : {})}>
      <DemoTheme.Provider value={chromeTheme}>
        <LandscapeChrome.Provider value={responsiveLayout?.chrome ?? null}>
          <WindowsChromeLayout.Provider value={windowsChrome.layout}>
            <View style={styles.workspace}
              testID="canvas-workspace" onTouchStart={isWebDemo ? undefined : onCanvasPress}
              onLayout={isIPad || isWindows ? undefined : measureViewport}>
              {surfaceEnabled && viewMounted && <DemoCanvas style={styles.canvas} brushCursor={brushCursor}
                controller={controller} onCanvasPress={isWebDemo ? onCanvasPress : undefined}
                windowsChromeRegions={isWindows ? windowsChrome.regions : undefined}
                windowsPromptOutline={isWindows ? windowsChrome.promptOutline : undefined}
                windowsLiveCursor={isWindows ? slowDraw.cursor ?? promptDrawing.cursor : undefined}
                onWindowsDisplayScaleChange={isWindows ? ({nativeEvent}) => setWindowsCanvasScale(nativeEvent.scale) : undefined}
                windowsSelectionMenuOpen={isWindows ? !!activeShapeMenu : undefined}
                onWindowsSelectionMenuDismiss={isWindows ? ({nativeEvent: {restoreFocus}}) => dismissSelectionMenu(restoreFocus) : undefined} />}
              {DemoVideo && ready && state && videoAnchor && <DemoVideo
                left={videoAnchor.x*currentZoom+state.camera.x} top={videoAnchor.y*currentZoom+state.camera.y}
                width={videoAnchor.width*currentZoom} />}
              {ready && placingComment && <>
                <Pressable testID="comment-placement" accessibilityLabel="在画布上放置评论标记"
                  style={StyleSheet.absoluteFill} onPress={placeComment} />
                <View pointerEvents="none" style={[styles.commentHint,{backgroundColor:chromeColors.surface}]}>
                  <Text style={styles.text}>点击画布放置评论标记</Text>
                </View>
              </>}
              {ready && localComment && state && <View pointerEvents="none" testID="comment-marker"
                style={[styles.commentMarker,{left:localComment.point[0]*currentZoom+state.camera.x-54,
                  top:localComment.point[1]*currentZoom+state.camera.y-17,backgroundColor:chromeColors.surface}]}>
                <ChromeIcon icon="comment" color={chromeColors.ink} size={16} />
                <Text style={styles.text}>{localComment.title}</Text>
              </View>}
            </View>
            <PillChrome.Provider value={pill}>
              <GlassChrome.Provider value={glassChrome}>
              {isIPad ? (
              <SafeAreaView pointerEvents="box-none" style={StyleSheet.absoluteFill}>
                <View pointerEvents="box-none" style={styles.workspace} onLayout={measureViewport}>
                  {chrome}
                </View>
              </SafeAreaView>
              ) : chrome}
              </GlassChrome.Provider>
            </PillChrome.Provider>
          </WindowsChromeLayout.Provider>
        </LandscapeChrome.Provider>
      </DemoTheme.Provider>
    </View>
  );
}

function Status({text, error, compact, inline}: {text: string; error: string; compact?: boolean; inline?: boolean}) {
  const styles = useDemoStyles();
  return (
    <ChromePanel radius={8} pointerEvents="none"
      style={[styles.status, compact && styles.compactStatus, inline && styles.inlineStatus, !!error && styles.errorStatus]}>
      <Text accessibilityLiveRegion="polite" style={[styles.statusText, !!error && styles.errorText]} numberOfLines={1}>
        {error || text}
      </Text>
    </ChromePanel>
  );
}

function createDemoStyles(colors: DemoChromeColors, chrome?: ReturnType<typeof landscapeChromeMetrics>) {
  const landscape = !!chrome;
  const metrics = chrome ?? tabletChrome;
  const {cell, brushCell, railHeight, railShellHeight, highlightHeight, railInset, railPadding, toolPadding, toolGap, railGap,
    brushHeight, brushPadding, brushGap, colorWidth, zoomWidth, minimumZoomWidth, pageLabelWidth} = metrics;
  const editor = editorChrome && landscape;
  const desktop = editor && cell === 32;
  const headerCell = desktop ? 34 : cell;
  const headerHeight = isWindows && landscape ? 46 : desktop ? 42 : railHeight;
  const toolHeight = desktop ? 40 : railHeight;
  const editorShadow = colors === editorColors.dark
    ? '0px 2px 5px #0508161f, 0px 8px 24px #05081626'
    : '0px 2px 5px #19244b0a, 0px 8px 24px #343e800f';
  const panelShadow = editor ? editorShadow : `0px 3px 12px ${colors.shade}`;
  const footerOffset = (railHeight - railShellHeight) / 2;
  const highlightInset = (cell - highlightHeight) / 2;
  const railContentPadding = railPadding + (landscape ? railInset : 0);
  const footerShadowAlpha = Math.round(parseInt(colors.shade.slice(-2),16) * .6).toString(16).padStart(2,'0');
  const footerShadow = colors.shade.slice(0,-2) + footerShadowAlpha;
  return StyleSheet.create({
    root: {flex: 1, backgroundColor: colors.workspace},
    commentHint: {position:'absolute',top:68,alignSelf:'center',paddingHorizontal:14,paddingVertical:8,borderRadius:12,
      borderWidth:1,borderColor:colors.edge},
    commentMarker: {position:'absolute',width:108,height:34,flexDirection:'row',gap:6,alignItems:'center',
      justifyContent:'center',borderRadius:17,borderWidth:1,borderColor:colors.selection},
    workspace: {flex: 1, minHeight: 0},
    canvas: {flex: 1},
    panel: {
      flexShrink: 0, marginHorizontal: 16, borderWidth: 1, borderColor: colors.edge,
      borderRadius: 12, backgroundColor: colors.surface, overflow: 'hidden',
      boxShadow: landscape ? panelShadow : `0px 5px 24px ${colors.shade}`,
    },
    glassSurface: {borderColor:'transparent',backgroundColor:'transparent',boxShadow:'none',overflow:'visible'},
    widthContent: {paddingVertical:7,paddingHorizontal:8,gap:6},
    widthRow: {flexDirection:'row',alignItems:'center',justifyContent:'center',gap:2},
    widthChoice: {width:44, height:desktop?40:44,alignItems:'center',justifyContent:'center',borderRadius:6},
    toolMenuContent: {paddingVertical:2,paddingHorizontal:3},
    dockFrame: {position: 'absolute', left: 8, right: 8, alignItems: 'center'},
    chromeFrame: {zIndex: 6},
    chromeDock: {height: landscape ? railHeight : navigationHeight, marginHorizontal: 0,
      borderRadius: landscape ? 999 : 12},
    drawingDock: {height: landscape ? toolHeight : dockHeight, marginHorizontal: 0,
      borderRadius: landscape ? 999 : 12},
    tabletChromeBar: {paddingHorizontal:railInset, flexShrink:0},
    tabletChromeShell: {position:'absolute', left:0, right:0, height:railShellHeight,
      top:footerOffset, marginHorizontal:0, borderRadius:999},
    tabletDrawingDockShell: {height:editor ? toolHeight : cell, top:editor ? 0 : (railHeight - cell) / 2},
    tabletFooterShell: {top:2 * footerOffset, borderColor:editor ? colors.edge : colors.edge + '99',
      boxShadow:editor ? editorShadow : `0px 1px 5px ${footerShadow}`},
    chromeLeft: {position: 'absolute', left: 8, zIndex: 6},
    chromeRight: {position: 'absolute', right: 8, zIndex: 6, flexDirection: 'row', gap: 6},
    headerGroup: {height:headerHeight, flexDirection:'row',alignItems:'center', paddingHorizontal:editor ? 4 : railContentPadding, gap:desktop ? 2 : 0},
    identity: {height:headerHeight, flexDirection:'row',alignItems:'center', paddingHorizontal:editor ? 4 : railContentPadding, gap:desktop ? 2 : 0},
    headerShell: {height:editor ? headerHeight : railShellHeight},
    headerButton: {height:headerCell,minWidth:headerCell},
    parameterButton: {minWidth:desktop ? 36 : headerCell},
    homeButton: {minWidth:desktop ? 40 : headerCell},
    railText: {fontSize:editor ? 12 : 13, fontWeight:editor ? '600' : '400'},
    titleText: {fontSize:isWindows ? 14 : 13,...(isWindows ? {fontFamily:'Microsoft YaHei UI',flexShrink:1} : {})},
    documentTools: {flexDirection:'row', alignItems:'center', gap:editor ? 16 : landscape ? 12 : 8},
    iconLabelButton: {width:'auto', paddingHorizontal:ui(7)},
    debugTag: {color:colors.muted,fontSize:ui(9),paddingHorizontal:4,paddingVertical:1,
      borderWidth:1,borderColor:colors.edge,borderRadius:4},
    chromeDivider: {width: 1, height: ui(editor ? 17 : landscape ? 20 : 24), backgroundColor: colors.rule},
    selectionDivider: {height: ui(16), marginHorizontal: editor ? 0 : 1},
    iconButton: {width:cell, height:cell,
      paddingHorizontal: 0, paddingVertical: 0,
      flexDirection: 'row', alignItems: 'center', gap: ui(3), borderColor: 'transparent', backgroundColor: 'transparent'},
    chromeButton: {minWidth:cell, height:cell, borderRadius:999, flexShrink:0,
      flexDirection:'row', alignItems:'center', gap:4, borderColor:'transparent', backgroundColor:'transparent'},
    toolButton: {width: landscape ? 46 : ui(44), height: landscape ? 46 : ui(44),
      borderRadius: landscape ? 999 : ui(9)},
    tabletChromeButton: {minWidth:cell, borderWidth:0},
    glassButton: {borderWidth: 0},
    headerHighlight: {top:(headerCell - (desktop ? headerCell : highlightHeight))/2,
      left:desktop ? 0 : highlightInset, right:desktop ? 0 : highlightInset, height:desktop ? headerCell : highlightHeight},
    glassFeedbackOutline: {borderWidth:1, borderRadius:999},
    glassPressedOutline: {borderColor:colors.tintEdge},
    glassTint: {backgroundColor:colors === DEMO_LANDSCAPE_THEME.dark ? '#514970A6' : '#9BB9F580',
      borderColor:'transparent'},
    tabletChromeHighlight: {position:'absolute', height:highlightHeight, top:highlightInset,
      left:highlightInset, right:highlightInset, borderRadius:highlightHeight / 2, borderWidth:1, borderColor:'transparent'},
    tabletChromeLabelHighlight: {left: 2, right: 2},
    tabletBrushHighlight: {height:brushCell - 4, top:2, left:3, right:3, borderRadius:999},
    trayButton: {height:brushCell},
    traySwatch: {width:16,height:16,borderRadius:5},
    penColors: {width:'100%',maxWidth:desktop && landscape ? 228 : 264,flexDirection:'row',alignItems:'center'},
    penColor: {flex:1,height:desktop && landscape ? 38 : 44,alignItems:'center',justifyContent:'center'},
    penRing: {width:34,height:34,borderWidth:2,borderRadius:17,alignItems:'center',justifyContent:'center'},
    penDot: {width:26,height:26,borderRadius:13},
    customDot: {position:'absolute',width:16,height:16,borderRadius:8,borderWidth:1,borderColor:'white'},
    tabletFooterButton: {paddingTop:2 * footerOffset, paddingBottom:0},
    tabletZoomButton: {width:zoomWidth, minWidth:minimumZoomWidth, flexShrink:1, paddingHorizontal:4},
    tabletFooterHighlight: {top:highlightInset + footerOffset},
    tabletFooterContent: {marginTop:2 * footerOffset},
    toolMenuButton: {width:landscape ? zoomWidth : ui(49), paddingHorizontal:landscape ? 0 : undefined},
    inkMenuButton: {width:colorWidth,minWidth:colorWidth},
    objectButton: {width: landscape ? cell : ui(42), height: landscape ? cell : ui(42),
      paddingHorizontal:0},
    brushButton: {width: landscape ? brushCell : 34, height: landscape ? brushCell : 60, paddingHorizontal: 0,
      paddingVertical: 0, alignItems: 'center', borderRadius: landscape ? 999 : ui(9),
      backgroundColor: 'transparent', borderColor: 'transparent'},
    brushActive: {borderColor:'transparent'},
    brushIndicator: {bottom:ui(3),width:ui(14)},
    tabletBrushIndicator: {bottom:editor ? 7 : cell >= 40 ? 7 : 4},
    zoomLevel: {fontSize:13, color:colors.ink, textAlign:'center', width:landscape ? pageLabelWidth : undefined,
      minWidth:landscape ? undefined : pageLabelWidth, flexShrink:1,
      fontVariant: ['tabular-nums']},
    dockContent: {alignItems: 'center', gap: 4, paddingHorizontal: 5},
    toolDockContent: {alignItems:'center', gap:landscape ? toolGap : 2, paddingHorizontal:toolPadding},
    navigationRow: {flexDirection:'row',alignItems:'center',paddingHorizontal:railContentPadding,gap:railGap},
    brushDock: {height: landscape ? brushHeight : brushDockHeight, marginHorizontal: 0,
      borderRadius:landscape ? 999 : 12,
      flexDirection: 'row', alignItems: 'center', paddingHorizontal:landscape ? brushPadding : 6, gap:landscape ? brushGap : 6},
    brushDockContent: {flexDirection:'row', alignItems: 'center', gap: landscape ? 0 : 2},
    brushChoices: {flexGrow: 0, flexShrink: 1},
    brushGlyph: {marginBottom: ui(4), alignItems:'center'},
    brushTip: {width: 0, height: 0, borderLeftWidth: ui(3.5), borderRightWidth: ui(3.5), borderBottomWidth: ui(8),
      borderLeftColor:'transparent', borderRightColor:'transparent'},
    brushBarrel: {height: ui(29), borderRadius:ui(4), borderWidth:1, borderColor: colors.edge, backgroundColor: colors.control, overflow: 'hidden'},
    brushStripe: {width:ui(3), height:'100%'},
    inkBadge: {position:'absolute', top:3, right:3, width:7, height:7, borderWidth:1, borderRadius:4, opacity:0.8},
    paintIndicator: {position: 'absolute', width: ui(15), height: ui(2), bottom: ui(5), alignSelf: 'center', borderRadius: 2},
    noPaintIndicator: {borderWidth:1, borderStyle:'dashed', borderColor:colors.disabled},
    panelFrame: {zIndex: 8},
    leftPanel: {alignItems: 'flex-start'},
    rightPanel: {alignItems: 'flex-end'},
    pageNavigation: {position:'absolute',zIndex:6,flexDirection:'row',alignItems:'center',paddingHorizontal:railContentPadding,gap:railGap},
    mapPanel: {position:'absolute',zIndex:6,marginHorizontal:0,padding:editor ? 7 : 4},
    mapDockPanel: {borderRadius:7},
    boardMenu: {minWidth:ui(178),gap:ui(3)},
    commandList: {gap:2,padding:3},
    menuAction: {flexDirection:'row',alignItems:'center',justifyContent:'flex-start',gap:9,borderRadius:6,
      borderColor:'transparent',backgroundColor:'transparent',minHeight:landscape ? Math.max(cell,34) : 44},
    dockPanel: {marginHorizontal: 0, borderRadius:landscape ? 9 : 12},
    dockPanelContent: {padding: landscape ? 5 : 10, gap: landscape ? 2 : 8},
    overflowRow: {flexDirection:'row',gap:2,borderTopWidth:1,borderTopColor:colors.rule,paddingTop:3,marginTop:2},
    actionFrame: {zIndex: 4},
    actionDock: {height: footerHeight, maxWidth: '100%', marginHorizontal: 0},
    minimap: {borderRadius: 5, overflow: 'hidden', backgroundColor: colors.control, justifyContent: 'center', alignItems: 'center'},
    minimapViewport: {position: 'absolute', borderWidth: 1, borderColor: colors.active, backgroundColor: colors.tint},
    group: {flexDirection: 'row', alignItems: 'center', flexShrink: 0, gap: ui(6)},
    wrappingGroup: {flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center', gap: ui(6)},
    optionRow: {flexDirection:'row',flexWrap:landscape ? 'wrap' : 'nowrap',alignItems:'center',gap:1},
    paletteGrid: {width:5 * cell + 4, maxWidth:'100%', flexDirection:'row', flexWrap:'wrap', alignItems:'center', gap:1},
    shapeOverlay: {zIndex:4},
    shapeOverlayExpanded: {zIndex:7},
    shapeToolbar: {
      position: 'absolute', flexDirection: 'row', flexWrap: 'wrap', alignItems: 'center',
      gap: landscape ? 0 : 3, padding: 3,
      borderWidth: 1, borderColor: colors.edge, borderRadius: landscape ? 999 : 12, backgroundColor: colors.surface,
      boxShadow: panelShadow,
    },
    compactContextDock: {height:footerHeight, left:8, padding:0},
    shapeQuick: {position:'absolute', flexGrow:0, borderWidth:1, borderColor:colors.edge, borderRadius:landscape ? 9 : 10,
      backgroundColor:colors.surface, boxShadow:panelShadow},
    quickContent: {padding:landscape ? 8 : 10, gap:8},
    quickPalette: {gap:ui(6)},
    parameterFrame: {position:'absolute', zIndex:5, right:8, alignItems:'flex-end'},
    parameterPanel: {flexShrink:1, maxHeight:'100%', marginHorizontal:0, borderRadius:12},
    debugLine: {flexDirection:'row',gap:7,alignItems:'center',minWidth:0},
    debugDot: {height:6,width:6,borderRadius:3,backgroundColor:'#22bf69'},
    debugClose: {height:32,width:32,alignItems:'center',justifyContent:'center',borderRadius:6},
    debugTabs: {paddingHorizontal:11,borderBottomWidth:1,borderBottomColor:colors.rule},
    debugTabRow: {flexDirection:'row',gap:2},
    debugTabButton: {flex:1,minHeight:35,alignItems:'center',justifyContent:'center',borderBottomWidth:2,borderColor:'transparent'},
    debugSegment: {backgroundColor:colors.control, borderRadius:7,padding:3,flexDirection:'row',gap:2},
    debugSegmentChoice: {flex:1,minHeight:26,paddingVertical:3,paddingHorizontal:2,borderRadius:5,alignItems:'center',justifyContent:'center'},
    debugStat: {backgroundColor:colors.control,flexDirection:'row',alignItems:'center',justifyContent:'space-between',
      minHeight:30,gap:6,borderRadius:6,paddingHorizontal:9,paddingVertical:5},
    debugMenu: {borderWidth:1,borderColor:colors.edge,borderRadius:8,padding:3,backgroundColor:colors.surface},
    debugMetrics: {fontWeight:'600',color:colors.ink,fontSize:19},
    parameterHeader: {flexDirection:'row',alignItems:'center',justifyContent:'space-between',gap:6,
      paddingTop:13,paddingHorizontal:15,paddingBottom:8},
    parameterTitle: {flexShrink:1,gap:4},
    parameterContent: {paddingHorizontal:15,paddingBottom:14,gap:0},
    inkPreviewFields: {gap:10,paddingTop:12},
    parameterSection: {gap:8,paddingVertical:12,borderBottomWidth:1,borderBottomColor:colors.rule},
    parameterHeading: {fontSize:13,color:colors.ink,fontWeight:'600'},
    parameterRow: {minHeight:ui(32), flexDirection:'row', justifyContent:'space-between', flexWrap:'wrap', alignItems:'center', gap:ui(5)},
    parameterValue: {maxWidth:'100%'},
    button: {
      minHeight:landscape ? 32 : 44, minWidth:landscape ? undefined : 44, alignItems:landscape ? undefined : 'center',
      paddingHorizontal:ui(10), paddingVertical:ui(5), justifyContent:'center',
      borderWidth: 1, borderRadius: 8, borderColor: colors.edge, backgroundColor: colors.control,
    },
    buttonHover: {backgroundColor: colors.control, borderColor: colors.tintEdge},
    buttonActive: {backgroundColor: editor || !landscape ? colors.tint : colors.control,
      borderColor: editor ? 'transparent' : landscape ? colors.selection : colors.tintEdge},
    buttonExpanded: {backgroundColor:editor ? colors.tint : colors.control},
    optionButton: {minHeight:cell, borderRadius:6, borderColor:'transparent', backgroundColor:'transparent'},
    optionIconButton: {width:cell, height:cell, paddingHorizontal:0, paddingVertical:0,
      justifyContent:'center', alignItems:'center'},
    optionActive: {backgroundColor:editor ? colors.tint : colors.control,borderColor:colors.selection},
    buttonPrimary: {backgroundColor: colors.active, borderColor: colors.active},
    buttonFocus: {borderColor: colors.selection},
    truncateButton: {flexShrink: 1, minWidth: isWindows ? 68 : 0, ...(isWindows ? {paddingHorizontal:6} : {})},
    disabled: {opacity: .65},
    disabledText: {color: landscape && isWindows ? colors.disabled : undefined},
    text: {fontSize: ui(13), color: colors.ink},
    activeText: {color: colors.tintInk},
    primaryText: {color: colors.inverse},
    hint: {fontSize: ui(13), color: colors.muted},
    contextTitle: {fontSize: ui(13), color: colors.muted, fontWeight: '500', flexShrink: 0},
    input: {
      width:ui(74), height:landscape ? 30 : 44, paddingHorizontal: ui(5), paddingVertical: 0,
      borderWidth: 1, borderRadius: 6, borderColor: colors.edge, backgroundColor: colors.surface,
      color: colors.ink, fontSize: ui(13),
    },
    colorInput: {width: ui(76)},
    swatch: {width: ui(22), height: ui(24), borderRadius: 5, borderWidth: 1, borderColor: colors.edge},
    quickColorButton: {paddingHorizontal:ui(4),paddingVertical:ui(4), flexDirection:'row',alignItems:'center',gap:3},
    quickSwatch: {width:ui(20),height:ui(20),borderRadius:landscape ? ui(10) : 4,borderWidth:1,borderColor:'#25364a40',
      justifyContent:'center',alignItems:'center',overflow:'hidden'},
    customSwatch: {width:ui(20),height:ui(20),borderRadius:ui(10),overflow:'hidden',flexDirection:'row'},
    fillChip: {borderWidth:1,borderRadius:4,borderColor:colors.disabled,overflow:'hidden',
      justifyContent:'center',alignItems:'center'},
    hatch: {position:'absolute',justifyContent:'space-around'},
    hatchLine: {height:1},
    noPaintMark: {width:ui(25),height:1,backgroundColor:colors.muted,transform:[{rotate:'-45deg'}]},
    rangeHitArea: {height: landscape ? 28 : 44, justifyContent: 'center'},
    rangeTrack: {height: 4, borderRadius: 2, backgroundColor: colors.rule},
    rangeFill: {height: 4, borderRadius: 2, backgroundColor: colors.selection},
    rangeThumb: {position: 'absolute', top: 2 - ui(6), width: ui(12), height: ui(12), borderRadius: ui(6), backgroundColor: colors.selection},
    statusPosition: {position: 'absolute', zIndex: 3, left: 0, maxWidth: '100%'},
    status: {
      height: ui(28), alignSelf: 'flex-start', flexShrink: 0, marginHorizontal: 16,
      marginTop: 8, marginBottom: 8, paddingHorizontal: 12, justifyContent: 'center',
      borderRadius: 8, backgroundColor: colors.surface,
    },
    compactStatus: {height: ui(24), marginHorizontal: 8, marginVertical: 4, paddingHorizontal: 8},
    inlineStatus: {flexShrink:1,minWidth:0,alignSelf:'center',marginHorizontal:0,marginVertical:0,paddingHorizontal:4,
      backgroundColor:'transparent'},
    statusText: {fontSize: ui(12), color: colors.muted},
    errorStatus: {backgroundColor: colors.dangerBg},
    errorText: {color: colors.danger},
    dialogBackdrop: {flex: 1, padding: 8, justifyContent: 'center', alignItems: 'center', backgroundColor: colors.shade},
    dialog: {width: '100%', maxWidth: ui(390), padding: ui(20), gap: ui(12)},
    propertyDialog: {maxWidth: ui(520), maxHeight: '90%'},
    windowsDialog: {marginHorizontal: 0, height: '100%', maxHeight: '100%'},
    dialogScroll: {flexGrow: 0},
    dialogContent: {gap: ui(12)},
    dialogTitle: {fontSize: ui(17), fontWeight: '600', color: colors.ink},
    dialogActions: {flexDirection: 'row', justifyContent: 'flex-end', gap: 8},
    nameInput: {
      minHeight: ui(36), borderWidth: 1, borderColor: colors.edge, borderRadius: 6,
      color: colors.ink, backgroundColor: colors.control, fontSize: ui(14), paddingHorizontal: ui(9),
    },
    backgroundPreview: {height: 76, overflow: 'hidden', borderRadius: 6, borderWidth: 1, borderColor: colors.edge},
    paperField: {flexDirection:'row',alignItems:'center',gap:8},
    paperColors: {flexDirection:'row',alignItems:'center',justifyContent:'space-between'},
    paperColor: {alignItems:'center',justifyContent:'center',width:44,height:44,flexShrink:1},
    paperRing: {width:34,height:34,borderRadius:17,borderWidth:2,alignItems:'center',justifyContent:'center'},
    paperDot: {width:26,height:26,borderRadius:13,borderWidth:1,borderColor:'#81899855'},
    paperSwatch: {position: 'absolute', top: -46, left: -46, width: 120, height: 120, borderRadius: 60, opacity: .18},
    textEditor: {
      height: 92, borderWidth: 1, borderColor: colors.edge, borderRadius: 6, padding: 10,
      fontSize: 16, color: colors.ink, textAlignVertical: 'top',
    },
    patternRow: {height: 12, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-around'},
    patternDot: {width: 2, height: 2, borderRadius: 1},
    patternLine: {height: 12, borderLeftWidth: 1},
  });
}

const demoStyles = {
  light: createDemoStyles(DEMO_CHROME_THEME.light),
  dark: createDemoStyles(DEMO_CHROME_THEME.dark),
};
function createConsoleStyles(colors: DemoChromeColors) {
  const s = createDemoStyles(colors,tabletChrome);
  return {
    ...s,
    text:{...s.text,fontSize:12}, hint:{...s.hint,fontSize:12,lineHeight:18},
    dialogTitle:{...s.dialogTitle,fontSize:16},
    input:{...s.input,fontSize:12,height:30,borderWidth:0,backgroundColor:colors.control,paddingHorizontal:8},
    button:{...s.button,alignItems:'center' as const,minHeight:30,paddingVertical:4,borderWidth:0,borderRadius:6},
    buttonActive:{...s.buttonActive,backgroundColor:colors.tint},
    buttonPrimary:{...s.buttonPrimary,backgroundColor:colors.active},
    primaryText:{...s.primaryText,color:colors.inverse},
    rangeTrack:{...s.rangeTrack,height:4,backgroundColor:colors.edge},
    rangeFill:{...s.rangeFill,height:4,backgroundColor:colors.selection},
    rangeThumb:{...s.rangeThumb,backgroundColor:colors.ink},
  };
}
const consoleStyles = {
  light:createConsoleStyles(DEMO_DEBUG_THEME.light), dark:createConsoleStyles(DEMO_DEBUG_THEME.dark),
};
const landscapeStyles = new Map<number, typeof demoStyles>(landscapeChromeCells.map(cell => {
  const chrome = landscapeChromeMetrics(cell,editorChrome);
  return [cell, {light:createDemoStyles(landscapeTheme.light, chrome),
    dark:createDemoStyles(landscapeTheme.dark, chrome)}] as const;
}));

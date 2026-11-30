import type {AppearanceAPI, Controller} from './axiom.mjs';

export interface DemoBrush {
  readonly id: 'round'|'marker'|'chalk'|'crayon'|'watercolor'|'laser';
  readonly label: string;
  readonly profileId: string;
  readonly revision: number;
}
export interface DemoTool {readonly id:string; readonly label:string; readonly runtimeTool:string; readonly toolCode:number;}
export interface DemoBoardAction {readonly id:string; readonly label:string;}
export interface DemoPressureSource {readonly id:1|2; readonly label:string;}
export interface DemoChoice {readonly id:string; readonly label:string;}
export const DEMO_BRUSHES: readonly DemoBrush[];
export const DEMO_DRAWING_TOOLS: readonly DemoTool[];
export const DEMO_BOARD_ACTIONS: readonly DemoBoardAction[];
export const DEMO_PRESSURE_SOURCES: readonly DemoPressureSource[];
export const DEMO_SHAPES: readonly DemoChoice[];
export const DEMO_SELECTION_MODES: readonly DemoChoice[];
export const DEMO_ERASER_MODES: readonly DemoChoice[];
export const DEMO_PAPER_BACKGROUNDS: Readonly<Record<'parchment' | 'notebook', Readonly<{
  color: string; patternColor: string; opacity: number;
}>>>;
export function resolveDemoSelectionToolbar(selection: {count: number; kind: number}): 'shape' | 'text' | 'ink' | 'sticky' | 'image' | 'table' | null;
export function describeDemoImage(bytes: Uint8Array): {filename: string; mimeType: 'image/png' | 'image/jpeg' | 'image/webp'} | null;
export function positionDemoShapeToolbar(
  bounds: readonly [number, number, number, number],
  transform: readonly [number, number, number, number, number, number],
  viewport: readonly [number, number, number, number],
  size: readonly [number, number],
): {x: number; y: number; placement: 'above' | 'below'; selection: [number, number, number, number]} | null;
export function resolveDemoBrushChoices(available?: readonly {profileId:string;revision:number}[]): DemoBrush[];
export function createDemoCreationAppearance(appearance: Pick<AppearanceAPI | Controller['appearance'], 'readDefaults' | 'setDefaults'>): {
  select(shape?: Parameters<Controller['selectShape']>[0]): Promise<void>;
  patch: AppearanceAPI['setDefaults'];
};

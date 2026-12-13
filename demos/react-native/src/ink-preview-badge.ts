import type {DemoBrush, NativeInkPreviewEvent} from '@mostorm/axiom-react-native';

// This is a readiness hint for the selected preset. Contact admission remains native.
export function inkPreviewBadge(event: NativeInkPreviewEvent | undefined, id: DemoBrush['id'], alpha: number) {
  if (!event) return;
  const settings = event.settings;
  if (!settings?.enabled || id === 'laser' || (id !== 'round' && settings.brushMode !== 'allInk')) return;
  if ((settings.opacity === 'brush' ? alpha : settings.opacity) <= 0) return;
  if (event.status === 'ready') return 'ready';
  if (event.status === 'unavailable') return 'fallback';
}

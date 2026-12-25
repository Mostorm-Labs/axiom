import React, {useCallback, useLayoutEffect, useMemo, useRef, useState, useSyncExternalStore} from 'react';
import {processColor, StyleSheet, View, type ColorValue, type ViewProps} from 'react-native';
import {hasNativeChrome} from './selection-popup';

function rgb(value: ColorValue | undefined, fallback: number) {
  const argb = processColor(value);
  if (typeof argb !== 'number') return fallback;
  const alpha = (argb >>> 24) / 255;
  const blend = (shift:number) => Math.round(((argb >>> shift) & 255) * alpha + ((fallback >>> shift) & 255) * (1-alpha));
  return (blend(16) << 16) | (blend(8) << 8) | blend(0);
}

type Appearance = {radius: number; fill: number; border: number; outline?: number};
type PenBounds = [x: number, y: number, width: number, height: number];
type PenRail = {view: View; render(bounds: PenBounds): string | undefined; bounds?: PenBounds};

function createPenOverlayStore() {
  let value: string | undefined;
  const listeners = new Set<() => void>();
  return {
    read: () => value,
    subscribe(listener: () => void) {
      listeners.add(listener);
      return () => {listeners.delete(listener);};
    },
    publish(next: string | undefined) {
      if (next === value) return;
      value = next;
      listeners.forEach(listener => listener());
    },
  };
}

type ChromeLayout = {
  readonly maxRadius: number;
  add(view: View, appearance: Appearance): () => void;
  addPenRail(view: View, render: PenRail['render']): () => void;
  readonly penOverlay: ReturnType<typeof createPenOverlayStore>;
  refreshPens(): void;
  refresh(): void;
};

export const WindowsChromeLayout = React.createContext<ChromeLayout | null>(null);
const emptyPenOverlay = createPenOverlayStore();

export function useWindowsPenOverlay() {
  const store = React.useContext(WindowsChromeLayout)?.penOverlay ?? emptyPenOverlay;
  return useSyncExternalStore(store.subscribe, store.read);
}

export function useWindowsChromeLayout(enabled: boolean, displayScale: number) {
  const root = useRef<View>(null);
  const views = useRef(new Map<View, Appearance>());
  const frame = useRef<number | undefined>(undefined);
  const penFrame = useRef<number | undefined>(undefined);
  const penRail = useRef<PenRail | undefined>(undefined);
  const penOverlay = useMemo(createPenOverlayStore, []);
  const revision = useRef(0);
  const [regions, setRegions] = useState<readonly number[]>([]);
  const [promptOutline, setPromptOutline] = useState<readonly number[] | undefined>(undefined);

  const refreshPens = useCallback(() => {
    if (!enabled || penFrame.current !== undefined) return;
    penFrame.current = requestAnimationFrame(() => {
      penFrame.current = undefined;
      const rail = penRail.current;
      penOverlay.publish(rail?.bounds ? rail.render(rail.bounds) : undefined);
    });
  }, [enabled, penOverlay]);

  const refresh = useCallback(() => {
    if (!enabled) return;
    ++revision.current;
    if (frame.current !== undefined) return;
    frame.current = requestAnimationFrame(() => {
      frame.current = undefined;
      const ancestor = root.current;
      if (!ancestor) return;
      const requestedRevision = revision.current;
      const rail = penRail.current;
      if (rail) rail.view.measureLayout(ancestor, (x, y, width, height) => {
        if (rail !== penRail.current || revision.current !== requestedRevision) return;
        rail.bounds = width > 0 && height > 0 ? [x, y, width, height] : undefined;
        refreshPens();
      }, () => {
        if (rail !== penRail.current || revision.current !== requestedRevision) return;
        rail.bounds = undefined;
        refreshPens();
      });
      const measurements = Array.from(views.current, ([view, {radius, fill, border, outline}]) => new Promise<number[] | undefined>(resolve => {
        view.measureLayout(ancestor, (x, y, width, height) => {
          resolve(width > 0 && height > 0 ? [x, y, width, height, radius, fill, border, outline ?? -1] : undefined);
        }, () => resolve(undefined));
      }));
      void Promise.all(measurements).then(rectangles => {
        if (revision.current !== requestedRevision) return;
        const current = rectangles.flatMap(panel => panel?.slice(0, 7) ?? []);
        setRegions(previous => previous.length === current.length && previous.every((value, i) => value === current[i])
          ? previous : current);
        const prompt = rectangles.find(panel => panel && panel[7] >= 0);
        const outline = prompt && [...prompt.slice(0, 5), prompt[7]];
        setPromptOutline(previous => previous && outline && previous.every((value, i) => value === outline[i]) ? previous : outline);
      });
    });
  }, [enabled, refreshPens]);

  useLayoutEffect(() => () => {
    ++revision.current;
    if (frame.current !== undefined) cancelAnimationFrame(frame.current);
    if (penFrame.current !== undefined) cancelAnimationFrame(penFrame.current);
    frame.current = undefined;
    penFrame.current = undefined;
  }, []);

  const layout = useMemo<ChromeLayout | null>(() => enabled ? {
    // Each rounded HWND cutout adds scan bands to the DWM clip. Bound them
    // in physical pixels and use the same edge for painted and input regions.
    maxRadius: 6 / Math.max(1, displayScale),
    add(view, appearance) {
      views.current.set(view, appearance);
      refresh();
      return () => {
        views.current.delete(view);
        refresh();
      };
    },
    addPenRail(view, render) {
      const rail = {view, render};
      penRail.current = rail;
      refresh();
      return () => {
        if (penRail.current !== rail) return;
        penRail.current = undefined;
        penOverlay.publish(undefined);
      };
    },
    penOverlay,
    refreshPens,
    refresh,
  } : null, [enabled, refresh, refreshPens, penOverlay, displayScale]);

  return {root, layout, regions, promptOutline, refresh};
}

export function ChromePanel({radius: requestedRadius = 12, visible = true, fullRadius = false, outline, onLayout, style, ...props}: ViewProps & {
  radius?: number;
  visible?: boolean;
  fullRadius?: boolean;
  outline?: number;
}) {
  const layout = React.useContext(WindowsChromeLayout);
  const radius = layout && !fullRadius ? Math.min(requestedRadius, layout.maxRadius) : requestedRadius;
  const view = useRef<View>(null);
  const appearance = layout ? StyleSheet.flatten(style) : undefined;
  const fill = rgb(appearance?.backgroundColor, 0xffffff);
  const border = appearance?.borderWidth ? rgb(appearance.borderColor, fill) : fill;
  useLayoutEffect(() => {
    if (visible && layout && view.current) return layout.add(view.current, {radius, fill, border, outline});
  }, [visible, layout, radius, fill, border, outline]);

  return <View {...props} ref={layout ? view : undefined} collapsable={layout ? false : props.collapsable}
    style={layout ? [style, hasNativeChrome
      ? {borderRadius: 0, borderColor: 'transparent', boxShadow: undefined}
      : {borderRadius: radius}] : style}
    onLayout={layout ? event => { onLayout?.(event); layout.refresh(); } : onLayout} />;
}

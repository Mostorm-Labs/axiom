import React, {useCallback, useLayoutEffect, useMemo, useRef, useState} from 'react';
import {processColor, StyleSheet, View, type ColorValue, type ViewProps} from 'react-native';
import {hasNativePopup} from './selection-popup';

function rgb(value: ColorValue | undefined, fallback: number) {
  const argb = processColor(value);
  return typeof argb === 'number' ? argb & 0xffffff : fallback;
}

type Appearance = {radius: number; fill: number; border: number};

type ChromeLayout = {
  add(view: View, appearance: Appearance): () => void;
  refresh(): void;
};

export const WindowsChromeLayout = React.createContext<ChromeLayout | null>(null);

export function useWindowsChromeLayout(enabled: boolean) {
  const root = useRef<View>(null);
  const views = useRef(new Map<View, Appearance>());
  const frame = useRef<number | undefined>(undefined);
  const revision = useRef(0);
  const [regions, setRegions] = useState<readonly number[]>([]);

  const refresh = useCallback(() => {
    if (!enabled) return;
    ++revision.current;
    if (frame.current !== undefined) return;
    frame.current = requestAnimationFrame(() => {
      frame.current = undefined;
      const ancestor = root.current;
      if (!ancestor) return;
      const requestedRevision = revision.current;
      const measurements = Array.from(views.current, ([view, {radius, fill, border}]) => new Promise<number[]>(resolve => {
        view.measureLayout(ancestor, (x, y, width, height) => {
          resolve(width > 0 && height > 0 ? [x, y, width, height, radius, fill, border] : []);
        }, () => resolve([]));
      }));
      void Promise.all(measurements).then(rectangles => {
        if (revision.current !== requestedRevision) return;
        const current = rectangles.flat();
        setRegions(previous => previous.length === current.length && previous.every((value, i) => value === current[i])
          ? previous : current);
      });
    });
  }, [enabled]);

  useLayoutEffect(() => () => {
    ++revision.current;
    if (frame.current !== undefined) cancelAnimationFrame(frame.current);
    frame.current = undefined;
  }, []);

  const layout = useMemo<ChromeLayout | null>(() => enabled ? {
    add(view, appearance) {
      views.current.set(view, appearance);
      refresh();
      return () => {
        views.current.delete(view);
        refresh();
      };
    },
    refresh,
  } : null, [enabled, refresh]);

  return {root, layout, regions, refresh};
}

export function ChromePanel({radius = 12, visible = true, onLayout, style, ...props}: ViewProps & {
  radius?: number;
  visible?: boolean;
}) {
  const layout = React.useContext(WindowsChromeLayout);
  const view = useRef<View>(null);
  const appearance = layout ? StyleSheet.flatten(style) : undefined;
  const fill = rgb(appearance?.backgroundColor, 0xffffff);
  const border = appearance?.borderWidth ? rgb(appearance.borderColor, fill) : fill;
  useLayoutEffect(() => {
    if (visible && layout && view.current) return layout.add(view.current, {radius, fill, border});
  }, [visible, layout, radius, fill, border]);

  return <View {...props} ref={layout ? view : undefined} collapsable={layout ? false : props.collapsable}
    style={layout && hasNativePopup ? [style, {borderRadius: 0, borderColor: 'transparent', boxShadow: undefined}] : style}
    onLayout={layout ? event => { onLayout?.(event); layout.refresh(); } : onLayout} />;
}

import {useCallback, useEffect, useRef, useState} from 'react';
import type {RuntimeState} from '../../../sdk/api/axiom.mjs';
import {demoLiveTransport} from '../src/demo-platform';
import {committedLandings, proposedLanding} from './draw-landing.mjs';
import type {DrawingCommit, DrawingPreparation, DrawingStatus} from './codex-drawing.mjs';

const mountKeys = ['runtimeEpoch', 'viewId', 'viewEpoch', 'attachmentEpoch'] as const;
type Landing = {index:number; at:{x:number; y:number}};
type Progress = {
  drawId:string; phase:'checking'|'moving'|'committed'|'complete'|'stopped'; applied:number; total:number;
  next:Landing|null; lastCommitted:(Landing & {generation:string})|null; reason:string|null;
};
type Sample = {connectionId:string; documentId:string; mount:RuntimeState['target']; at:number; progress:Progress};

function decode(value: string): Sample | undefined {
  try {
    const sample = JSON.parse(value) as Sample;
    const p = sample?.progress;
    if (!p || typeof p.drawId !== 'string' || !Number.isInteger(p.total) || p.total < 1 ||
        !Number.isInteger(p.applied) || p.applied < 0 || p.applied > p.total ||
        !['checking','moving','committed','complete','stopped'].includes(p.phase) || !Number.isFinite(sample.at)) return;
    for (const point of [p.next, p.lastCommitted]) {
      if (point && (!Number.isInteger(point.index) || point.index < 1 || point.index > p.total ||
          !Number.isFinite(point.at?.x) || !Number.isFinite(point.at?.y))) return;
    }
    if (p.lastCommitted && !/^\d{1,20}$/.test(p.lastCommitted.generation)) return;
    return sample;
  } catch { return; }
}

const native = demoLiveTransport;
const available = native?.getConstants?.().drawProgress === true;

export function useSlowDrawPresentation(connectionId: string | undefined, state: RuntimeState | undefined, cursorEnabled: boolean) {
  const [sample, setSample] = useState<Sample>();
  const [click, setClick] = useState<{drawId:string; index:number}>();
  const session = state?.surface.available ? state : undefined;
  const mount = session && [session.documentId, ...mountKeys.map(key => session.target[key])].join(':');
  useEffect(() => {
    setSample(undefined);
    setClick(undefined);
    if (!native || !available || !connectionId || !mount) return;
    let listening = true;
    let latest = '';
    let timer: ReturnType<typeof setTimeout>;
    const poll = async () => {
      const raw = await native.readDrawProgress().catch(() => '');
      if (!listening) return;
      if (raw !== latest) {
        latest = raw;
        const result = decode(raw);
        setSample(result?.connectionId === connectionId ? result : undefined);
      }
      timer = setTimeout(poll, 32);
    };
    void poll();
    return () => { listening = false; clearTimeout(timer); };
  }, [connectionId, mount]);

  // Consume each update once. A terminal notice yields to the connection
  // hint after a short hold. A stalled writer cannot leave a cursor pinned.
  useEffect(() => {
    if (!sample) return;
    const phase = sample.progress.phase;
    const lifetime = phase === 'complete' ? 2400 : phase === 'stopped' ? 6000 : 15000;
    const remaining = Math.max(0, lifetime - Math.max(0, Date.now() - sample.at));
    const timer = setTimeout(() => setSample(value => value === sample ? undefined : value), remaining);
    return () => clearTimeout(timer);
  }, [sample]);

  const progress = !!connectionId && session && sample?.connectionId === connectionId && sample.documentId === session.documentId &&
    mountKeys.every(key => sample.mount?.[key] === session.target[key]) ? sample.progress : undefined;
  const commit = progress?.lastCommitted;
  const active = progress?.phase === 'moving' || progress?.phase === 'committed';
  const [lastDraw, setLastDraw] = useState<string>();
  useEffect(() => {
    if (progress?.phase !== 'complete') { setLastDraw(undefined); return; }
    setLastDraw(progress.drawId);
    const timer = setTimeout(() => setLastDraw(undefined), 550);
    return () => clearTimeout(timer);
  }, [progress?.drawId, progress?.phase]);
  const celebrating = !!progress && lastDraw === progress.drawId && progress.phase === 'complete';
  const shown = !!commit && !!session && BigInt(session.lastCommit.presentedGeneration) >= BigInt(commit.generation);
  const drawId = progress?.drawId;
  const shownIndex = shown ? commit?.index : undefined;
  useEffect(() => {
    if (!(active || celebrating) || !drawId || !shownIndex) { setClick(undefined); return; }
    const marker = {drawId, index:shownIndex};
    setClick(marker);
    const timer = setTimeout(() => setClick(current => current === marker ? undefined : current), 68);
    return () => clearTimeout(timer);
  }, [active, celebrating, drawId, shownIndex]);

  const pressing = !!click && click.drawId === drawId && click.index === shownIndex;
  const point = cursorEnabled && (active || celebrating) ? (pressing || commit && !shown ? commit?.at : progress?.next?.at ?? commit?.at) : undefined;
  const cursor = session && point ? [session.camera.x + point.x * session.camera.scale,
    session.camera.y + point.y * session.camera.scale, pressing ? 1 : celebrating ? 2 : 0] : undefined;

  let status: string | undefined;
  if (progress?.phase === 'checking') status = 'Preparing the drawing…';
  if (progress && active) status = progress.applied ? `Drawing ${progress.applied} of ${progress.total} shapes…` : 'Preparing the first shape…';
  if (progress?.phase === 'complete') status = `Drawing complete. ${progress.total} shapes.`;
  if (progress?.phase === 'stopped') status = progress.reason === 'LIVE_DRAW_CANCELLED'
    ? `Drawing canceled. ${progress.applied} shapes added.` : `Drawing stopped. ${progress.applied} shapes confirmed.`;
  return {available, cursor, status};
}

type Point = {x:number; y:number};
type LandingPreview = {point:Point; generation?:string; mount:string; fading?:boolean};

export function useCommittedCursor(state:RuntimeState|undefined, enabled:boolean) {
  const [preview,setPreview] = useState<LandingPreview>();
  const [status,setStatus] = useState<DrawingStatus>();
  const activeMount = state?.surface.available ? [state.documentId,...mountKeys.map(key => state.target[key])].join(':') : '';
  const current = useRef({mount:activeMount,enabled});
  current.current = {mount:activeMount,enabled};
  // Only the real target of the next SDK request is previewed. Preparing does
  // not manufacture a receipt, split an atomic batch or advance the counter.
  const onPreparing = useCallback<DrawingPreparation>(async changes => {
    const {enabled,mount} = current.current;
    if (!enabled || !mount) return;
    const point = proposedLanding(changes);
    if (!point) return;
    setPreview({point,mount});
    // Leave enough time for one native animation. No per-object delay.
    await new Promise<void>(ready => setTimeout(ready,135));
  }, []);
  const onCommitted = useCallback<DrawingCommit>((changes, receipt) => {
    const point = committedLandings(changes,receipt)[0];
    setPreview(point && current.current.enabled ? {point,generation:receipt.generation,mount:current.current.mount} : undefined);
  }, []);
  const onDrawingState = useCallback((next:DrawingStatus) => {
    setStatus(next);
    if (next !== 'drawing' && next !== 'done') setPreview(undefined);
  }, []);
  const valid = enabled && !!preview && !!activeMount && preview.mount === activeMount;
  const presented = valid && !!state && !!preview?.generation &&
    BigInt(state.lastCommit.presentedGeneration) >= BigInt(preview.generation);
  useEffect(() => {
    if (!valid || !preview) return;
    if (preview.generation && !presented) return;
    const timer = setTimeout(() => {
      setPreview(value => value !== preview ? value : !presented || preview.fading ? undefined : {...preview,fading:true});
    }, preview.fading ? 400 : presented ? 220 : 1400);
    return () => clearTimeout(timer);
  }, [valid,presented,preview]);
  const camera = state?.camera;
  const cursor = valid && camera && preview
    ? [camera.x + preview.point.x * camera.scale, camera.y + preview.point.y * camera.scale,preview.fading ? 2 : presented ? 1 : 0]
    : undefined;
  return {cursor, onPreparing, onCommitted, onDrawingState, working:status==='starting'||status==='connecting'||status==='waiting'||
    status==='planning'||status==='drawing'||status==='finishing'};
}

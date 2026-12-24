import {useCallback, useEffect, useRef, useState} from 'react';
import type {RuntimeState} from '../../../sdk/api/axiom.mjs';
import {demoLiveTransport} from '../src/demo-platform';
import {committedLandings} from './draw-landing.mjs';
import type {DrawingCommit, DrawingStatus} from './codex-drawing.mjs';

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
      timer = setTimeout(poll, 58);
    };
    void poll();
    return () => { listening = false; clearTimeout(timer); };
  }, [connectionId, mount]);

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
    const timer = setTimeout(() => setClick(current => current === marker ? undefined : current), 120);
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
  return {available, cursor, status, drawId:progress?.drawId, phase:progress?.phase};
}

type Point = {x:number; y:number};
type Batch = {points:Point[]; generation:string; mount:string};

export function useCommittedCursor(state:RuntimeState|undefined, enabled:boolean) {
  const [batch, setBatch] = useState<Batch>();
  const [step, setStep] = useState<{batch:Batch;point:Point;phase:number}>();
  const [status, setStatus] = useState<DrawingStatus>();
  const activeMount = state?.surface.available ? [state.documentId,...mountKeys.map(key => state.target[key])].join(':') : '';
  const currentMount = useRef(activeMount);
  currentMount.current = activeMount;
  const onCommitted = useCallback<DrawingCommit>((changes, receipt) => {
    const points = committedLandings(changes,receipt);
    if (points.length) setBatch({points,generation:receipt.generation,mount:currentMount.current});
  }, []);
  const onDrawingState = useCallback((next:DrawingStatus) => {
    setStatus(next);
    if (next !== 'drawing' && next !== 'done') setBatch(undefined);
  }, []);
  const presented = !!batch && enabled && !!state && !!activeMount && batch.mount === activeMount &&
    BigInt(state.lastCommit.presentedGeneration) >= BigInt(batch.generation);
  useEffect(() => {
    if (!presented || !batch) {setStep(undefined);return;}
    const {points} = batch;
    // Bound the visual tail of a large atomic commit. Each landing is a real
    // applied object and no extra edits or delays are inserted into that call.
    const count = Math.min(points.length, 7);
    let index = 0;
    let timer:ReturnType<typeof setTimeout>;
    const visit = () => {
      const point = points[Math.round(index * (points.length - 1) / Math.max(1,count - 1))];
      setStep({batch,point,phase:0});
      timer = setTimeout(() => {
        setStep({batch,point,phase:1});
        ++index;
        if (index < count) timer = setTimeout(visit,125);
        else timer = setTimeout(() => {
          setStep({batch,point,phase:2});
          timer = setTimeout(() => setStep(undefined), 450);
        }, 300);
      }, 155);
    };
    visit();
    return () => clearTimeout(timer);
  }, [presented,batch]);
  const camera = state?.camera;
  const cursor = presented && camera && step && step.batch === batch
    ? [camera.x + step.point.x * camera.scale, camera.y + step.point.y * camera.scale,step.phase] : undefined;
  return {cursor, onCommitted, onDrawingState, working:status==='starting'||status==='connecting'||status==='waiting'||
    status==='planning'||status==='drawing'||status==='finishing'};
}

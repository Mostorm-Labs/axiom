function sameSample(a, b) {
  return a && a.timeStamp === b.timeStamp && a.clientX === b.clientX &&
    a.clientY === b.clientY && a.pressure === b.pressure &&
    a.width === b.width && a.height === b.height && a.shiftKey === b.shiftKey;
}

// DOM collection only: the caller forwards these facts to its Runtime owner.
// logicalSize is in Runtime view coordinates; it is not a camera transform.
export function installPointerInput({canvas, logicalSize, submit, lifecycle = globalThis.window}) {
  const active = new Map();
  const sourceFor = type => type === 'touch' ? 3 : type === 'pen' ? 2 : type === 'mouse' ? 1 : 0;
  function forward(event, phase) {
    const source = sourceFor(event.pointerType), key = `${source}:${event.pointerId}`;
    if (!source) return;
    const previous = active.get(key);
    if ((phase === 0 && previous) || (phase !== 0 && !previous)) return;
    if (previous && Math.round(event.timeStamp * 1000000) < previous.born) return;
    const rect = canvas.getBoundingClientRect(), [width, height] = logicalSize();
    if (!(rect.width > 0 && rect.height > 0 && width > 0 && height > 0)) return;
    const history = phase === 1 && event.getCoalescedEvents ? event.getCoalescedEvents() : [];
    const samples = [...history];
    if (!sameSample(samples.at(-1), event)) samples.push(event);
    let timestamp = previous?.timestamp ?? 0;
    let domTimestamp = previous?.domTimestamp ?? 0, lastSample = previous?.sample;
    for (let i = 0; i < samples.length; ++i) {
      const s = samples[i], rawTime = Math.max(1, Math.round(s.timeStamp * 1000000));
      // Different coalesced positions can share a DOM timestamp. Preserve
      // their order while forwarding strictly increasing Runtime timestamps.
      if (phase === 1 && (rawTime < domTimestamp ||
          (rawTime === domTimestamp && sameSample(lastSample, s)))) continue;
      if (phase === 0 && rawTime <= timestamp) return;
      const time = Math.max(rawTime, timestamp + 1);
      const fact = {source, pointer: event.pointerId, phase,
        x: (s.clientX - rect.left) * width / rect.width,
        y: (s.clientY - rect.top) * height / rect.height, timestampNs: time,
        pressure: Number.isFinite(s.pressure) ? s.pressure : 0,
        pressureAvailable: source === 2 && Number.isFinite(s.pressure),
        geometryAvailable: source !== 1 && s.width > 1 && s.height > 1,
        width: s.width || 0, height: s.height || 0,
        historical: i < history.length, shift: !!s.shiftKey};
      if (!submit(fact)) {
        active.delete(key);
        if (previous && phase !== 3)
          submit({...previous.fact, phase: 3, timestampNs: Math.max(timestamp, time) + 1, historical: false});
        if (canvas.hasPointerCapture?.(event.pointerId)) canvas.releasePointerCapture(event.pointerId);
        return;
      }
      timestamp = time;
      domTimestamp = rawTime;
      lastSample = s;
      active.set(key, {timestamp, domTimestamp, sample: s, fact,
        born: previous?.born ?? Math.round(event.timeStamp * 1000000)});
    }
    if (phase === 2 || phase === 3) {
      active.delete(key);
      if (canvas.hasPointerCapture?.(event.pointerId)) canvas.releasePointerCapture(event.pointerId);
    }
    event.preventDefault();
  }
  const listeners = [
    ['pointerdown', e => { if (sourceFor(e.pointerType)) { canvas.setPointerCapture(e.pointerId); forward(e, 0); } }],
    ['pointermove', e => forward(e, 1)], ['pointerup', e => forward(e, 2)],
    ['pointercancel', e => forward(e, 3)],
    ['lostpointercapture', e => { if (!canvas.hasPointerCapture?.(e.pointerId)) forward(e, 3); }],
  ];
  function cancelAll() {
    const pending = [...active.values()];
    active.clear();
    for (const {fact} of pending) {
      submit({...fact, phase: 3, timestampNs: fact.timestampNs + 1, historical: false});
      if (canvas.hasPointerCapture?.(fact.pointer)) canvas.releasePointerCapture(fact.pointer);
    }
  }
  for (const [name, listener] of listeners) canvas.addEventListener(name, listener);
  const cancelOnEscape=event=>{
    if(event.key==='Escape' && !event.isComposing && active.size){cancelAll();event.preventDefault?.();}
  };
  lifecycle?.addEventListener('keydown',cancelOnEscape);
  lifecycle?.addEventListener('blur', cancelAll);
  const dispose = () => {
    cancelAll();
    for (const [name, listener] of listeners) canvas.removeEventListener(name, listener);
    lifecycle?.removeEventListener('keydown',cancelOnEscape);
    lifecycle?.removeEventListener('blur', cancelAll);
  };
  dispose.cancelAll = cancelAll;
  return dispose;
}

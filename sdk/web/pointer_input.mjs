function sameSample(a, b) {
  return a && a.timeStamp === b.timeStamp && a.clientX === b.clientX &&
    a.clientY === b.clientY && a.pressure === b.pressure &&
    a.width === b.width && a.height === b.height && a.shiftKey === b.shiftKey;
}

const CAPTURE_LOSS_GRACE_MS = 50;
const NS_PER_MS = 1_000_000;
const keyFor = event => `${event.pointerType}:${event.pointerId}`;
const timeNs = event => Math.max(1, Math.round(event.timeStamp * NS_PER_MS));
const sourceFor = type => type === 'touch' ? 3 : type === 'pen' ? 2 : type === 'mouse' ? 1 : 0;

// DOM collection only: the caller forwards these facts to its Runtime owner.
// logicalSize is in Runtime view coordinates; it is not a camera transform.
export function installPointerInput({canvas, logicalSize, submit,
  lifecycle = canvas.ownerDocument?.defaultView ?? globalThis.window}) {
  const active = new Map();
  const page = canvas.ownerDocument ?? lifecycle?.document;

  function currentContact(event) {
    const contact = active.get(keyFor(event));
    if (contact && timeNs(event) >= contact.domTimestamp) return contact;
  }

  function releaseCapture(pointer) {
    if (canvas.hasPointerCapture?.(pointer)) canvas.releasePointerCapture(pointer);
  }

  function retire(contact) {
    // A queued timeout owns this contact, even if the native ID is reused.
    if (active.get(contact.key) !== contact) return false;
    active.delete(contact.key);
    if (contact.captureLoss) clearTimeout(contact.captureLoss.timer);
    return true;
  }

  function cancel(contact, timestamp = 0) {
    if (!retire(contact)) return;
    const {fact} = contact;
    // Cancellation only needs the last accepted sample, even if the surface
    // no longer has a usable size when the contact ends.
    submit({...fact, phase: 3, timestampNs: Math.max(timestamp, fact.timestampNs + 1), historical: false});
    releaseCapture(fact.pointer);
  }

  function forward(event, phase, contact) {
    const {source} = contact;
    const rect = canvas.getBoundingClientRect(), [width, height] = logicalSize();
    if (!(rect.width > 0 && rect.height > 0 && width > 0 && height > 0)) {
      if (phase === 2) cancel(contact, timeNs(event));
      if (phase === 0) releaseCapture(event.pointerId);
      return;
    }
    const history = phase === 1 && event.getCoalescedEvents ? event.getCoalescedEvents() : [];
    const samples = [...history];
    if (!sameSample(samples.at(-1), event)) samples.push(event);
    for (let i = 0; i < samples.length; ++i) {
      const s = samples[i], rawTime = timeNs(s);
      // Different coalesced positions can share a DOM timestamp. Preserve
      // their order while forwarding strictly increasing Runtime timestamps.
      if (phase === 1 && (rawTime < contact.domTimestamp ||
          (rawTime === contact.domTimestamp && sameSample(contact.sample, s)))) continue;
      const time = Math.max(rawTime, (contact.fact?.timestampNs ?? 0) + 1);
      const fact = {source, pointer: event.pointerId, phase,
        x: (s.clientX - rect.left) * width / rect.width,
        y: (s.clientY - rect.top) * height / rect.height, timestampNs: time,
        pressure: Number.isFinite(s.pressure) ? s.pressure : 0,
        pressureAvailable: source === 2 && Number.isFinite(s.pressure),
        geometryAvailable: source !== 1 && s.width > 1 && s.height > 1,
        width: s.width || 0, height: s.height || 0,
        historical: i < history.length, shift: !!s.shiftKey};
      if (!submit(fact)) {
        if (contact.fact) cancel(contact, time + 1);
        else releaseCapture(event.pointerId);
        return;
      }
      contact.domTimestamp = rawTime;
      contact.sample = s;
      contact.fact = fact;
    }
    if (phase === 0) active.set(contact.key, contact);
    if (phase === 2) {
      retire(contact);
      releaseCapture(event.pointerId);
    }
    // A recovered release over other page UI keeps that target's defaults.
    if (event.currentTarget === canvas || event.composedPath().includes(canvas)) event.preventDefault();
  }

  function cancelLostOnDown(event) {
    const contact = currentContact(event);
    if (contact?.captureLoss) cancel(contact);
  }

  function onDown(event) {
    const source = sourceFor(event.pointerType), key = keyFor(event);
    if (!source) return;
    cancelLostOnDown(event);
    if (active.has(key)) return;
    canvas.setPointerCapture(event.pointerId);
    forward(event, 0, {key, source});
  }

  function onMove(event) {
    const contact = currentContact(event);
    if (contact && !contact.captureLoss) forward(event, 1, contact);
  }

  function onUp(event) {
    const contact = currentContact(event);
    if (!contact || event.buttons !== 0 || (event.currentTarget !== canvas && !contact.captureLoss)) return;
    if (contact.captureLoss && timeNs(event) > contact.captureLoss.deadline) {
      cancel(contact);
      return;
    }
    forward(event, 2, contact);
  }

  function onCancel(event) {
    const contact = currentContact(event);
    if (contact) cancel(contact, timeNs(event));
  }

  function onLostCapture(event) {
    const contact = currentContact(event);
    if (!contact || contact.captureLoss || canvas.hasPointerCapture?.(event.pointerId)) return;
    // Once capture is gone, the browser can hit-test Up to another element.
    // Allow a short window for that release. An abandoned contact rolls back.
    contact.captureLoss = {
      deadline: timeNs(event) + CAPTURE_LOSS_GRACE_MS * NS_PER_MS,
      timer: setTimeout(() => cancel(contact), CAPTURE_LOSS_GRACE_MS),
    };
  }

  function onGotCapture(event) {
    // A transfer has an explicit new capture target. Its Up is owned there.
    const contact = currentContact(event);
    if (contact?.captureLoss && !canvas.hasPointerCapture?.(event.pointerId)) cancel(contact, timeNs(event));
  }

  function cancelAll() {
    for (const contact of active.values()) cancel(contact);
  }

  function cancelOnEscape(event) {
    if (event.key === 'Escape' && !event.isComposing && active.size) {
      cancelAll();
      event.preventDefault();
    }
  }
  const cancelWhenHidden = () => { if (page.visibilityState === 'hidden') cancelAll(); };
  const capture = {capture: true};
  const listeners = [
    [canvas, 'pointerdown', onDown], [canvas, 'pointermove', onMove],
    [canvas, 'pointerup', onUp], [canvas, 'pointercancel', onCancel],
    [canvas, 'lostpointercapture', onLostCapture],
    // Capture phase observes off-canvas termination even when a target stops bubbling.
    [lifecycle, 'pointerdown', cancelLostOnDown, capture],
    [lifecycle, 'pointerup', onUp, capture], [lifecycle, 'pointercancel', onCancel, capture],
    [lifecycle, 'gotpointercapture', onGotCapture, capture],
    [lifecycle, 'keydown', cancelOnEscape], [lifecycle, 'blur', cancelAll],
    [lifecycle, 'pagehide', cancelAll], [page, 'visibilitychange', cancelWhenHidden],
  ];
  for (const [target, name, listener, options] of listeners) target?.addEventListener(name, listener, options);
  const dispose = () => {
    for (const [target, name, listener, options] of listeners) target?.removeEventListener(name, listener, options);
    cancelAll();
  };
  dispose.cancelAll = cancelAll;
  return dispose;
}

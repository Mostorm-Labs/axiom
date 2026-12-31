function sameSample(a, b) {
  return a && a.timeStamp === b.timeStamp && a.clientX === b.clientX &&
    a.clientY === b.clientY && a.pressure === b.pressure &&
    a.width === b.width && a.height === b.height && a.shiftKey === b.shiftKey;
}

const CAPTURE_LOSS_GRACE_MS = 50;
const NS_PER_MS = 1_000_000;
const MOVE_LIMIT = 64, MOVE_STRIDE = 32;

// Consumed synchronously by the private Session pointer decoder. Do not
// retain this view after submitMoves returns or wait for another DOM event.
function writeMove(view, index, fact) {
  const offset = index * MOVE_STRIDE;
  view.setFloat64(offset, fact.timestampNs, true);
  view.setFloat32(offset + 8, fact.x, true);
  view.setFloat32(offset + 12, fact.y, true);
  view.setFloat32(offset + 16, fact.pressure, true);
  view.setFloat32(offset + 20, fact.width, true);
  view.setFloat32(offset + 24, fact.height, true);
  view.setUint32(offset + 28, (fact.pressureAvailable ? 1 : 0) | (fact.geometryAvailable ? 2 : 0) |
    (fact.historical ? 4 : 0) | (fact.shift ? 8 : 0), true);
}
const keyFor = event => `${event.pointerType}:${event.pointerId}`;
const timeNs = event => Math.max(1, Math.round(event.timeStamp * NS_PER_MS));
const sourceFor = type => type === 'touch' ? 3 : type === 'pen' ? 2 : type === 'mouse' ? 1 : 0;

// Each Pointer Events dimension defaults to 1 when it is unavailable. The
// API does not identify whether a reported 1 was measured, so treat it as
// ambiguous. Other positive measurements, including subpixel dimensions on
// scaled displays, are retained.
function measuredGeometry(source, width, height) {
  return source !== 1 && Number.isFinite(width) && Number.isFinite(height) &&
    width > 0 && height > 0 && width !== 1 && height !== 1;
}

// DOM collection only: the caller forwards these facts to its Runtime owner.
// logicalSize is in Runtime view coordinates; it is not a camera transform.
export function installPointerInput({canvas, logicalSize, submit, submitMoves, canBatchMoves = () => true,
  lifecycle = canvas.ownerDocument?.defaultView ?? globalThis.window}) {
  const active = new Map();
  const moves = submitMoves && new DataView(new ArrayBuffer(MOVE_LIMIT * MOVE_STRIDE));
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
    const length = history.length + (sameSample(history.at(-1), event) ? 0 : 1);
    const batch = phase === 1 && moves && contact.batchMoves && canBatchMoves();
    let count = 0, {domTimestamp, sample, fact: last} = contact;
    const flush = () => {
      if (!submitMoves({source, pointer: event.pointerId, phase, moveCount: count},
          new Uint8Array(moves.buffer, 0, count * MOVE_STRIDE))) {
        // Never replay a rejected chunk. Cancel this generation once, using
        // the last accepted position and a timestamp after all attempted rows.
        cancel(contact, last.timestampNs + 1);
        return false;
      }
      contact.domTimestamp = domTimestamp;
      contact.sample = sample;
      contact.fact = last;
      count = 0;
      return true;
    };
    for (let i = 0; i < length; ++i) {
      const s = i < history.length ? history[i] : event, rawTime = timeNs(s);
      // Different coalesced positions can share a DOM timestamp. Preserve
      // their order while forwarding strictly increasing Runtime timestamps.
      if (phase === 1 && (rawTime < domTimestamp ||
          (rawTime === domTimestamp && sameSample(sample, s)))) continue;
      const time = Math.max(rawTime, (last?.timestampNs ?? 0) + 1);
      const fact = {source, pointer: event.pointerId, phase,
        x: (s.clientX - rect.left) * width / rect.width,
        y: (s.clientY - rect.top) * height / rect.height, timestampNs: time,
        pressure: Number.isFinite(s.pressure) ? s.pressure : 0,
        pressureAvailable: source === 2 && Number.isFinite(s.pressure),
        geometryAvailable: measuredGeometry(source, s.width, s.height),
        width: Number.isFinite(s.width) ? s.width : 0,
        height: Number.isFinite(s.height) ? s.height : 0,
        historical: i < history.length, shift: !!s.shiftKey};
      domTimestamp = rawTime;
      sample = s;
      last = fact;
      if (batch) {
        writeMove(moves, count++, fact);
        if (count === MOVE_LIMIT && !flush()) return;
        continue;
      }
      const result = submit(fact);
      if (!result) {
        if (contact.fact) cancel(contact, time + 1);
        else releaseCapture(event.pointerId);
        return;
      }
      if (phase === 0) contact.batchMoves = result.batchMoves === true;
      contact.domTimestamp = rawTime;
      contact.sample = s;
      contact.fact = fact;
    }
    if (count && !flush()) return;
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

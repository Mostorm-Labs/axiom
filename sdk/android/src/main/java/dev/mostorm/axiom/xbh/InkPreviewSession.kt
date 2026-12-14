package dev.mostorm.axiom.xbh

import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.MotionEvent
import android.widget.FrameLayout
import org.json.JSONObject

/** UI-owner settings and binding for one Axiom session token. */
internal class InkPreviewSession(private var options: InkPreviewOptions) {
  private var canvas: FrameLayout? = null
  private var layer: XbhPreviewLayer? = null

  private val supported = XbhPreviewLayer.isSupportedDevice()
  private val ui = Handler(Looper.getMainLooper())
  private var lastStatus = status()
  private var recovering = false
  private var recoveries = 0
  private class Observer(val notify: (JSONObject) -> Unit) { var last: String? = null }
  private val observers = mutableSetOf<Observer>()
  private var scheduled = false
  private val dispatch = Runnable {
    scheduled = false
    if (observers.isEmpty()) return@Runnable
    val json = snapshot().toString()
    for (entry in observers.toList()) {
      if (entry !in observers || entry.last == json) continue
      entry.last = json
      try {
        entry.notify(JSONObject(json))
      } catch (error: Exception) {
        observers.remove(entry)
        Log.e("Axiom", "Removed failing ink preview listener", error)
      }
    }
  }

  fun subscribe(notify: (JSONObject) -> Unit): AutoCloseable {
    check(observers.size < 64) { "CAPACITY" }
    val entry = Observer(notify)
    observers.add(entry)
    schedule()
    return AutoCloseable { observers.remove(entry) }
  }

  fun stopNotifications() {
    observers.clear()
    ui.removeCallbacks(dispatch)
    scheduled = false
  }

  private fun schedule() {
    if (scheduled || observers.isEmpty()) return
    scheduled = ui.post(dispatch)
  }

  // Driver and surface readiness can change without any document operation.
  // Observe them on the existing UI frame tick. No JSON or callback per frame.
  private fun refresh() {
    val next = status()
    if (next == lastStatus) return
    if (next == "unavailable") recovering = true
    if (next == "ready" && recovering) {
      if (recoveries < Int.MAX_VALUE) recoveries++
      recovering = false
    }
    lastStatus = next
    schedule()
  }

  fun attach(view: FrameLayout) {
    canvas = view
    apply()
    refresh()
  }

  fun detach() {
    clear()
    canvas = null
    refresh()
  }

  fun resize() { layer?.resize() }
  fun cancel() { layer?.cancel() }
  fun tracks(event: MotionEvent, phase: Int) = layer?.tracks(event, phase) == true
  fun needsStyle() = layer?.needsStyle() == true
  fun observe(event: MotionEvent, phase: Int, accepted: Boolean, feedback: LongArray,
              style: FloatArray, density: Float) {
    layer?.observe(event, phase, accepted, feedback, style, density)
  }
  fun coveredRoundPointer(): Long =
    if (options.roundSkiaPreview) 0L else layer?.coveredRoundPointer() ?: 0L
  fun hasReleasedStrokes() = layer?.hasReleasedStrokes() == true
  fun onFrame(presented: Long) {
    layer?.onFrame(presented)
    if (layer != null) refresh()
  }

  fun configure(patch: JSONObject) {
    val next = options.patch(patch)
    if (options == next) return
    // A strategy switch must retire the old layer even if a stroke is still in flight.
    if (options.refreshStrategy != next.refreshStrategy) clear()
    options = next
    apply()
    refresh()
    schedule()
  }

  private fun clear() {
    layer?.close()
    layer = null
  }

  private fun apply() {
    val view = canvas ?: return
    if (!options.enabled || !supported) {
      clear()
      return
    }
    val preview = layer ?: XbhPreviewLayer(view, options.refreshStrategy == "region").also { layer = it }
    preview.configure(
      options.brushMode == "allInk",
      if (options.color == "brush") -1 else options.color.substring(1).toInt(16),
      options.opacity?.toFloat() ?: -1f,
      options.showDelayMs, options.hideAfter == "lift", options.hideDelayMs,
    )
  }

  private fun status(): String = when {
    !supported -> "unsupported"
    !options.enabled -> "disabled"
    canvas == null -> "detached"
    layer?.hasFailed() == true -> "unavailable"
    layer?.isReady() == true -> "ready"
    else -> "starting"
  }

  private fun snapshot() = JSONObject().put("settings", options.toJson()).put("status", lastStatus)
    .put("recoveryCount", recoveries).put("reason", when (lastStatus) {
      "unsupported" -> "deviceUnsupported"
      "unavailable" -> "driverUnavailable"
      else -> JSONObject.NULL
    })

  fun read(): JSONObject {
    refresh()
    return snapshot()
  }
}

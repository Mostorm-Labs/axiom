package dev.mostorm.axiom.xbh

import android.view.MotionEvent
import dev.mostorm.axiom.AxiomCanvasView
import org.json.JSONObject

/** UI-owner settings and binding for one Axiom session token. */
internal class InkPreviewSession(private var options: InkPreviewOptions) {
  private var canvas: AxiomCanvasView? = null
  private var layer: XbhPreviewLayer? = null

  fun attach(view: AxiomCanvasView) {
    canvas = view
    apply()
  }

  fun detach() {
    clear()
    canvas = null
  }

  fun resize() { layer?.resize() }
  fun cancel() { layer?.cancel() }
  fun tracks(event: MotionEvent, phase: Int) = layer?.tracks(event, phase) == true
  fun needsStyle() = layer?.needsStyle() == true
  fun observe(event: MotionEvent, phase: Int, accepted: Boolean, feedback: LongArray,
              style: FloatArray, density: Float) {
    layer?.observe(event, phase, accepted, feedback, style, density)
  }
  fun hasReleasedStrokes() = layer?.hasReleasedStrokes() == true
  fun onFrame(presented: Long) { layer?.onFrame(presented) }

  fun configure(patch: JSONObject) {
    val next = options.patch(patch)
    if (options == next) return
    // A strategy switch must retire the old layer even if a stroke is still in flight.
    if (options.refreshStrategy != next.refreshStrategy) clear()
    options = next
    apply()
  }

  private fun clear() {
    layer?.close()
    layer = null
  }

  private fun apply() {
    val view = canvas ?: return
    if (!options.enabled || !XbhPreviewLayer.isSupportedDevice()) {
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

  fun status(): String = when {
    !XbhPreviewLayer.isSupportedDevice() -> "unsupported"
    !options.enabled -> "disabled"
    canvas == null -> "detached"
    layer?.hasFailed() == true -> "unavailable"
    layer?.isReady() == true -> "ready"
    else -> "starting"
  }

  fun read() = JSONObject().put("settings", options.toJson()).put("status", status())
}

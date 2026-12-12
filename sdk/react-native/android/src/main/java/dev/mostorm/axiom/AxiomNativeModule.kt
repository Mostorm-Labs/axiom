package dev.mostorm.axiom

import com.facebook.react.bridge.Promise
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReadableArray
import com.facebook.react.bridge.UiThreadUtil
import com.facebook.react.module.annotations.ReactModule
import dev.mostorm.axiom.xbh.InkPreviewOptions
import dev.mostorm.axiom.xbh.InkPreviewSession
import org.json.JSONObject

@ReactModule(name = "AxiomNative")
class AxiomNativeModule(context: ReactApplicationContext) : NativeAxiomSpec(context) {
  companion object { init { System.loadLibrary("axiom_react_native_android") } }
  private external fun initializeRuntime(): Int
  private external fun create(options: String, snapshot: ByteArray): String
  private external fun call(session: String, request: String, bytes: ByteArray): String
  private external fun dispose(session: String): Boolean
  private val inkPreviews = mutableMapOf<String, InkPreviewSession>()

  internal fun inkPreviewSession(token: String) = inkPreviews[token]
  private fun data(value: ReadableArray): ByteArray {
    require(value.size() <= 134217728)
    return ByteArray(value.size()) { i -> val n=value.getDouble(i);require(n>=0&&n<=255&&n%1.0==0.0);n.toInt().toByte() }
  }
  private fun owner(promise: Promise, action: () -> Any?) {
    UiThreadUtil.runOnUiThread { try { promise.resolve(action()) } catch (e: Exception) { promise.reject("AXIOM_REJECTED", e.message, e) } }
  }
  override fun createSession(options: String, snapshot: ReadableArray, promise: Promise) {
    owner(promise) {
      val bytes=data(snapshot)
      val startup = JSONObject(options)
      val ink = startup.remove("androidInkPreview")
      require(ink == null || ink is JSONObject) { "Invalid Android ink preview options" }
      val preview = InkPreviewOptions().let { if (ink is JSONObject) it.patch(ink) else it }
      require(initializeRuntime()==0) { "Native initialization failed" }
      val session = create(if (ink == null) options else startup.toString(), bytes)
      inkPreviews[session] = InkPreviewSession(preview)
      session
    }
  }

  private fun inkRequest(session: String, request: JSONObject, bytes: ReadableArray): String {
    fun error(code: String) = JSONObject().put("ok", false).put("code", code).toString()
    val preview = inkPreviews[session] ?: return error("INVALID_SESSION")
    if (bytes.size() != 0) return error("INVALID_ARGUMENT")
    try {
      when (request.optString("action")) {
        "read" -> Unit
        "configure" -> preview.configure(request.getJSONObject("settings"))
        else -> return error("INVALID_ARGUMENT")
      }
    } catch (_: IllegalArgumentException) {
      return error("INVALID_ARGUMENT")
    } catch (_: org.json.JSONException) {
      return error("INVALID_ARGUMENT")
    }
    return JSONObject().put("ok", true).put("value", preview.read()).toString()
  }

  override fun request(session: String, request: String, bytes: ReadableArray, promise: Promise) {
    owner(promise) {
      if (request.contains("\"androidInkPreview\"")) {
        val command = JSONObject(request)
        if (command.optString("command") == "androidInkPreview") return@owner inkRequest(session, command, bytes)
      }
      call(session,request,data(bytes))
    }
  }
  override fun close(session: String, promise: Promise) {
    owner(promise) {
      require(dispose(session)) { "Finish IME or drain data custody before close" }
      inkPreviews.remove(session)?.detach()
      null
    }
  }
  override fun invalidate() {
    UiThreadUtil.runOnUiThread {
      for (preview in inkPreviews.values) preview.detach()
      inkPreviews.clear()
    }
    super.invalidate()
  }
}

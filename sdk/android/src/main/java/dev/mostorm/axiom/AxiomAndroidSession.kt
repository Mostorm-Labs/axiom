package dev.mostorm.axiom

import android.content.Context
import android.os.Looper
import dev.mostorm.axiom.xbh.InkPreviewOptions
import dev.mostorm.axiom.xbh.InkPreviewSession
import org.json.JSONException
import org.json.JSONObject

/** Called on the main looper with a caller-owned copy of the latest preview state. */
fun interface InkPreviewListener {
  fun onInkPreviewChanged(state: JSONObject)
}

/** Caller-owned JSON response and binary payload. Empty bytes mean no payload. */
data class AxiomBinaryResponse(val json: String, val bytes: ByteArray)

/** One old page per isolated new document; see the NearHub import contract. */
enum class LegacyImportAction(val code: Int) {
  ONCE(0), BEGIN(1), APPEND(2), FINISH(3), PROGRESS(4), CANCEL(5),
  FRAGMENT_BEGIN(6), FRAGMENT_APPEND(7), FRAGMENT_END(8)
}

/** UI-thread handle to one native SDK session. A view can detach without closing it. */
class AxiomAndroidSession private constructor(
  @get:JvmSynthetic internal val token: String,
  private val ink: InkPreviewSession,
  fontAssets: FontAssetProvider?,
  fontAssetIdentity: Any?,
) : AutoCloseable {
  val fonts = AxiomFonts(this, fontAssets, fontAssetIdentity)
  private var attached: AxiomCanvasView? = null
  private var closed = false

  companion object {
    /** Snapshot bytes are copied on entry. Restore requires the original documentId and restore metadata. */
    @JvmStatic @JvmOverloads
    fun create(options: String = "{}", snapshot: ByteArray = byteArrayOf(),
               fontAssets: FontAssetProvider? = null): AxiomAndroidSession =
      createSession(options, snapshot, fontAssets, fontAssets, null)

    /** Read managed faces from the application's packaged assets/fonts directory. */
    @JvmStatic @JvmOverloads
    fun create(context: Context, options: String = "{}", snapshot: ByteArray = byteArrayOf()): AxiomAndroidSession {
      val assets = context.applicationContext.assets
      return createSession(options, snapshot, FontAssetProvider { assets.open(it) }, assets,
                           context.applicationContext.cacheDir.absolutePath)
    }

    private fun createSession(options: String, snapshot: ByteArray, fontAssets: FontAssetProvider?,
                              fontAssetIdentity: Any?, importCacheDir: String?): AxiomAndroidSession {
      checkUiThread()
      require(snapshot.size <= 134217728 && options.length <= 1048576) { "Invalid startup size" }
      val startup = JSONObject(options)
      if (importCacheDir != null) startup.put("legacyImportCacheDir", importCacheDir)
      val patch = startup.remove("androidInkPreview")
      require(patch == null || patch is JSONObject) { "Invalid Android ink preview options" }
      val defaults = InkPreviewOptions()
      val ink = InkPreviewSession(if (patch is JSONObject) defaults.patch(patch) else defaults)
      check(AxiomAndroidBridge.initializeRuntime() == 0) { "Native initialization failed" }
      val token = AxiomAndroidBridge.create(if (patch == null && importCacheDir == null) options else startup.toString(), snapshot)
      return AxiomAndroidSession(token, ink, fontAssets, fontAssetIdentity)
    }

    private fun checkUiThread() {
      check(Looper.myLooper() == Looper.getMainLooper()) { "WRONG_THREAD" }
    }
  }

  @JvmSynthetic internal fun ensureOpen() {
    checkUiThread()
    check(!closed) { "CLOSED" }
  }

  @JvmSynthetic internal fun bind(view: AxiomCanvasView): InkPreviewSession {
    ensureOpen()
    check(attached == null) { "ALREADY_ATTACHED" }
    attached = view
    ink.attach(view)
    return ink
  }

  @JvmSynthetic internal fun unbind(view: AxiomCanvasView) {
    if (attached !== view) return
    ink.detach()
    attached = null
  }

  /** Returns an owned settings/status snapshot, independent of the document. */
  fun readInkPreview(): JSONObject {
    ensureOpen()
    return ink.read()
  }

  /** Initial then changed settings/availability, coalesced on the main looper.
   * Close the subscription on the UI thread. Session close cancels all deliveries. */
  fun subscribeInkPreview(listener: InkPreviewListener): AutoCloseable {
    ensureOpen()
    val subscription = ink.subscribe(listener::onInkPreviewChanged)
    return AutoCloseable {
      checkUiThread()
      subscription.close()
    }
  }

  /** Applies a partial settings object atomically. No document edit or undo entry. */
  fun configureInkPreview(settings: JSONObject): JSONObject {
    ensureOpen()
    ink.configure(settings)
    return ink.read()
  }

  /** Per-session touch settings. Responses contain the complete applied value. */
  fun getTouchPolicy(): String =
    request(JSONObject().put("command", "touchPolicy").put("action", "read").toString())

  /** Apply settings to contacts that begin after this call. */
  fun setTouchPolicy(policy: JSONObject): String =
    request(JSONObject().put("command", "touchPolicy").put("action", "set").put("policy", policy).toString())

  fun resetTouchPolicy(): String =
    request(JSONObject().put("command", "touchPolicy").put("action", "reset").toString())

  fun setPanConstraint(horizontal: Boolean, vertical: Boolean): String =
    request(JSONObject().put("command", "control").put("kind", "panConstraint")
      .put("horizontal", horizontal).put("vertical", vertical).toString())

  @JvmOverloads fun setCanvasBounds(width: Float? = null, height: Float? = null,
                                   x: Float = 0f, y: Float = 0f): String {
    require(x.isFinite() && y.isFinite() && (width == null || width.isFinite() && width > 0) &&
      (height == null || height.isFinite() && height > 0))
    return request(JSONObject().put("command", "control").put("kind", "canvasBounds")
      .put("x", x).put("y", y).put("width", width).put("height", height).toString())
  }

  /** SDK JSON request. Input bytes are copied and the returned JSON is caller-owned. */
  @JvmOverloads fun request(request: String, bytes: ByteArray = byteArrayOf()): String {
    ensureOpen()
    require(bytes.size <= 134217728 && request.length <= 1048576) { "Invalid request size" }
    if (request.contains("\"androidInkPreview\"")) {
      val command = JSONObject(request)
      if (command.optString("command") == "androidInkPreview") {
        val invalid = """{"ok":false,"code":"INVALID_ARGUMENT"}"""
        if (bytes.isNotEmpty()) return invalid
        val value = try {
          when (command.optString("action")) {
            "read" -> readInkPreview()
            "configure" -> configureInkPreview(command.getJSONObject("settings"))
            else -> return invalid
          }
        } catch (_: IllegalArgumentException) {
          return invalid
        } catch (_: JSONException) {
          return invalid
        }
        return JSONObject().put("ok", true).put("value", value).toString()
      }
    }
    return AxiomAndroidBridge.call(token, request, bytes)
  }

  /** Like request, but binary command output is returned separately rather
   * than expanded into JSON. Inspect json.ok before using bytes. The payload
   * is caller-owned and does not imply snapshot persistence. */
  @JvmOverloads fun requestBinary(request: String, bytes: ByteArray = byteArrayOf()): AxiomBinaryResponse {
    ensureOpen()
    require(bytes.size <= 134217728 && request.length <= 1048576) { "Invalid request size" }
    if (request.contains("\"androidInkPreview\"") && JSONObject(request).optString("command") == "androidInkPreview")
      return AxiomBinaryResponse(this.request(request, bytes), byteArrayOf())
    return AxiomAndroidBridge.callBinary(token, request, bytes)
  }

  /** Host-decoded UTF-8 JSON. The returned JSON describes import state; the
   * caller owns snapshot persistence. Call on the session owner thread. */
  @JvmOverloads fun importLegacyJson(action: LegacyImportAction, json: ByteArray = byteArrayOf(),
                                     fontId: String? = null): String {
    ensureOpen()
    require(json.size <= 134217728) { "Invalid import size" }
    require(fontId == null || (action.code <= 1 && fontId.matches(Regex("[0-9a-f]{32}")))) {
      "Invalid font identifier"
    }
    return AxiomAndroidBridge.importLegacyJson(token, action.code, json, fontId)
  }

  /** Begin one page import. Append callbacks provide backpressure on the main looper. */
  @JvmOverloads fun beginLegacyImport(fontId: String? = null,
                                     onProgress: (JSONObject) -> Unit = {}): LegacyImportSession {
    ensureOpen()
    return LegacyImportSession(this, fontId, onProgress)
  }

  /** Import one decoded page. Keep json unchanged until completion. */
  @JvmOverloads fun importLegacyJson(json: ByteArray, completion: (Result<JSONObject>) -> Unit,
                                     fontId: String? = null,
                                     onProgress: (JSONObject) -> Unit = {}): LegacyImportSession {
    val importer = beginLegacyImport(fontId, onProgress)
    importer.append(json) { result ->
      result.fold(onSuccess = { importer.finish(completion) },
                  onFailure = { completion(Result.failure(it)) })
    }
    return importer
  }

  @JvmSynthetic internal fun detachView() { attached?.setSession(null) }

  override fun close() {
    checkUiThread()
    if (closed) return
    check(AxiomAndroidBridge.dispose(token)) { "Finish IME or drain data custody before close" }
    closed = true
    ink.stopNotifications()
    attached?.onSessionClosed(this)
  }
}

private object AxiomAndroidBridge {
  init { System.loadLibrary("axiom_android_jni") }
  external fun initializeRuntime(): Int
  external fun create(options: String, snapshot: ByteArray): String
  external fun call(session: String, request: String, bytes: ByteArray): String
  external fun callBinary(session: String, request: String, bytes: ByteArray): AxiomBinaryResponse
  external fun importLegacyJson(session: String, action: Int, bytes: ByteArray, fontId: String?): String
  external fun dispose(session: String): Boolean
}

package dev.mostorm.axiom

import com.facebook.react.bridge.Promise
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReadableArray
import com.facebook.react.bridge.UiThreadUtil
import com.facebook.react.module.annotations.ReactModule

@ReactModule(name = "AxiomNative")
class AxiomNativeModule(context: ReactApplicationContext) : NativeAxiomSpec(context) {
  private val sessions = mutableMapOf<String, AxiomAndroidSession>()
  internal fun resolve(token: String) = sessions[token]
  private fun call(token: String, request: String, bytes: ByteArray): String =
    sessions[token]?.request(request, bytes) ?: """{"ok":false,"code":"INVALID_SESSION"}"""

  private fun data(value: ReadableArray): ByteArray {
    require(value.size() <= 134217728)
    return ByteArray(value.size()) { i -> val n=value.getDouble(i);require(n>=0&&n<=255&&n%1.0==0.0);n.toInt().toByte() }
  }
  private fun owner(promise: Promise, action: () -> Any?) {
    UiThreadUtil.runOnUiThread { try { promise.resolve(action()) } catch (e: Exception) { promise.reject("AXIOM_REJECTED", e.message, e) } }
  }
  override fun createSession(options: String, snapshot: ReadableArray, promise: Promise) {
    owner(promise) {
      val session = AxiomAndroidSession.create(reactApplicationContext, options, data(snapshot))
      sessions[session.token] = session
      session.token
    }
  }
  override fun request(session: String, request: String, bytes: ReadableArray, promise: Promise) {
    owner(promise) { call(session, request, data(bytes)) }
  }
  override fun importLegacyJson(session: String, action: Double, bytes: ReadableArray, font: String, promise: Promise) {
    owner(promise) {
      require(action.isFinite() && action >= 0 && action <= 8 && action % 1.0 == 0.0)
      val kind = LegacyImportAction.values().firstOrNull { it.code == action.toInt() }
        ?: throw IllegalArgumentException("Invalid import action")
      checkNotNull(sessions[session]) { "INVALID_SESSION" }
        .importLegacyJson(kind, data(bytes), font.ifEmpty { null })
    }
  }
  override fun close(session: String, promise: Promise) {
    owner(promise) {
      checkNotNull(sessions[session]) { "INVALID_SESSION" }.close()
      sessions.remove(session)
      null
    }
  }
  override fun invalidate() {
    UiThreadUtil.runOnUiThread {
      for (session in sessions.values) {
        session.detachView()
        try {
          session.close()
        } catch (e: IllegalStateException) {
          android.util.Log.w("AxiomNative", "Session still busy during React teardown", e)
        }
      }
      sessions.clear()
    }
    super.invalidate()
  }
}

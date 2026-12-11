package dev.mostorm.axiom

import com.facebook.react.bridge.Promise
import com.facebook.react.bridge.ReactApplicationContext
import com.facebook.react.bridge.ReadableArray
import com.facebook.react.bridge.UiThreadUtil
import com.facebook.react.module.annotations.ReactModule

@ReactModule(name = "AxiomNative")
class AxiomNativeModule(context: ReactApplicationContext) : NativeAxiomSpec(context) {
  companion object { init { System.loadLibrary("axiom_react_native_android") } }
  private external fun initialize(): Int
  private external fun create(options: String, snapshot: ByteArray): String
  private external fun call(session: String, request: String, bytes: ByteArray): String
  private external fun dispose(session: String): Boolean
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
      require(initialize()==0) { "Native initialization failed" }
      create(options,bytes)
    }
  }
  override fun request(session: String, request: String, bytes: ReadableArray, promise: Promise) {
    owner(promise) { call(session,request,data(bytes)) }
  }
  override fun close(session: String, promise: Promise) { owner(promise) { require(dispose(session)) { "Finish IME or drain data custody before close" };null } }
}

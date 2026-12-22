package dev.mostorm.axiom

import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import java.util.concurrent.CancellationException

/** One isolated page import. Call on the main looper with an attached canvas.
 * The source bytes must remain alive and unchanged until append's completion.
 * Callbacks are invoked on the main looper. A failed or cancelled session must
 * be discarded, including its staging document. */
class LegacyImportSession internal constructor(
  private val owner: AxiomAndroidSession,
  fontId: String?,
  private val onProgress: (JSONObject) -> Unit,
) {
  private enum class State { IDLE, SENDING, FINISHING, DONE, CANCELLED, FAILED }
  private val handler = Handler(Looper.getMainLooper())
  private var state = State.IDLE
  private var epoch = 0L
  private var pending: ((Result<JSONObject>) -> Unit)? = null

  init { invoke(LegacyImportAction.BEGIN, fontId = fontId) }

  private fun invoke(action: LegacyImportAction, bytes: ByteArray = byteArrayOf(), fontId: String? = null): JSONObject {
    val reply = JSONObject(owner.importLegacyJson(action, bytes, fontId))
    if (!reply.optBoolean("ok")) throw IllegalStateException(reply.optString("code", "IMPORT_FAILED_DISCARD_STAGING"))
    return reply
  }

  private fun fail(token: Long, error: Throwable) {
    if (token != epoch || state == State.DONE || state == State.CANCELLED || state == State.FAILED) return
    state = State.FAILED; epoch++
    try { invoke(LegacyImportAction.CANCEL) } catch (_: Exception) {}
    val callback = pending; pending = null
    callback?.invoke(Result.failure(error))
  }

  private fun waitFor(token: Long, complete: (JSONObject) -> Boolean, next: (JSONObject) -> Unit) {
    handler.postDelayed({
      if (token != epoch || (state != State.SENDING && state != State.FINISHING)) return@postDelayed
      try {
        val reply = invoke(LegacyImportAction.PROGRESS)
        onProgress(reply)
        if (token != epoch) return@postDelayed
        if (reply.optString("phase") == "cancelled") throw CancellationException("Import cancelled")
        if (reply.optString("phase") == "failed") throw IllegalStateException("IMPORT_FAILED_DISCARD_STAGING")
        if (complete(reply)) next(reply) else waitFor(token, complete, next)
      } catch (error: Exception) { fail(token, error) }
    }, 1)
  }

  /** Submit one complete JSON envelope. Any number of rows is accepted within
   * the documented total resource budget; byte splitting is SDK-internal. */
  fun append(json: ByteArray, completion: (Result<JSONObject>) -> Unit) {
    owner.ensureOpen()
    require(json.isNotEmpty() && json.size <= 134217728) { "Invalid import size" }
    check(state == State.IDLE) { "IMPORT_BACKPRESSURE" }
    state = State.SENDING; pending = completion; val token = ++epoch
    fun ready(reply: JSONObject) = reply.optBoolean("readyForInput", false)
    fun send(offset: Int) {
      if (token != epoch) return
      try {
        if (offset == json.size) {
          invoke(LegacyImportAction.FRAGMENT_END)
          waitFor(token, ::ready) { reply ->
            state = State.IDLE; val callback = pending; pending = null; callback?.invoke(Result.success(reply))
          }
        } else {
          val end = minOf(offset + 65536, json.size)
          invoke(LegacyImportAction.FRAGMENT_APPEND, json.copyOfRange(offset, end))
          waitFor(token, ::ready) { send(end) }
        }
      } catch (error: Exception) { fail(token, error) }
    }
    try { invoke(LegacyImportAction.FRAGMENT_BEGIN); waitFor(token, ::ready) { send(0) } }
    catch (error: Exception) { fail(token, error) }
  }

  /** Finish planning and Runtime commits; completion does not persist a snapshot. */
  fun finish(completion: (Result<JSONObject>) -> Unit) {
    owner.ensureOpen(); check(state == State.IDLE) { "IMPORT_BACKPRESSURE" }
    state = State.FINISHING; pending = completion; val token = ++epoch
    try {
      invoke(LegacyImportAction.FINISH)
      waitFor(token, { it.optString("phase") == "completed" }) { reply ->
        state = State.DONE; val callback = pending; pending = null
        callback?.invoke(Result.success(reply.getJSONObject("report")))
      }
    } catch (error: Exception) { fail(token, error) }
  }

  /** Cancels without blocking the UI; private worker storage is released on exit. */
  fun cancel() {
    owner.ensureOpen()
    if (state == State.DONE || state == State.CANCELLED || state == State.FAILED) return
    state = State.CANCELLED; epoch++
    try { invoke(LegacyImportAction.CANCEL) } finally {
      val callback = pending; pending = null
      callback?.invoke(Result.failure(CancellationException("Import cancelled")))
    }
  }
}

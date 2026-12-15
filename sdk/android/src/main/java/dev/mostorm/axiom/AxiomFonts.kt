package dev.mostorm.axiom

import android.os.Handler
import android.os.Looper
import org.json.JSONObject
import java.io.InputStream
import java.util.concurrent.CompletableFuture
import java.util.concurrent.Executor
import java.util.concurrent.Executors

/** Open a decoded font stream for a path below the app's asset root. Runs on an I/O thread. */
fun interface FontAssetProvider {
  fun open(path: String): InputStream
}

data class DynamicFont(val key: String, val label: String, val loaded: Boolean)
data class LoadedFont(val key: String, val label: String, val fontId: String)
data class FontRestoreFailure(val fontId: String, val reason: String)
data class FontRestoreResult(val loaded: List<LoadedFont>, val failed: List<FontRestoreFailure>)
data class FontLoadProgress(
  val font: LoadedFont,
  val phase: String,
  val loadedBytes: Int? = null,
  val totalBytes: Int? = null,
)
fun interface FontProgressListener {
  fun onProgress(event: FontLoadProgress)
}

private class FontRequestException(val code: String) : IllegalStateException(code)

private data class FontAsset(
  val font: LoadedFont,
  val path: String?,
  val hash: String,
  val length: Int,
  val fallback: String?,
) {
  constructor(value: JSONObject) : this(
    loadedFont(value),
    value.stringOrNull("path"), value.getString("sha256"), value.getInt("byteLength"),
    value.stringOrNull("fallback"),
  )
}

private fun loadedFont(value: JSONObject) =
  LoadedFont(value.getString("key"), value.getString("label"), value.getString("fontId"))
private fun JSONObject.stringOrNull(key: String): String? = if (isNull(key)) null else getString(key)
private val fontHandler = Handler(Looper.getMainLooper())
private val fontUi = Executor { task ->
  if (Looper.myLooper() == Looper.getMainLooper()) task.run()
  else fontHandler.post(task)
}
private fun failedFontRequest(error: Throwable) =
  CompletableFuture<FontRestoreResult>().apply { completeExceptionally(error) }

private object FontDownloads {
  data class Key(val source: Any, val path: String, val hash: String)
  data class Download(val bytes: CompletableFuture<ByteArray>, val release: () -> Unit)
  private class Flight {
    val bytes = CompletableFuture<ByteArray>()
    val observers = mutableListOf<(Int) -> Unit>()
    var received = 0
    var users = 0
    var finished = false
  }

  private val io = Executors.newFixedThreadPool(2)
  private val flights = mutableMapOf<Key, Flight>()
  private val cache = LinkedHashMap<Key, ByteArray>(4, 0.75f, true)
  private var cachedSize = 0
  private const val maxCache = 48 * 1024 * 1024

  @Synchronized
  fun read(key: Key, provider: FontAssetProvider, length: Int, observe: (Int) -> Unit): Download {
    cache[key]?.let { return Download(CompletableFuture.completedFuture(it)) {} }
    val flight = flights.getOrPut(key) {
      Flight().also { io.execute { stream(it, key, provider, length) } }
    }
    ++flight.users
    if (!flight.finished) {
      if (flight.received > 0) observe(flight.received)
      flight.observers.add(observe)
    }
    return Download(flight.bytes) {
      synchronized(this) {
        flight.observers.remove(observe)
        if (--flight.users == 0 && flights[key] === flight) flights.remove(key)
      }
    }
  }

  private fun stream(flight: Flight, key: Key, provider: FontAssetProvider, length: Int) {
    try {
      val bytes = ByteArray(length)
      provider.open(key.path).use { stream ->
        var offset = 0
        while (offset < length) {
          val count = stream.read(bytes, offset, minOf(length - offset, 65536))
          check(count > 0) { "Invalid font length" }
          offset += count
          synchronized(this) {
            flight.received = offset
            flight.observers.forEach { it(offset) }
          }
        }
        check(stream.read() == -1) { "Invalid font length" }
      }
      synchronized(this) { flight.finished = true }
      flight.bytes.complete(bytes)
    } catch (error: Exception) {
      synchronized(this) {
        flight.finished = true
        if (flights[key] === flight) flights.remove(key)
      }
      flight.bytes.completeExceptionally(error)
    }
  }

  @Synchronized
  fun remember(key: Key, bytes: ByteArray) {
    if (cache.containsKey(key)) return
    while (cachedSize + bytes.size > maxCache) {
      val oldest = cache.entries.iterator()
      cachedSize -= oldest.next().value.size
      oldest.remove()
    }
    cache[key] = bytes
    cachedSize += bytes.size
  }
}

/** Access on the main looper after attaching a CanvasView. Results are caller-owned values. */
class AxiomFonts internal constructor(
  private val session: AxiomAndroidSession,
  private val provider: FontAssetProvider?,
  private val source: Any?,
) {
  fun list(): List<DynamicFont> {
    val fonts = request("list").getJSONArray("value")
    return List(fonts.length()) {
      val font = fonts.getJSONObject(it)
      DynamicFont(font.getString("key"), font.getString("label"), font.getBoolean("loaded"))
    }
  }

  @JvmOverloads
  fun load(key: String, progress: FontProgressListener? = null): CompletableFuture<LoadedFont> {
    session.ensureOpen()
    val plan = try { request("plan", JSONObject().put("key", key)).getJSONObject("value") }
    catch (error: Exception) { return CompletableFuture<LoadedFont>().apply { completeExceptionally(error) } }
    val font = loadedFont(plan.getJSONObject("requested"))
    return execute(plan, progress).thenApply { result ->
      if (result.failed.isNotEmpty()) throw FontRequestException(
        if (result.failed.any { it.reason == "download-failed" }) "FONT_DOWNLOAD_FAILED" else "FONT_BINDING_FAILED",
      )
      font
    }
  }

  @JvmOverloads
  fun load(progress: FontProgressListener? = null): CompletableFuture<FontRestoreResult> {
    session.ensureOpen()
    val plan = try { request("plan").getJSONObject("value") }
    catch (error: Exception) { return failedFontRequest(error) }
    return execute(plan, progress)
  }

  private fun execute(plan: JSONObject, progress: FontProgressListener?): CompletableFuture<FontRestoreResult> {
    val available = mutableListOf<LoadedFont>()
    val failed = plan.getJSONArray("failed").let { array ->
      MutableList(array.length()) {
        val item = array.getJSONObject(it)
        FontRestoreFailure(item.getString("fontId"), item.getString("reason"))
      }
    }
    var future = CompletableFuture.completedFuture(Unit)
    val pending = plan.getJSONArray("pending")
    for (index in 0 until pending.length()) {
      val asset = FontAsset(pending.getJSONObject(index))
      future = future.thenComposeAsync({
        val fail = { reason: String -> failed.add(FontRestoreFailure(asset.font.fontId, reason)); Unit }
        if (failed.any { it.fontId == asset.fallback }) {
          fail("binding-failed")
          return@thenComposeAsync CompletableFuture.completedFuture(Unit)
        }
        val key = asset.path?.let { FontDownloads.Key(source ?: this, "fonts/$it", asset.hash) }
        if (key != null && provider == null) {
          fail("download-failed")
          return@thenComposeAsync CompletableFuture.completedFuture(Unit)
        }
        val download = key?.let {
          FontDownloads.read(it, provider!!, asset.length) { count ->
            fontHandler.post { notify(progress, FontLoadProgress(asset.font, "downloading", count)) }
          }
        }
        val bytes = download?.bytes ?: CompletableFuture.completedFuture(byteArrayOf())
        bytes.handleAsync({ data, downloadError ->
          try {
            if (downloadError != null) fail("download-failed")
            else {
              notify(progress, FontLoadProgress(asset.font, "binding"))
              val bound = request("bind", JSONObject().put("fontId", asset.font.fontId), data)
              if (bound.getBoolean("value")) {
                if (key != null) FontDownloads.remember(key, data)
                available.add(asset.font)
              }
            }
          } catch (error: Exception) {
            fail(if ((error as? FontRequestException)?.code == "FONT_BYTES_REJECTED")
              "download-failed" else "binding-failed")
          } finally {
            download?.release?.invoke()
          }
          Unit
        }, fontUi)
      }, fontUi)
    }
    return future.thenApply { FontRestoreResult(available.toList(), failed.toList()) }
  }

  private fun notify(listener: FontProgressListener?, event: FontLoadProgress) {
    if (listener != null) runCatching { session.ensureOpen(); listener.onProgress(event) }
  }

  private fun request(action: String, payload: JSONObject = JSONObject(), bytes: ByteArray = byteArrayOf()): JSONObject {
    payload.put("command", "fonts").put("action", action)
    val reply = JSONObject(session.request(payload.toString(), bytes))
    if (!reply.getBoolean("ok")) throw FontRequestException(reply.optString("code", "REJECTED"))
    return reply
  }
}

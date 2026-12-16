package dev.mostorm.axiom.xbh

import org.json.JSONObject

internal data class InkPreviewOptions(
  val enabled: Boolean = true,
  val roundSkiaPreview: Boolean = true,
  val refreshStrategy: String = "region",
  val brushMode: String = "round",
  val color: String = "brush",
  val opacity: Double? = null,
  val showDelayMs: Int = 0,
  val hideAfter: String = "presented",
  val hideDelayMs: Int = 0,
) {
  fun patch(json: JSONObject): InkPreviewOptions {
    require(json.keys().asSequence().all { it in fields }) { "Unknown Android ink preview option" }
    fun <T> read(key: String, current: T, validate: (Any) -> T): T =
      if (json.has(key)) validate(json.get(key)) else current
    fun choice(value: Any, first: String, second: String): String {
      require(value == first || value == second)
      return value as String
    }
    fun delay(value: Any): Int {
      require(value is Number)
      val ms = value.toDouble()
      require(ms in 0.0..1000.0 && ms % 1.0 == 0.0)
      return ms.toInt()
    }
    return copy(
      enabled = read("enabled", enabled) { require(it is Boolean); it },
      roundSkiaPreview = read("roundSkiaPreview", roundSkiaPreview) { require(it is Boolean); it },
      refreshStrategy = read("refreshStrategy", refreshStrategy) { choice(it, "surface", "region") },
      brushMode = read("brushMode", brushMode) { choice(it, "round", "allInk") },
      color = read("color", color) {
        require(it is String && (it == "brush" || hexColor.matches(it)))
        it
      },
      opacity = read("opacity", opacity) {
        require(it == "brush" || it is Number && it.toDouble() in 0.0..1.0)
        (it as? Number)?.toDouble()
      },
      showDelayMs = read("showDelayMs", showDelayMs, ::delay),
      hideAfter = read("hideAfter", hideAfter) { choice(it, "presented", "lift") },
      hideDelayMs = read("hideDelayMs", hideDelayMs, ::delay),
    )
  }

  fun toJson() = JSONObject()
    .put("enabled", enabled).put("roundSkiaPreview", roundSkiaPreview)
    .put("refreshStrategy", refreshStrategy).put("brushMode", brushMode)
    .put("color", color).put("opacity", opacity ?: "brush")
    .put("showDelayMs", showDelayMs).put("hideAfter", hideAfter).put("hideDelayMs", hideDelayMs)

  companion object {
    private val hexColor = Regex("#[0-9A-Fa-f]{6}")
    private val fields = setOf("enabled", "roundSkiaPreview", "refreshStrategy", "brushMode", "color", "opacity",
      "showDelayMs", "hideAfter", "hideDelayMs")
  }
}

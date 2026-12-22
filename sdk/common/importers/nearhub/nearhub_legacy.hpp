#pragma once

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Private transport adaptation. These values are an import plan, not a
// canonical document, selection, History, or a consumer-facing C++ ABI.
namespace canvas::sdk::nearhub {
struct Point {
    double x = 0;
    double y = 0;
};
struct Color {
    double r = 0;
    double g = 0;
    double b = 0;
    double a = 1;
    bool enabled = false;
};
enum class Kind { rectangle, ellipse, diamond, sticky, stroke, connector };
struct Element {
    std::string sourceId;
    Kind kind = Kind::stroke;
    double x = 0, y = 0, width = 0, height = 0, opacity = 1, strokeWidth = 1, fontSize = 18;
    std::int64_t zIndex = 0;
    Color fill, stroke, textColor;
    std::string text, alignment;
    std::vector<Point> points;
    Point start, end;
    std::string startTarget, endTarget;
    int startPort = 0, endPort = 0;
    int routing = 0;
    bool startArrow = false, endArrow = false;
};
struct Skip {
    std::string sourceId, reason;
};
struct Plan {
    std::vector<Element> elements;
    std::vector<Skip> skipped;
    std::vector<std::string> degradations;
};
// Experimental preflight component, not a complete streaming importer. Batches
// must contain at most 256 rows and 256 KiB, with at most 32 MiB total scan
// input per page; strokes across batches must be
// ordered by createTime. Forward connector references are checked at finish.
// Errors poison the scanner and require a fresh one.
struct ScanSummary {
    std::size_t rows = 0, active = 0, strokes = 0, erasers = 0;
    std::size_t missingConnectors = 0;
    std::vector<std::string> erasedIds;
};
// One-pass bounded in-memory collector. Each source batch is parsed once and
// converted into private records in original order; it never owns a document.
// Larger pages require a separate bounded spill implementation.
class SingleInput final {
  public:
    SingleInput();
    ~SingleInput();
    SingleInput(const SingleInput&) = delete;
    SingleInput& operator=(const SingleInput&) = delete;
    void append(std::string_view batch);
    Plan finish(const std::atomic_bool* cancelled = nullptr);
    void cancel() noexcept;
    std::size_t rows() const noexcept;
    std::size_t inputBytes() const noexcept;
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#if !defined(__EMSCRIPTEN__) || defined(AXIOM_NEARHUB_WEB_WORKER)
enum class EmitPhase;
// Native import preparation retains a bounded index and spools decoded row
// payloads when its memory budget is reached. Source JSON is never replayed.
// This is private implementation machinery, not an SDK or snapshot format.
class PagedInput final {
  public:
    explicit PagedInput(std::size_t memoryLimit = 4 * 1024 * 1024,
                        std::size_t storageQuota = 128 * 1024 * 1024,
                        std::string temporaryRoot = {});
    ~PagedInput();
    PagedInput(const PagedInput&) = delete;
    PagedInput& operator=(const PagedInput&) = delete;
    void append(std::string_view batch, const std::atomic_bool* cancelled = nullptr,
                std::atomic_size_t* progress = nullptr);
    void beginSource();
    void appendSource(std::string_view bytes, const std::atomic_bool* cancelled = nullptr,
                      std::atomic_size_t* progress = nullptr);
    void endSource();
    Plan prepare(const std::atomic_bool* cancelled = nullptr);
    // Returns false after all paint layers have been emitted. A chunk never
    // contains more than 32 elements. Only prepare's report is authoritative.
    bool next(Plan& chunk, EmitPhase& phase, const std::atomic_bool* cancelled = nullptr);
    std::size_t rows() const noexcept;
    std::size_t inputBytes() const noexcept;
    bool spilled() const noexcept;
    std::size_t converted() const noexcept;
    std::vector<std::string> targetIds() const;
    void closeStorage();
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#endif
class IncrementalScan final {
  public:
    IncrementalScan();
    ~IncrementalScan();
    IncrementalScan(const IncrementalScan&) = delete;
    IncrementalScan& operator=(const IncrementalScan&) = delete;
    void append(std::string_view batch);
    ScanSummary finish();
    std::size_t scannedRows() const noexcept;
    std::size_t replayedRows() const noexcept;
    bool hasExplicitOrdinals() const noexcept;
    // Each verified replay traverses every source row once, in nondecreasing
    // legacy zIndex, breaking ties by the sourceOrdinal string when supplied
    // (otherwise scan order). Only four sequential replay passes are supported.
    void beginReplay();
    Plan verifyReplay(std::string_view batch);
    void finishReplay();
    // Release retained metadata and geometry; this scanner cannot be reused.
    void cancel() noexcept;
  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Throws std::invalid_argument on unsupported, ambiguous or malformed input.
// No Runtime operations or external writes occur during planning.
Plan planPage(std::string_view legacyJson, const std::atomic_bool* cancelled = nullptr);
// Private bridge encoding used only by an isolated import staging Runtime.
enum class EmitPhase { all, bodies, connectors, text, ink };
std::string encodeCommands(const Plan&, std::string_view fontId, EmitPhase phase = EmitPhase::all,
                           const std::atomic_bool* cancelled = nullptr);
} // namespace canvas::sdk::nearhub

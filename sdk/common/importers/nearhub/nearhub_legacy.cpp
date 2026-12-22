#include "nearhub_legacy.hpp"
#include "canvas/semantic/internal/sha256.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <charconv>
#include <cerrno>
#include <cstdio>
#include <limits>
#include <optional>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#include <io.h>
#include <fcntl.h>
#elif defined(AXIOM_NEARHUB_WEB_WORKER)
#include <emscripten.h>
#endif

#if defined(AXIOM_NEARHUB_WEB_WORKER)
EM_ASYNC_JS(int, axiom_nearhub_spool_open, (), {
    try { await globalThis.__axiomNearHubSpool.open(); return 1; } catch (_) { return 0; }
});
EM_ASYNC_JS(int, axiom_nearhub_spool_put, (size_t offset, const uint8_t* data, size_t size), {
    try { await globalThis.__axiomNearHubSpool.put(offset, HEAPU8.slice(data, data + size)); return 1; }
    catch (_) { return 0; }
});
EM_ASYNC_JS(int, axiom_nearhub_spool_get, (size_t offset, uint8_t* data, size_t size), {
    try { const bytes = await globalThis.__axiomNearHubSpool.get(offset);
          if (!bytes || bytes.length !== size) return 0; HEAPU8.set(bytes, data); return 1; }
    catch (_) { return 0; }
});
EM_ASYNC_JS(int, axiom_nearhub_spool_close, (), {
    try { await globalThis.__axiomNearHubSpool.close(); return 1; } catch (_) { return 0; }
});
EM_JS(void, axiom_nearhub_progress, (size_t rows), {
    globalThis.postMessage({event: 'progress', processed: rows});
});
#endif

namespace canvas::sdk::nearhub {
namespace {
using J = nlohmann::json;
constexpr std::array<std::uint32_t, 20> kColors{0x000000, 0x888888, 0x908f8f, 0xcbcaca, 0xebe7e7,
                                                0xddb005, 0xd50303, 0xec6103, 0xe2c795, 0xe7ac51,
                                                0x5b9d3a, 0x0091fc, 0x05dfdd, 0x5be003, 0xbeeb16,
                                                0x2234bc, 0x0c06fc, 0x6640fc, 0xaa2bf8, 0xda9bb8};
constexpr std::array<std::uint32_t, 12> kNotes{0xf5f6f8,
                                               0xfff9b1,
                                               0xd5f692,
                                               0xf5d127,
                                               0x93d275,
                                               0xf26c7f,
                                               0x68c6c0,
                                               0xea95ba,
                                               0xa7ccf5,
                                               0xbe88c7,
                                               0x7b91ff,
                                               0x000000};
[[noreturn]] void reject(const char* code) {
    throw std::invalid_argument(code);
}
J parseJson(std::string_view input) {
    // Restrict nesting before invoking the parser, including JSON embedded in a color string.
    std::size_t depth = 0;
    bool quoted = false, escaped = false;
    for (char c : input) {
        if (quoted) {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
                quoted = false;
        } else if (c == '"')
            quoted = true;
        else if (c == '{' || c == '[') {
            if (++depth > 64)
                reject("JSON_DEPTH_LIMIT");
        } else if (c == '}' || c == ']') {
            if (depth == 0)
                reject("INVALID_LEGACY_PAGE");
            --depth;
        }
    }
    bool duplicate = false;
    std::vector<std::unordered_set<std::string>> keys;
    auto callback = [&](int, J::parse_event_t event, J& value) {
        if (event == J::parse_event_t::object_start)
            keys.emplace_back();
        else if (event == J::parse_event_t::key) {
            if (keys.empty() || !keys.back().insert(value.get<std::string>()).second)
                duplicate = true;
        } else if (event == J::parse_event_t::object_end) {
            if (!keys.empty())
                keys.pop_back();
        }
        return true;
    };
    J result = J::parse(input.begin(), input.end(), callback, false);
    if (duplicate)
        reject("DUPLICATE_JSON_KEY");
    return result;
}
std::int64_t integer(const J& value, std::int64_t low, std::int64_t high, const char* code) {
    if (value.is_number_unsigned()) {
        const auto n = value.get<std::uint64_t>();
        if (n > static_cast<std::uint64_t>(high))
            reject(code);
        const auto result = static_cast<std::int64_t>(n);
        if (result < low)
            reject(code);
        return result;
    }
    if (!value.is_number_integer())
        reject(code);
    const auto n = value.get<std::int64_t>();
    if (n < low || n > high)
        reject(code);
    return n;
}
double number(const J& j, const char* name, double fallback, bool required = false) {
    const auto it = j.find(name);
    if (it == j.end() || it->is_null()) {
        if (required)
            reject("MISSING_NUMBER");
        return fallback;
    }
    if (!it->is_number())
        reject("INVALID_NUMBER");
    const double v = it->get<double>();
    if (!std::isfinite(v) || std::abs(v) > 10000000.)
        reject("INVALID_NUMBER");
    return v;
}
std::string string(const J& j, const char* name, std::string fallback = {}) {
    const auto it = j.find(name);
    if (it == j.end() || it->is_null())
        return fallback;
    if (!it->is_string())
        reject("INVALID_STRING");
    return it->get<std::string>();
}
Color color(const J& d, const char* field, bool note = false) {
    auto it = d.find(field);
    if (it == d.end() || it->is_null())
        reject("MISSING_COLOR");
    if (!it->is_string())
        reject("INVALID_COLOR");
    const auto encoded = it->get<std::string>();
    if (encoded.size() > 4096)
        reject("INVALID_COLOR");
    J v = parseJson(encoded);
    if (!v.is_object() || !v.contains("placeIndex") || !v["placeIndex"].is_number_integer())
        reject("INVALID_COLOR");
    const auto i = integer(v["placeIndex"],
                           -1,
                           static_cast<std::int64_t>(note ? kNotes.size() : kColors.size()) - 1,
                           "INVALID_COLOR");
    if (i < -1 || i >= static_cast<std::int64_t>(note ? kNotes.size() : kColors.size()))
        reject("INVALID_COLOR");
    if (i < 0)
        return {};
    const auto rgb =
        note ? kNotes[static_cast<std::size_t>(i)] : kColors[static_cast<std::size_t>(i)];
    return {static_cast<double>((rgb >> 16) & 255) / 255.,
            static_cast<double>((rgb >> 8) & 255) / 255.,
            static_cast<double>(rgb & 255) / 255.,
            1,
            true};
}
std::vector<Point> points(const J& d) {
    if (!d.contains("points") || !d["points"].is_array() || d["points"].size() < 2 ||
        d["points"].size() > 4096)
        reject("INVALID_STROKE");
    std::vector<Point> out;
    out.reserve(d["points"].size());
    for (const auto& p : d["points"]) {
        if (!p.is_object())
            reject("INVALID_STROKE");
        out.push_back({number(p, "x", 0, true), number(p, "y", 0, true)});
    }
    return out;
}
Point point(const J& j) {
    if (!j.is_object())
        reject("INVALID_POINT");
    return {number(j, "x", 0, true), number(j, "y", 0, true)};
}
double distance(Point p, Point a, Point b) {
    const double dx = b.x - a.x, dy = b.y - a.y, v = dx * dx + dy * dy,
                 t = v ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / v, 0., 1.) : 0.;
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}
double cross(Point a, Point b, Point c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}
bool hit(const Element& a, const Element& b, std::size_t& budget,
         const std::atomic_bool* cancelled = nullptr) {
    const double radius = 20. + std::max(0., b.strokeWidth) / 2.;
    for (std::size_t i = 0; i < a.points.size(); ++i)
        for (std::size_t j = 0; j < b.points.size(); ++j) {
            if (++budget > 1000000)
                reject("ERASER_COMPLEXITY_LIMIT");
            if ((budget & 1023U) == 0 && cancelled && cancelled->load(std::memory_order_relaxed))
                reject("CANCELLED");
            auto shift = [](Point p, const Element& e) { return Point{p.x + e.x, p.y + e.y}; };
            const Point p = shift(a.points[i], a),
                        u = shift(a.points[std::min(i + 1, a.points.size() - 1)], a),
                        q = shift(b.points[j], b),
                        v = shift(b.points[std::min(j + 1, b.points.size() - 1)], b);
            if ((cross(p, u, q) * cross(p, u, v) < 0 && cross(q, v, p) * cross(q, v, u) < 0) ||
                std::min(
                    {distance(p, q, v), distance(u, q, v), distance(q, p, u), distance(v, p, u)}) <=
                    radius)
                return true;
        }
    return false;
}
struct Row {
    J data;
    int status = 0;
    std::string id, name;
    std::int64_t time = 0;
    bool eraser = false;
    Element value;
};
Point endpoint(const J& e,
               const std::unordered_map<std::string, const Row*>& byId,
               bool& missing,
               std::string& targetId,
               int& port) {
    if (!e.is_object() || !e.contains("target") || !e["target"].is_string())
        reject("INVALID_CONNECTOR_TARGET");
    const auto target = e["target"].get<std::string>();
    if (target.empty() || target == "none") {
        if (!e.contains("point") || e["point"].is_null()) {
            missing = true;
            return {};
        }
        return point(e["point"]);
    }
    targetId = target;
    const auto it = byId.find(target);
    if (it == byId.end() || it->second->status != 1)
        reject("MISSING_CONNECTOR_TARGET");
    const Element& shape = it->second->value;
    if (shape.kind != Kind::rectangle && shape.kind != Kind::ellipse &&
        shape.kind != Kind::diamond && shape.kind != Kind::sticky)
        reject("INVALID_CONNECTOR_TARGET");
    const auto dir = string(e, "direction");
    const auto dot = dir.rfind('.');
    const auto key = dot == std::string::npos ? dir : dir.substr(dot + 1);
    if (key == "topCenter") {
        port = 1;
        return {shape.x + shape.width / 2., shape.y};
    }
    if (key == "bottomCenter") {
        port = 3;
        return {shape.x + shape.width / 2., shape.y + shape.height};
    }
    if (key == "leftCenter") {
        port = 4;
        return {shape.x, shape.y + shape.height / 2.};
    }
    if (key == "rightCenter") {
        port = 2;
        return {shape.x + shape.width, shape.y + shape.height / 2.};
    }
    reject("UNSUPPORTED_CONNECTOR_ANCHOR");
}
} // namespace

namespace {
// Decode one independently bounded row; page-level identity, reference and
// eraser planning remains the caller's responsibility.
Row decodeRow(const J& item) {
    if (!item.is_object() || !item.contains("status") || !item["status"].is_number_integer() ||
        !item.contains("data") || !item["data"].is_object())
        reject("INVALID_LEGACY_ROW");
    Row r;
    r.status = static_cast<int>(integer(item["status"], 0, 1, "INVALID_STATUS"));
    if (r.status != 0 && r.status != 1)
        reject("INVALID_STATUS");
    r.data = item["data"];
    r.id = string(r.data, "id");
    if (r.id.empty() || r.id.size() > 512)
        reject("INVALID_IDENTITY");
    if (r.status == 0) {
        return r;
    }
    r.name = string(r.data, "name");
    const auto parent = string(r.data, "parent", "none");
    if (!parent.empty() && parent != "none")
        reject("UNSUPPORTED_PARENT");
    Element& v = r.value;
    v.sourceId = r.id;
    v.opacity = number(r.data, "alpha", 100.) / 100.;
    if (v.opacity < 0 || v.opacity > 1)
        reject("INVALID_OPACITY");
    v.strokeWidth = number(r.data, "lineWidth", 1.);
    if (v.strokeWidth < 0 || v.strokeWidth > 10000)
        reject("INVALID_LINE_WIDTH");
    v.text = string(r.data, "text");
    v.alignment = string(r.data, "align", "left");
    v.fontSize = number(r.data, "fontSize", 18.);
    if (!v.text.empty() && (v.fontSize <= 0 || v.fontSize > 10000))
        reject("INVALID_FONT_SIZE");
    v.zIndex = r.data.contains("zIndex")
                   ? integer(r.data["zIndex"], -10000000, 10000000, "INVALID_ZINDEX")
                   : 0;
    if (r.name == "displayGraphics" || r.name == "displayStickyNote") {
        const bool note = r.name == "displayStickyNote";
        v.x = number(r.data, "x", 0, true);
        v.y = number(r.data, "y", 0, true);
        v.width = number(r.data, "width", 0, true);
        v.height = number(r.data, "height", 0, true);
        if (v.width <= 0 || v.height <= 0)
            reject("INVALID_GEOMETRY");
        if (note)
            v.kind = Kind::sticky;
        else {
            if (!r.data.contains("item") || !r.data["item"].is_object() ||
                !r.data["item"].contains("id") || !r.data["item"]["id"].is_number_integer())
                reject("UNSUPPORTED_SHAPE");
            const auto shape = integer(r.data["item"]["id"], 0, 6, "UNSUPPORTED_SHAPE");
            if (shape == 0)
                v.kind = Kind::rectangle;
            else if (shape == 2)
                v.kind = Kind::ellipse;
            else if (shape == 6)
                v.kind = Kind::diamond;
            else
                reject("UNSUPPORTED_SHAPE");
        }
        v.fill = color(r.data, "bgColor", note);
        v.stroke = color(r.data, "lineColor");
        if (!v.text.empty())
            v.textColor = color(r.data, "fontColor");
    } else if (r.name == "displayLine") {
        v.kind = Kind::stroke;
        v.x = number(r.data, "x", 0, true);
        v.y = number(r.data, "y", 0, true);
        v.points = points(r.data);
        if (!r.data.contains("createTime") || !r.data["createTime"].is_number_integer())
            reject("AMBIGUOUS_STROKE_ORDER");
        r.time = integer(r.data["createTime"],
                         std::numeric_limits<std::int64_t>::min(),
                         std::numeric_limits<std::int64_t>::max(),
                         "INVALID_TIME");
        if (r.data.contains("isEraser") && !r.data["isEraser"].is_boolean())
            reject("INVALID_ERASER_FLAG");
        r.eraser = r.data.value("isEraser", false);
        if (!r.eraser)
            v.stroke = color(r.data, "lineColor");
    } else if (r.name == "displayLink") {
        v.kind = Kind::connector;
        v.stroke = color(r.data, "lineColor");
        if (!v.text.empty())
            v.textColor = color(r.data, "fontColor");
    } else
        reject("UNSUPPORTED_ELEMENT");
    return r;
 }
} // namespace

namespace {
void decodeLinkStyle(const J& data, Element& value) {
    value.routing =
        data.contains("linkStyle")
            ? static_cast<int>(integer(data["linkStyle"], 0, 2, "INVALID_ROUTING"))
            : 1;
    if (value.routing < 0 || value.routing > 2)
        reject("INVALID_ROUTING");
    if (data.contains("arrowStyle")) {
        const auto& a = data["arrowStyle"];
        if (!a.is_array() || a.size() != 2 || !a[0].is_string() || !a[1].is_string())
            reject("INVALID_ARROW");
        if ((a[0] != "none" && a[0] != "triangle") ||
            (a[1] != "none" && a[1] != "triangle"))
            reject("UNSUPPORTED_ARROW");
        value.startArrow = a[0] == "triangle";
        value.endArrow = a[1] == "triangle";
    }
}
} // namespace

struct IncrementalScan::Impl {
    struct EndpointRef {
        std::string target;
        bool missing = false;
    };
    struct LinkRef { EndpointRef start, end; std::string styleError; };
    struct Identity {
        std::uint8_t kind = 0, seen = 0;
        std::int64_t zIndex = 0;
        std::uint64_t sourceOrdinal = 0;
        std::array<std::uint8_t, 32> digest{};
        double x = 0, y = 0, width = 0, height = 0;
    };
    bool failed = false, finished = false, replayActive = false;
    std::uint8_t replayPass = 0;
    std::size_t replayRows = 0;
    std::optional<std::int64_t> replayZ;
    std::optional<std::uint64_t> replayOrdinal;
    std::optional<bool> explicitOrdinals;
    std::unordered_set<std::uint64_t> ordinals;
    std::size_t rows = 0, active = 0, strokeCount = 0, eraserCount = 0;
    std::size_t strokePoints = 0, currentEraserPoints = 0, hitBudget = 0;
    std::size_t inputBytes = 0, identityBytes = 0, linkRefBytes = 0;
    std::optional<std::int64_t> previousStrokeTime;
    // 0 = inactive, 1 = valid attachment target, 2 = other active kind.
    std::unordered_map<std::string, Identity> identities;
    std::unordered_set<std::string> erased;
    std::vector<Row> strokes, currentErasers;
    std::vector<LinkRef> links;
};
IncrementalScan::IncrementalScan() : impl_(std::make_unique<Impl>()) {}
IncrementalScan::~IncrementalScan() = default;
void IncrementalScan::append(std::string_view input) {
    if (!impl_) reject("SCAN_NOT_ACTIVE");
    auto& state = *impl_;
    if (state.failed || state.finished) reject("SCAN_NOT_ACTIVE");
    try {
        if (input.empty() || input.size() > 262144) reject("BATCH_SIZE_LIMIT");
        if (input.size() > 33554432 - state.inputBytes) reject("SCAN_INPUT_LIMIT");
        state.inputBytes += input.size();
        const J root = parseJson(input);
        if (!root.is_object() || !root.contains("version") || !root["version"].is_number_integer() ||
            root["version"] != 1 || !root.contains("rows") || !root["rows"].is_array() || root["rows"].empty() ||
            root["rows"].size() > 256) reject("INVALID_LEGACY_BATCH");
        for (const auto& item : root["rows"]) {
            if (state.rows == 100000) reject("PAGE_ROW_LIMIT");
            auto row = decodeRow(item);
            if (row.id.size() > 16777216 - state.identityBytes) reject("SCAN_IDENTITY_LIMIT");
            state.identityBytes += row.id.size();
            const bool target = row.status != 0 &&
                (row.value.kind == Kind::rectangle || row.value.kind == Kind::ellipse ||
                 row.value.kind == Kind::diamond || row.value.kind == Kind::sticky);
            const std::uint8_t identityKind = row.status == 0 ? 0 : target ? 1 : 2;
            const auto canonical = item.dump();
            const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(canonical.data()), canonical.size());
            const auto digest = semantic::internal::sha256(bytes);
            const bool hasOrdinal = item.contains("sourceOrdinal");
            if (state.explicitOrdinals && *state.explicitOrdinals != hasOrdinal) reject("MIXED_SOURCE_ORDINALS");
            state.explicitOrdinals = hasOrdinal;
            std::uint64_t ordinal = state.rows;
            if (hasOrdinal) {
                if (!item["sourceOrdinal"].is_string()) reject("INVALID_SOURCE_ORDINAL");
                const auto& text = item["sourceOrdinal"].get_ref<const std::string&>();
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), ordinal);
                if (text.empty() || text.size() > 20 || parsed.ec != std::errc{} ||
                    parsed.ptr != text.data() + text.size() || !state.ordinals.insert(ordinal).second)
                    reject("INVALID_SOURCE_ORDINAL");
            }
            const Impl::Identity identity{identityKind, 0, row.value.zIndex, ordinal, digest,
                                          row.value.x, row.value.y, row.value.width, row.value.height};
            if (!state.identities.emplace(row.id, identity).second) reject("INVALID_IDENTITY");
            ++state.rows;
            if (row.status == 0) continue;
            ++state.active;
            if (row.value.kind == Kind::connector) {
                const auto readEndpoint = [&](const J& value) -> Impl::EndpointRef {
                    if (!value.is_object() || !value.contains("target") || !value["target"].is_string())
                        reject("INVALID_CONNECTOR_TARGET");
                    auto target = value["target"].get<std::string>();
                    if (target.size() > 512) reject("INVALID_CONNECTOR_TARGET");
                    if (target.empty() || target == "none") {
                        if (!value.contains("point") || value["point"].is_null()) return {{}, true};
                        (void)point(value["point"]);
                        return {};
                    }
                    const auto direction = string(value, "direction");
                    const auto dot = direction.rfind('.');
                    const auto key = dot == std::string::npos ? direction : direction.substr(dot + 1);
                    if (key != "topCenter" && key != "bottomCenter" &&
                        key != "leftCenter" && key != "rightCenter") reject("UNSUPPORTED_CONNECTOR_ANCHOR");
                    return {std::move(target), false};
                };
                if (!row.data.contains("from") || !row.data.contains("to")) reject("INVALID_CONNECTOR");
                auto start = readEndpoint(row.data["from"]), end = readEndpoint(row.data["to"]);
                const auto referenceBytes = start.target.size() + end.target.size();
                if (referenceBytes > 8388608 - state.linkRefBytes) reject("SCAN_LINK_LIMIT");
                state.linkRefBytes += referenceBytes;
                std::string styleError;
                if (!start.missing && !end.missing) {
                    try { decodeLinkStyle(row.data, row.value); }
                    catch (const std::invalid_argument& error) { styleError = error.what(); }
                }
                state.links.push_back({std::move(start), std::move(end), std::move(styleError)});
            }
            if (row.value.kind != Kind::stroke) continue;
            if (state.previousStrokeTime && row.time < *state.previousStrokeTime)
                reject("OUT_OF_ORDER_STROKES");
            if (!state.previousStrokeTime || row.time != *state.previousStrokeTime) {
                state.currentErasers.clear();
                state.currentEraserPoints = 0;
                state.previousStrokeTime = row.time;
            }
            const auto points = row.value.points.size();
            if (points > 1000000 - state.strokePoints - state.currentEraserPoints)
                reject("SCAN_POINT_LIMIT");
            // Discard source JSON and unused text; retain only bounded stroke
            // geometry and identity needed for the whole-stroke erase rule.
            row.data = nullptr;
            row.value.text.clear();
            row.value.sourceId.clear();
            if (row.eraser) {
                ++state.eraserCount;
                for (const auto& old : state.strokes) {
                    if (++state.hitBudget > 1000000) reject("ERASER_COMPLEXITY_LIMIT");
                    if (old.time == row.time && hit(row.value, old.value, state.hitBudget))
                        reject("AMBIGUOUS_STROKE_ORDER");
                    if (!state.erased.contains(old.id) && hit(row.value, old.value, state.hitBudget))
                        state.erased.insert(old.id);
                }
                state.currentEraserPoints += points;
                state.currentErasers.push_back(std::move(row));
            } else {
                ++state.strokeCount;
                for (const auto& eraser : state.currentErasers)
                    if (hit(eraser.value, row.value, state.hitBudget))
                        reject("AMBIGUOUS_STROKE_ORDER");
                state.strokePoints += points;
                state.strokes.push_back(std::move(row));
            }
        }
    } catch (...) {
        state.failed = true;
        throw;
    }
}
ScanSummary IncrementalScan::finish() {
    if (!impl_) reject("SCAN_NOT_ACTIVE");
    auto& state = *impl_;
    if (state.failed || state.finished) reject("SCAN_NOT_ACTIVE");
    try {
        // One-shot planning charges one comparison against every stroke/eraser
        // record for each eraser before checking geometry. Account for the
        // same bounded work after the chronological scan knows the final count.
        const auto lines = state.strokeCount + state.eraserCount;
        if (lines && state.eraserCount > (1000000 - state.hitBudget) / lines)
            reject("ERASER_COMPLEXITY_LIMIT");
        state.hitBudget += lines * state.eraserCount;
        std::size_t missing = 0;
        for (const auto& link : state.links) {
            for (const auto* side : {&link.start, &link.end}) {
                if (side->target.empty()) continue;
                const auto found = state.identities.find(side->target);
                if (found == state.identities.end() || found->second.kind == 0) reject("MISSING_CONNECTOR_TARGET");
                if (found->second.kind != 1) reject("INVALID_CONNECTOR_TARGET");
            }
            if (link.start.missing || link.end.missing) ++missing;
            else if (!link.styleError.empty()) reject(link.styleError.c_str());
        }
        state.finished = true;
        ScanSummary result{state.rows, state.active, state.strokeCount, state.eraserCount, missing, {}};
        result.erasedIds.assign(state.erased.begin(), state.erased.end());
        std::sort(result.erasedIds.begin(), result.erasedIds.end());
        return result;
    } catch (...) {
        state.failed = true;
        throw;
    }
}

std::size_t IncrementalScan::scannedRows() const noexcept { return impl_ ? impl_->rows : 0; }
std::size_t IncrementalScan::replayedRows() const noexcept { return impl_ ? impl_->replayRows : 0; }
bool IncrementalScan::hasExplicitOrdinals() const noexcept {
    return impl_ && impl_->explicitOrdinals.value_or(false);
}
void IncrementalScan::beginReplay() {
    if (!impl_ || impl_->failed || !impl_->finished || impl_->replayActive || impl_->replayPass == 4)
        reject("SCAN_NOT_READY");
    impl_->replayActive = true;
    impl_->replayRows = 0;
    impl_->replayZ.reset();
    impl_->replayOrdinal.reset();
}
Plan IncrementalScan::verifyReplay(std::string_view input) {
    if (!impl_ || impl_->failed || !impl_->replayActive) reject("REPLAY_NOT_ACTIVE");
    auto& state = *impl_;
    Plan result;
    try {
        if (input.empty() || input.size() > 262144) reject("BATCH_SIZE_LIMIT");
        const auto root = parseJson(input);
        if (!root.is_object() || !root.contains("version") || !root["version"].is_number_integer() ||
            root["version"] != 1 || !root.contains("rows") || !root["rows"].is_array() ||
            root["rows"].empty() || root["rows"].size() > 256) reject("INVALID_LEGACY_BATCH");
        for (const auto& item : root["rows"]) {
            auto row = decodeRow(item);
            auto found = state.identities.find(row.id);
            if (found == state.identities.end()) reject("REPLAY_UNKNOWN_ID");
            const auto bit = static_cast<std::uint8_t>(1U << state.replayPass);
            if ((found->second.seen & bit) != 0) reject("REPLAY_DUPLICATE_ID");
            const auto canonical = item.dump();
            const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(canonical.data()), canonical.size());
            if (semantic::internal::sha256(bytes) != found->second.digest) reject("REPLAY_CONTENT_CHANGED");
            if (state.replayZ && (row.value.zIndex < *state.replayZ ||
                (row.value.zIndex == *state.replayZ && state.replayOrdinal &&
                 found->second.sourceOrdinal < *state.replayOrdinal))) reject("REPLAY_ZINDEX_ORDER");
            state.replayZ = row.value.zIndex;
            state.replayOrdinal = found->second.sourceOrdinal;
            found->second.seen |= bit;
            ++state.replayRows;
            if (row.status == 0) {
                if (state.replayPass == 0) result.skipped.push_back({row.id, "inactive"});
                continue;
            }
            if (row.eraser) {
                if (state.replayPass == 0) result.skipped.push_back({row.id, "eraser-applied"});
                continue;
            }
            if (state.erased.contains(row.id)) {
                if (state.replayPass == 0) result.skipped.push_back({row.id, "erased-stroke"});
                continue;
            }
            if (row.value.kind == Kind::connector && (state.replayPass == 1 || state.replayPass == 2)) {
                bool missing = false;
                const auto resolve = [&](const J& e, std::string& target, int& port) {
                    const auto id = e.at("target").get<std::string>();
                    std::unordered_map<std::string, const Row*> lookup;
                    Row targetRow;
                    if (!id.empty() && id != "none") {
                        const auto foundTarget = state.identities.find(id);
                        if (foundTarget == state.identities.end() || foundTarget->second.kind != 1)
                            reject("MISSING_CONNECTOR_TARGET");
                        const auto& identity = foundTarget->second;
                        targetRow.status = 1;
                        targetRow.value.kind = Kind::rectangle;
                        targetRow.value.x = identity.x; targetRow.value.y = identity.y;
                        targetRow.value.width = identity.width; targetRow.value.height = identity.height;
                        lookup.emplace(id, &targetRow);
                    }
                    return endpoint(e, lookup, missing, target, port);
                };
                row.value.start = resolve(row.data.at("from"), row.value.startTarget, row.value.startPort);
                row.value.end = resolve(row.data.at("to"), row.value.endTarget, row.value.endPort);
                if (missing) {
                    if (state.replayPass == 1) result.skipped.push_back({row.id, "missing-free-endpoint"});
                    continue;
                }
                decodeLinkStyle(row.data, row.value);
            }
            const bool body = row.value.kind != Kind::connector && row.value.kind != Kind::stroke;
            const bool include = (state.replayPass == 0 && body) ||
                (state.replayPass == 1 && row.value.kind == Kind::connector) ||
                (state.replayPass == 2 && row.value.kind != Kind::stroke && !row.value.text.empty()) ||
                (state.replayPass == 3 && row.value.kind == Kind::stroke);
            if (include) {
                if (state.replayPass == 0 && row.value.kind == Kind::sticky && row.value.width != row.value.height &&
                    std::find(result.degradations.begin(), result.degradations.end(), "non-square-sticky-approximated") == result.degradations.end())
                    result.degradations.push_back("non-square-sticky-approximated");
                result.elements.push_back(std::move(row.value));
            }
        }
        return result;
    } catch (...) {
        state.failed = true;
        throw;
    }
}
void IncrementalScan::finishReplay() {
    if (!impl_ || impl_->failed || !impl_->replayActive) reject("REPLAY_NOT_ACTIVE");
    auto& state = *impl_;
    if (state.replayRows != state.rows) {
        state.failed = true;
        reject("REPLAY_INCOMPLETE");
    }
    state.replayActive = false;
    ++state.replayPass;
}
void IncrementalScan::cancel() noexcept { impl_.reset(); }

namespace {
Plan planRows(std::vector<Row> rows, const std::atomic_bool* cancelled = nullptr) {
    std::unordered_set<std::string> ids;
    for (const auto& row : rows)
        if (!ids.insert(row.id).second) reject("INVALID_IDENTITY");
    std::unordered_map<std::string, const Row*> index;
    for (const auto& r : rows)
        index.emplace(r.id, &r);
    std::vector<const Row*> lines;
    for (const auto& r : rows)
        if (r.status == 1 && r.name == "displayLine")
            lines.push_back(&r);
    std::stable_sort(lines.begin(), lines.end(), [](auto a, auto b) { return a->time < b->time; });
    std::unordered_set<std::string> erased;
    std::vector<const Row*> prior;
    std::size_t budget = 0;
    for (const auto* r : lines) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (r->eraser) {
            for (const auto* other : lines) {
                if (++budget > 1000000)
                    reject("ERASER_COMPLEXITY_LIMIT");
                if (!other->eraser && other->time == r->time && hit(r->value, other->value, budget, cancelled))
                    reject("AMBIGUOUS_STROKE_ORDER");
            }
            for (const auto* other : prior) {
                if (++budget > 1000000)
                    reject("ERASER_COMPLEXITY_LIMIT");
                if (!erased.contains(other->id) && hit(r->value, other->value, budget, cancelled))
                    erased.insert(other->id);
            }
        } else
            prior.push_back(r);
    }
    Plan plan;
    plan.degradations = {"vector-strokes",
                         "separate-text",
                         "connectors-rendered-after-objects",
                         "estimated-eraser-radius"};
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.value.zIndex < b.value.zIndex;
    });
    // Sorting invalidates pointers; rebuild target lookup before linking.
    index.clear();
    for (const auto& r : rows)
        index.emplace(r.id, &r);
    for (auto& r : rows) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (r.status == 0) {
            plan.skipped.push_back({r.id, "inactive"});
            continue;
        }
        if (r.eraser) {
            plan.skipped.push_back({r.id, "eraser-applied"});
            continue;
        }
        if (erased.contains(r.id)) {
            plan.skipped.push_back({r.id, "erased-stroke"});
            continue;
        }
        if (r.name == "displayLink") {
            bool missing = false;
            if (!r.data.contains("from") || !r.data.contains("to"))
                reject("INVALID_CONNECTOR");
            r.value.start =
                endpoint(r.data["from"], index, missing, r.value.startTarget, r.value.startPort);
            r.value.end =
                endpoint(r.data["to"], index, missing, r.value.endTarget, r.value.endPort);
            if (missing) {
                plan.skipped.push_back({r.id, "missing-free-endpoint"});
                continue;
            }
            decodeLinkStyle(r.data, r.value);
        }
        if (r.value.kind == Kind::sticky && r.value.width != r.value.height &&
            std::find(plan.degradations.begin(),
                      plan.degradations.end(),
                      "non-square-sticky-approximated") == plan.degradations.end())
            plan.degradations.push_back("non-square-sticky-approximated");
        plan.elements.push_back(std::move(r.value));
    }
    return plan;
}
} // namespace

Plan planPage(std::string_view input, const std::atomic_bool* cancelled) {
    if (input.empty() || input.size() > 8388608) reject("INVALID_INPUT_SIZE");
    J root = parseJson(input);
    if (!root.is_object() || !root.contains("version") || !root["version"].is_number_integer() ||
        root["version"] != 1 || !root.contains("rows") || !root["rows"].is_array() ||
        root["rows"].size() > 10000) reject("INVALID_LEGACY_PAGE");
    std::vector<Row> rows;
    rows.reserve(root["rows"].size());
    for (const auto& item : root["rows"]) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        rows.push_back(decodeRow(item));
    }
    return planRows(std::move(rows), cancelled);
}

namespace {
// Locate complete row values without building an entire-page DOM. A row is
// individually bounded before parsing; the host supplies this source once.
// A malformed or unsupported root poisons the isolated import before commit.
template<class Consume> void forEachLegacyRow(std::string_view source, Consume consume) {
    std::size_t i = 0;
    const auto space = [&] { while (i < source.size() && (source[i] == ' ' || source[i] == '\n' ||
                                               source[i] == '\r' || source[i] == '\t')) ++i; };
    const auto expect = [&](char c) { space(); if (i == source.size() || source[i++] != c) reject("INVALID_LEGACY_PAGE"); };
    const auto quoted = [&] {
        if (i == source.size() || source[i] != '"') reject("INVALID_LEGACY_PAGE");
        const auto start = i++;
        bool escape = false;
        while (i < source.size()) {
            const char c = source[i++];
            if (i - start > 1024) reject("INVALID_LEGACY_PAGE");
            if (escape) escape = false;
            else if (c == '\\') escape = true;
            else if (c == '"') return source.substr(start, i - start);
        }
        reject("INVALID_LEGACY_PAGE");
    };
    const auto rowValue = [&] {
        space();
        if (i == source.size() || source[i] != '{') reject("INVALID_LEGACY_ROW");
        const auto start = i;
        std::array<char, 62> stack{};
        std::size_t depth = 0;
        bool inString = false, escape = false;
        while (i < source.size()) {
            const char c = source[i++];
            if (i - start > 2 * 1024 * 1024) reject("ROW_SIZE_LIMIT");
            if (inString) {
                if (escape) escape = false;
                else if (c == '\\') escape = true;
                else if (c == '"') inString = false;
            } else if (c == '"') inString = true;
            else if (c == '{' || c == '[') {
                if (depth == stack.size()) reject("JSON_DEPTH_LIMIT");
                stack[depth++] = c == '{' ? '}' : ']';
            } else if (c == '}' || c == ']') {
                if (!depth || stack[--depth] != c) reject("INVALID_LEGACY_PAGE");
                if (!depth) return source.substr(start, i - start);
            }
        }
        reject("INVALID_LEGACY_PAGE");
    };
    bool version = false, rows = false;
    expect('{'); space();
    if (i < source.size() && source[i] == '}') reject("INVALID_LEGACY_PAGE");
    for (;;) {
        space();
        const auto rawKey = quoted();
        const J parsedKey = parseJson(rawKey);
        if (!parsedKey.is_string()) reject("INVALID_LEGACY_PAGE");
        const auto key = parsedKey.get<std::string>();
        expect(':'); space();
        if (key == "version") {
            if (version) reject("DUPLICATE_JSON_KEY");
            version = true;
            const auto start = i;
            while (i < source.size() && source[i] != ',' && source[i] != '}' && source[i] != ' ' &&
                   source[i] != '\n' && source[i] != '\r' && source[i] != '\t') {
                if (++i - start > 128) reject("INVALID_LEGACY_PAGE");
            }
            const auto value = parseJson(source.substr(start, i - start));
            if (!value.is_number_integer() || value != 1) reject("INVALID_LEGACY_PAGE");
        } else if (key == "rows") {
            if (rows) reject("DUPLICATE_JSON_KEY");
            rows = true; expect('['); space();
            if (i < source.size() && source[i] == ']') ++i;
            else for (;;) {
                const auto input = rowValue();
                const auto row = parseJson(input);
                if (!row.is_object()) reject("INVALID_LEGACY_ROW");
                consume(row);
                space();
                if (i < source.size() && source[i] == ']') { ++i; break; }
                expect(',');
            }
        } else reject("UNSUPPORTED_LEGACY_PAGE_FIELD");
        space();
        if (i < source.size() && source[i] == '}') { ++i; break; }
        expect(',');
    }
    space();
    if (i != source.size() || !version || !rows) reject("INVALID_LEGACY_PAGE");
}
} // namespace

struct SingleInput::Impl {
    bool failed = false, finished = false;
    std::size_t inputBytes = 0, retainedBytes = 0, pointCount = 0;
    std::vector<Row> rows;
    std::unordered_set<std::string> ids;
};
SingleInput::SingleInput() : impl_(std::make_unique<Impl>()) {}
SingleInput::~SingleInput() = default;
void SingleInput::append(std::string_view input) {
    if (!impl_ || impl_->failed || impl_->finished) reject("IMPORT_NOT_ACTIVE");
    auto& state = *impl_;
    try {
        if (input.empty() || input.size() > 128 * 1024 * 1024 - state.inputBytes) reject("INPUT_LIMIT");
        state.inputBytes += input.size();
        forEachLegacyRow(input, [&](const J& item) {
            if (state.rows.size() >= 100000) reject("PAGE_ROW_LIMIT");
            auto row = decodeRow(item);
            if (!state.ids.insert(row.id).second) reject("INVALID_IDENTITY");
            if (row.value.points.size() > 1000000 - state.pointCount) reject("POINT_LIMIT");
            state.pointCount += row.value.points.size();
            if (row.status == 1 && row.value.kind == Kind::connector) {
                J compact = J::object();
                for (const auto* key : {"from", "to", "linkStyle", "arrowStyle"})
                    if (row.data.contains(key)) compact[key] = row.data[key];
                row.data = std::move(compact);
            } else row.data = nullptr;
            const auto charge = sizeof(Row) + row.id.size() * 2 + row.name.size() +
                row.value.sourceId.size() + row.value.text.size() + row.value.alignment.size() +
                row.value.points.size() * sizeof(Point) + row.data.dump().size() * 4 + 256;
            if (charge > 33554432 - state.retainedBytes) reject("MEMORY_LIMIT");
            state.retainedBytes += charge;
            state.rows.push_back(std::move(row));
        });
    } catch (...) { state.failed = true; throw; }
}
Plan SingleInput::finish(const std::atomic_bool* cancelled) {
    if (!impl_ || impl_->failed || impl_->finished) reject("IMPORT_NOT_ACTIVE");
    try {
        impl_->finished = true;
        return planRows(std::move(impl_->rows), cancelled);
    } catch (...) { impl_->failed = true; throw; }
}
void SingleInput::cancel() noexcept { impl_.reset(); }
std::size_t SingleInput::rows() const noexcept { return impl_ ? impl_->rows.size() : 0; }
std::size_t SingleInput::inputBytes() const noexcept { return impl_ ? impl_->inputBytes : 0; }

#if !defined(__EMSCRIPTEN__) || defined(AXIOM_NEARHUB_WEB_WORKER)
namespace {
// Stateful transport parser: fragments may end in the middle of a UTF-8
// sequence, quoted string, number, or row. Only a single bounded row is ever
// materialized; the source owner is not asked to replay any fragment.
class LegacySourceStream final {
  public:
    template<class Consume> void feed(std::string_view input, Consume consume,
                                      const std::atomic_bool* cancelled) {
        for (std::size_t i = 0; i < input.size();) {
            if ((i & 65535U) == 0 && cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
            const char c = input[i];
            const bool ws = c == ' ' || c == '\n' || c == '\r' || c == '\t';
            switch (state_) {
            case State::start:
                if (ws) { ++i; break; }
                if (c != '{') reject("INVALID_LEGACY_PAGE");
                ++i; state_ = State::keyOrEnd; allowEnd_ = true; break;
            case State::keyOrEnd:
                if (ws) { ++i; break; }
                if (c == '}') { if (!allowEnd_ || !version_ || !rows_) reject("INVALID_LEGACY_PAGE");
                    ++i; state_ = State::done; break; }
                if (c != '"') reject("INVALID_LEGACY_PAGE");
                token_ = "\""; escape_ = false; ++i; state_ = State::key; break;
            case State::key:
                token_.push_back(c); ++i;
                if (token_.size() > 1024) reject("INVALID_LEGACY_PAGE");
                if (escape_) { escape_ = false; break; }
                if (c == '\\') { escape_ = true; break; }
                if (c == '"') {
                    const J key = parseJson(token_);
                    if (!key.is_string()) reject("INVALID_LEGACY_PAGE");
                    key_ = key.get<std::string>();
                    if (key_ == "version") { if (version_) reject("DUPLICATE_JSON_KEY"); }
                    else if (key_ == "rows") { if (rows_) reject("DUPLICATE_JSON_KEY"); }
                    else reject("UNSUPPORTED_LEGACY_PAGE_FIELD");
                    token_.clear(); state_ = State::colon;
                }
                break;
            case State::colon:
                if (ws) { ++i; break; }
                if (c != ':') reject("INVALID_LEGACY_PAGE");
                ++i; state_ = key_ == "rows" ? State::rowsStart : State::version; break;
            case State::version:
                if (token_.empty() && ws) { ++i; break; }
                if (ws || c == ',' || c == '}') {
                    const J value = parseJson(token_);
                    if (!value.is_number_integer() || value != 1) reject("INVALID_LEGACY_PAGE");
                    version_ = true; token_.clear(); state_ = State::objectAfter; break;
                }
                token_.push_back(c); ++i;
                if (token_.size() > 128) reject("INVALID_LEGACY_PAGE");
                break;
            case State::rowsStart:
                if (ws) { ++i; break; }
                if (c != '[') reject("INVALID_LEGACY_PAGE");
                ++i; rows_ = true; allowEnd_ = true; state_ = State::rowOrEnd; break;
            case State::rowOrEnd:
                if (ws) { ++i; break; }
                if (c == ']') { if (!allowEnd_) reject("INVALID_LEGACY_PAGE");
                    ++i; state_ = State::objectAfter; break; }
                if (c != '{') reject("INVALID_LEGACY_ROW");
                row_.clear(); depth_ = 0; inString_ = false; escape_ = false; state_ = State::row; break;
            case State::row:
                row_.push_back(c); ++i;
                if (row_.size() > 2 * 1024 * 1024) reject("ROW_SIZE_LIMIT");
                if (inString_) {
                    if (escape_) escape_ = false;
                    else if (c == '\\') escape_ = true;
                    else if (c == '"') inString_ = false;
                } else if (c == '"') inString_ = true;
                else if (c == '{' || c == '[') {
                    if (depth_ == stack_.size()) reject("JSON_DEPTH_LIMIT");
                    stack_[depth_++] = c == '{' ? '}' : ']';
                } else if (c == '}' || c == ']') {
                    if (!depth_ || stack_[--depth_] != c) reject("INVALID_LEGACY_PAGE");
                    if (!depth_) {
                        const J row = parseJson(row_);
                        if (!row.is_object()) reject("INVALID_LEGACY_ROW");
                        consume(row); row_.clear(); state_ = State::rowAfter;
                    }
                }
                break;
            case State::rowAfter:
                if (ws) { ++i; break; }
                if (c == ']') { ++i; state_ = State::objectAfter; break; }
                if (c != ',') reject("INVALID_LEGACY_PAGE");
                ++i; allowEnd_ = false; state_ = State::rowOrEnd; break;
            case State::objectAfter:
                if (ws) { ++i; break; }
                if (c == '}') { if (!version_ || !rows_) reject("INVALID_LEGACY_PAGE");
                    ++i; state_ = State::done; break; }
                if (c != ',') reject("INVALID_LEGACY_PAGE");
                ++i; allowEnd_ = false; state_ = State::keyOrEnd; break;
            case State::done:
                if (!ws) reject("INVALID_LEGACY_PAGE");
                ++i; break;
            }
        }
    }
    void finish() const { if (state_ != State::done || !version_ || !rows_) reject("INVALID_LEGACY_PAGE"); }
  private:
    enum class State { start, keyOrEnd, key, colon, version, rowsStart, rowOrEnd, row, rowAfter, objectAfter, done };
    State state_ = State::start;
    bool version_ = false, rows_ = false, allowEnd_ = false, inString_ = false, escape_ = false;
    std::string token_, key_, row_;
    std::array<char, 62> stack_{};
    std::size_t depth_ = 0;
};
// Only the decoded variable-size payload goes into the spool. Its small
// metadata index is separately charged and capped below. tmpfile() is used
// only when its descriptor can be verified as private and already unlinked;
// closing the descriptor (including process exit) therefore removes it.
class PrivateSpool final {
  public:
    PrivateSpool(std::size_t memoryLimit, std::size_t quota, std::string root)
        : memoryLimit_(memoryLimit), quota_(quota), root_(std::move(root)) {
        if (!memoryLimit || memoryLimit > 4 * 1024 * 1024 || !quota ||
            quota > 128 * 1024 * 1024 || memoryLimit > quota) reject("INVALID_STORAGE_LIMIT");
    }
    ~PrivateSpool() {
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        if (webOpen_) (void)axiom_nearhub_spool_close();
#else
        if (file_) std::fclose(file_);
#endif
    }
    void close() {
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        if (webOpen_) {
            const bool ok = axiom_nearhub_spool_close() != 0;
            webOpen_ = false;
            if (!ok) reject("STORAGE_CLEANUP_FAILED");
        }
#else
        if (file_) {
            auto* handle = file_; file_ = nullptr;
            if (std::fclose(handle) != 0) reject("STORAGE_IO_ERROR");
        }
#endif
    }
    std::size_t append(const std::vector<std::uint8_t>& bytes) {
        if (bytes.size() > kRecordLimit || bytes.size() > quota_ - size_) reject("STORAGE_QUOTA");
        const auto offset = size_;
        if (!spilled() && size_ + bytes.size() > memoryLimit_) open();
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        if (webOpen_) {
            if (!axiom_nearhub_spool_put(offset, bytes.data(), bytes.size())) reject("STORAGE_IO_ERROR");
        } else memory_.insert(memory_.end(), bytes.begin(), bytes.end());
#else
        if (file_) {
            if (std::fseek(file_, 0, SEEK_END) != 0 ||
                (!bytes.empty() && std::fwrite(bytes.data(), 1, bytes.size(), file_) != bytes.size()))
                reject("STORAGE_IO_ERROR");
        } else memory_.insert(memory_.end(), bytes.begin(), bytes.end());
#endif
        size_ += bytes.size();
        return offset;
    }
    std::vector<std::uint8_t> read(std::size_t offset, std::size_t length) {
        if (offset > size_ || length > size_ - offset || length > kRecordLimit)
            reject("STORAGE_IO_ERROR");
        std::vector<std::uint8_t> result(length);
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        if (webOpen_ && offset >= memory_.size()) {
            if (!axiom_nearhub_spool_get(offset, result.data(), length)) reject("STORAGE_IO_ERROR");
        } else if (offset + length <= memory_.size())
            std::copy_n(memory_.begin() + static_cast<std::ptrdiff_t>(offset), length, result.begin());
        else reject("STORAGE_IO_ERROR");
#else
        if (file_) {
            if (std::fseek(file_, static_cast<long>(offset), SEEK_SET) != 0 ||
                (length && std::fread(result.data(), 1, length, file_) != length))
                reject("STORAGE_IO_ERROR");
        } else std::copy_n(memory_.begin() + static_cast<std::ptrdiff_t>(offset), length, result.begin());
#endif
        return result;
    }
    bool spilled() const noexcept {
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        return webOpen_;
#else
        return file_ != nullptr;
#endif
    }
  private:
    void open() {
#if defined(AXIOM_NEARHUB_WEB_WORKER)
        (void)root_;
        if (!axiom_nearhub_spool_open()) reject("STORAGE_UNAVAILABLE");
        webOpen_ = true;
#elif defined(_WIN32)
        // A private DACL and delete-on-close handle prevent a named Windows
        // file surviving process exit. Refuse remote temporary directories.
        wchar_t directory[MAX_PATH + 1]{};
        const DWORD length = GetTempPathW(MAX_PATH, directory);
        if (length < 3 || length >= MAX_PATH || directory[1] != L':' ||
            (directory[2] != L'\\' && directory[2] != L'/')) reject("STORAGE_UNAVAILABLE");
        const wchar_t root[] = {directory[0], L':', L'\\', L'\0'};
        if (GetDriveTypeW(root) == DRIVE_REMOTE || GetDriveTypeW(root) == DRIVE_NO_ROOT_DIR)
            reject("STORAGE_UNAVAILABLE");
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;;GA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr)) reject("STORAGE_UNAVAILABLE");
        SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
        static std::atomic_uint64_t sequence{0};
        HANDLE handle = INVALID_HANDLE_VALUE;
        for (unsigned i = 0; i < 128 && handle == INVALID_HANDLE_VALUE; ++i) {
            wchar_t name[MAX_PATH + 64]{};
            const auto serial = sequence.fetch_add(1, std::memory_order_relaxed);
            if (swprintf_s(name, L"%lsaxiom-import-%lu-%llu.tmp", directory,
                           static_cast<unsigned long>(GetCurrentProcessId()),
                           static_cast<unsigned long long>(serial)) < 0) break;
            handle = CreateFileW(name, GENERIC_READ | GENERIC_WRITE | DELETE, 0, &attributes,
                                 CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (handle == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) break;
        }
        LocalFree(descriptor);
        if (handle == INVALID_HANDLE_VALUE) reject("STORAGE_UNAVAILABLE");
        const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_BINARY | _O_RDWR);
        if (fd == -1) { CloseHandle(handle); reject("STORAGE_UNAVAILABLE"); }
        file_ = _fdopen(fd, "w+b");
        if (!file_) { _close(fd); reject("STORAGE_UNAVAILABLE"); }
        if (!memory_.empty() && std::fwrite(memory_.data(), 1, memory_.size(), file_) != memory_.size())
            reject("STORAGE_IO_ERROR");
        std::vector<std::uint8_t>().swap(memory_);
#else
        if (root_.empty()) file_ = std::tmpfile();
        else {
            if (root_.front() != '/' || root_.find('\0') != std::string::npos) reject("STORAGE_UNAVAILABLE");
            const int root = ::open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            if (root < 0) reject("STORAGE_UNAVAILABLE");
            struct stat parent {};
            if (fstat(root, &parent) != 0 || parent.st_uid != getuid() ||
                (mkdirat(root, "axiom-nearhub-import", 0700) != 0 && errno != EEXIST)) {
                ::close(root); reject("STORAGE_UNAVAILABLE");
            }
            const int directory = openat(root, "axiom-nearhub-import", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            ::close(root);
            struct stat own {};
            if (directory < 0 || fstat(directory, &own) != 0 || own.st_uid != getuid() ||
                (own.st_mode & 0777) != 0700) {
                if (directory >= 0) ::close(directory);
                reject("STORAGE_UNAVAILABLE");
            }
            static std::atomic_uint64_t sequence{0};
            int fd = -1;
            for (unsigned attempt = 0; attempt < 128 && fd < 0; ++attempt) {
                const auto name = std::string("import-") + std::to_string(getpid()) + "-" +
                                  std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
                fd = openat(directory, name.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
                if (fd >= 0 && unlinkat(directory, name.c_str(), 0) != 0) { ::close(fd); fd = -1; break; }
                if (fd < 0 && errno != EEXIST) break;
            }
            ::close(directory);
            if (fd < 0) reject("STORAGE_UNAVAILABLE");
            file_ = fdopen(fd, "w+b");
            if (!file_) { ::close(fd); reject("STORAGE_UNAVAILABLE"); }
        }
        if (!file_) reject("STORAGE_UNAVAILABLE");
        struct stat info {};
        if (fstat(fileno(file_), &info) != 0 || info.st_uid != getuid() ||
            (info.st_mode & 0777) != 0600 || info.st_nlink != 0) {
            std::fclose(file_); file_ = nullptr; reject("STORAGE_UNAVAILABLE");
        }
        if (!memory_.empty() && std::fwrite(memory_.data(), 1, memory_.size(), file_) != memory_.size())
            reject("STORAGE_IO_ERROR");
        std::vector<std::uint8_t>().swap(memory_);
#endif
    }
    static constexpr std::size_t kRecordLimit = 2 * 1024 * 1024;
#if defined(AXIOM_NEARHUB_WEB_WORKER)
    bool webOpen_ = false;
#else
    std::FILE* file_ = nullptr;
#endif
    std::vector<std::uint8_t> memory_;
    std::size_t size_ = 0, memoryLimit_, quota_;
    std::string root_;
};
struct PagedRow {
    Row meta;
    std::size_t offset = 0, length = 0;
    bool omit = false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
};
bool possiblyHits(const PagedRow& eraser, const PagedRow& stroke) {
    const double radius = 20. + std::max(0., stroke.meta.value.strokeWidth) / 2.;
    return eraser.minX <= stroke.maxX + radius && eraser.maxX + radius >= stroke.minX &&
           eraser.minY <= stroke.maxY + radius && eraser.maxY + radius >= stroke.minY;
}
std::vector<std::uint8_t> packPayload(Row& row) {
    J p = J::array();
    for (const auto& point : row.value.points) p.push_back(J::array({point.x, point.y}));
    J payload = {{"points", std::move(p)}, {"text", std::move(row.value.text)},
                 {"data", std::move(row.data)}};
    row.value.points.clear();
    row.value.points.shrink_to_fit();
    row.value.text.clear(); row.data = nullptr;
    return J::to_msgpack(payload);
}
Row unpackPayload(const PagedRow& stored, PrivateSpool& spool) {
    Row row = stored.meta;
    const J payload = J::from_msgpack(spool.read(stored.offset, stored.length));
    row.value.text = payload.at("text").get<std::string>();
    row.data = payload.at("data");
    for (const auto& p : payload.at("points"))
        row.value.points.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
    return row;
}
} // namespace

struct PagedInput::Impl {
    Impl(std::size_t memoryLimit, std::size_t quota, std::string root)
        : spool(memoryLimit, quota, std::move(root)) {}
    bool failed = false, prepared = false;
    std::size_t inputBytes = 0, indexBytes = 0, targetBytes = 0, points = 0, count = 0;
    std::size_t cursor = 0;
    unsigned phase = 0;
    PrivateSpool spool;
    std::vector<PagedRow> rows;
    std::vector<std::size_t> order;
    std::unordered_set<std::string> ids;
    std::unordered_set<std::string> targets;
    std::unique_ptr<LegacySourceStream> source;
    void accept(const J& item, const std::atomic_bool* cancelled, std::atomic_size_t* progress) {
            auto& s = *this;
            if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
            if (s.rows.size() >= 100000) reject("PAGE_ROW_LIMIT");
            auto row = decodeRow(item);
            if (!s.ids.insert(row.id).second) reject("INVALID_IDENTITY");
            if (row.value.points.size() > 5000000 - s.points) reject("POINT_LIMIT");
            s.points += row.value.points.size();
            if (row.status == 1 && row.value.kind == Kind::connector) {
                J compact = J::object();
                for (const auto* key : {"from", "to", "linkStyle", "arrowStyle"})
                    if (row.data.contains(key)) compact[key] = row.data[key];
                row.data = std::move(compact);
            } else row.data = nullptr;
            const auto charge = sizeof(PagedRow) + row.id.size() * 4 + row.name.size() +
                row.value.sourceId.size() + row.value.alignment.size() + 256;
            if (charge > 32 * 1024 * 1024 - s.indexBytes) reject("INDEX_LIMIT");
            s.indexBytes += charge;
            double minX = 0, minY = 0, maxX = 0, maxY = 0;
            if (!row.value.points.empty()) {
                minX = maxX = row.value.x + row.value.points.front().x;
                minY = maxY = row.value.y + row.value.points.front().y;
                for (const auto& point : row.value.points) {
                    minX = std::min(minX, row.value.x + point.x);
                    maxX = std::max(maxX, row.value.x + point.x);
                    minY = std::min(minY, row.value.y + point.y);
                    maxY = std::max(maxY, row.value.y + point.y);
                }
            }
            auto payload = packPayload(row);
            const auto offset = s.spool.append(payload);
            s.rows.push_back({std::move(row), offset, payload.size(), false, minX, minY, maxX, maxY});
            if (progress) progress->store(s.rows.size(), std::memory_order_relaxed);
#if defined(AXIOM_NEARHUB_WEB_WORKER)
            if ((s.rows.size() & 63U) == 0) axiom_nearhub_progress(s.rows.size());
#endif
    }
};
PagedInput::PagedInput(std::size_t memoryLimit, std::size_t storageQuota, std::string temporaryRoot)
    : impl_(std::make_unique<Impl>(memoryLimit, storageQuota, std::move(temporaryRoot))) {}
PagedInput::~PagedInput() = default;
void PagedInput::append(std::string_view input, const std::atomic_bool* cancelled, std::atomic_size_t* progress) {
    beginSource();
    try {
        appendSource(input, cancelled, progress); endSource();
    } catch (...) { if (impl_) impl_->failed = true; throw; }
}
void PagedInput::beginSource() {
    if (!impl_ || impl_->failed || impl_->prepared || impl_->source) reject("IMPORT_NOT_ACTIVE");
    try { impl_->source = std::make_unique<LegacySourceStream>(); }
    catch (...) { impl_->failed = true; throw; }
}
void PagedInput::appendSource(std::string_view input, const std::atomic_bool* cancelled,
                              std::atomic_size_t* progress) {
    if (!impl_ || impl_->failed || impl_->prepared || !impl_->source) reject("IMPORT_NOT_ACTIVE");
    auto& s = *impl_;
    try {
        if (input.empty() || input.size() > 128 * 1024 * 1024 - s.inputBytes) reject("INPUT_LIMIT");
        s.inputBytes += input.size();
        s.source->feed(input, [&](const J& item) { s.accept(item, cancelled, progress); }, cancelled);
    } catch (...) { s.failed = true; throw; }
}
void PagedInput::endSource() {
    if (!impl_ || impl_->failed || impl_->prepared || !impl_->source) reject("IMPORT_NOT_ACTIVE");
    try { impl_->source->finish(); impl_->source.reset(); }
    catch (...) { impl_->failed = true; throw; }
}
Plan PagedInput::prepare(const std::atomic_bool* cancelled) {
    if (!impl_ || impl_->failed || impl_->prepared || impl_->source) reject("IMPORT_NOT_ACTIVE");
    auto& s = *impl_;
    try {
        s.prepared = true;
        std::unordered_map<std::string, const Row*> index;
        std::vector<std::size_t> lines;
        for (std::size_t i = 0; i < s.rows.size(); ++i) {
            const auto& r = s.rows[i].meta;
            index.emplace(r.id, &r);
            if (r.status == 1 && r.name == "displayLine") lines.push_back(i);
        }
        std::stable_sort(lines.begin(), lines.end(), [&](auto a, auto b) {
            return s.rows[a].meta.time < s.rows[b].meta.time;
        });
        std::vector<std::size_t> prior;
        std::size_t budget = 0;
        for (const auto i : lines) {
            if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
            auto& record = s.rows[i];
            if (!record.meta.eraser) { prior.push_back(i); continue; }
            const Row eraser = unpackPayload(record, s.spool);
            for (const auto j : lines) {
                if (++budget > 1000000) reject("ERASER_COMPLEXITY_LIMIT");
                const auto& other = s.rows[j];
                if (!other.meta.eraser && other.meta.time == record.meta.time && possiblyHits(record, other) &&
                    hit(eraser.value, unpackPayload(other, s.spool).value, budget, cancelled))
                    reject("AMBIGUOUS_STROKE_ORDER");
            }
            for (const auto j : prior) {
                if (++budget > 1000000) reject("ERASER_COMPLEXITY_LIMIT");
                auto& other = s.rows[j];
                if (!other.omit && possiblyHits(record, other) &&
                    hit(eraser.value, unpackPayload(other, s.spool).value, budget, cancelled))
                    other.omit = true;
            }
        }
        Plan report;
        report.degradations = {"vector-strokes", "separate-text", "connectors-rendered-after-objects",
                               "estimated-eraser-radius"};
        s.order.reserve(s.rows.size());
        for (std::size_t i = 0; i < s.rows.size(); ++i) s.order.push_back(i);
        std::stable_sort(s.order.begin(), s.order.end(), [&](auto a, auto b) {
            return s.rows[a].meta.value.zIndex < s.rows[b].meta.value.zIndex;
        });
        for (const auto i : s.order) {
            if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
            auto& rec = s.rows[i];
            auto& r = rec.meta;
            if (r.status == 0) { rec.omit = true; report.skipped.push_back({r.id, "inactive"}); continue; }
            if (r.eraser) { rec.omit = true; report.skipped.push_back({r.id, "eraser-applied"}); continue; }
            if (rec.omit) { report.skipped.push_back({r.id, "erased-stroke"}); continue; }
            if (r.name == "displayLink") {
                Row loaded = unpackPayload(rec, s.spool);
                bool missing = false;
                if (!loaded.data.contains("from") || !loaded.data.contains("to")) reject("INVALID_CONNECTOR");
                r.value.start = endpoint(loaded.data["from"], index, missing, r.value.startTarget, r.value.startPort);
                r.value.end = endpoint(loaded.data["to"], index, missing, r.value.endTarget, r.value.endPort);
                if (missing) { rec.omit = true; report.skipped.push_back({r.id, "missing-free-endpoint"}); continue; }
                decodeLinkStyle(loaded.data, r.value);
                for (const auto* target : {&r.value.startTarget, &r.value.endTarget}) {
                    if (target->empty() || s.targets.contains(*target)) continue;
                    const auto charge = target->size() + 128;
                    if (charge > 16 * 1024 * 1024 - s.targetBytes) reject("INDEX_LIMIT");
                    s.targetBytes += charge;
                    s.targets.insert(*target);
                }
            }
            if (r.value.kind == Kind::sticky && r.value.width != r.value.height &&
                std::find(report.degradations.begin(), report.degradations.end(), "non-square-sticky-approximated") == report.degradations.end())
                report.degradations.push_back("non-square-sticky-approximated");
            ++s.count;
        }
        return report;
    } catch (...) { s.failed = true; throw; }
}
bool PagedInput::next(Plan& chunk, EmitPhase& phase, const std::atomic_bool* cancelled) {
    if (!impl_ || impl_->failed || !impl_->prepared) reject("IMPORT_NOT_ACTIVE");
    auto& s = *impl_;
    try {
        chunk = {};
        constexpr EmitPhase phases[] = {EmitPhase::bodies, EmitPhase::connectors, EmitPhase::text, EmitPhase::ink};
        while (s.phase < 4) {
            phase = phases[s.phase];
            std::size_t chunkBytes = 0;
            while (s.cursor < s.order.size() && chunk.elements.size() < 32) {
                if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
                const auto& rec = s.rows[s.order[s.cursor]];
                if (rec.omit) { ++s.cursor; continue; }
                const auto kind = rec.meta.value.kind;
                const bool eligible = (s.phase == 0 && kind != Kind::connector && kind != Kind::stroke) ||
                    (s.phase == 1 && kind == Kind::connector) ||
                    (s.phase == 2 && kind != Kind::stroke) || (s.phase == 3 && kind == Kind::stroke);
                if (!eligible) { ++s.cursor; continue; }
                if (!chunk.elements.empty() && rec.length > 512 * 1024 - std::min(chunkBytes, std::size_t{512 * 1024}))
                    break;
                ++s.cursor;
                auto row = unpackPayload(rec, s.spool);
                if (s.phase == 2 && row.value.text.empty()) continue;
                chunkBytes += rec.length;
                chunk.elements.push_back(std::move(row.value));
            }
            if (!chunk.elements.empty()) return true;
            ++s.phase; s.cursor = 0;
        }
        return false;
    } catch (...) { s.failed = true; throw; }
}
std::size_t PagedInput::rows() const noexcept { return impl_ ? impl_->rows.size() : 0; }
std::size_t PagedInput::inputBytes() const noexcept { return impl_ ? impl_->inputBytes : 0; }
bool PagedInput::spilled() const noexcept { return impl_ && impl_->spool.spilled(); }
std::size_t PagedInput::converted() const noexcept { return impl_ ? impl_->count : 0; }
std::vector<std::string> PagedInput::targetIds() const {
    if (!impl_ || !impl_->prepared || impl_->failed) reject("IMPORT_NOT_ACTIVE");
    std::vector<std::string> ids(impl_->targets.begin(), impl_->targets.end());
    std::sort(ids.begin(), ids.end());
    return ids;
}
void PagedInput::closeStorage() { if (impl_) impl_->spool.close(); }
#endif

std::string encodeCommands(const Plan& plan, std::string_view fontId, EmitPhase phase,
                           const std::atomic_bool* cancelled) {
    if (!fontId.empty() &&
        (fontId.size() != 32 || !std::all_of(fontId.begin(), fontId.end(), [](char c) {
             return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
         })))
        reject("INVALID_FONT_ID");
    J steps = J::array(), skipped = J::array();
    for (const auto& e : plan.skipped)
        skipped.push_back({{"id", e.sourceId}, {"reason", e.reason}});
    const auto rgba = [](Color c) { return J::array({c.r, c.g, c.b, c.a}); };
    const auto add = [&](const char* method, J args) {
        steps.push_back({{"method", method}, {"args", std::move(args)}});
    };
    const auto text = [&](const Element& e, double x, double y, double width) {
        if (e.text.empty())
            return;
        add("text.create", {{"x", x}, {"y", y}, {"width", width}});
        add("text.width", {{"width", width}});
        J format = {{"fontSize", std::max(3., e.fontSize)},
                    {"color", rgba(e.textColor)},
                    {"alignment",
                     e.alignment == "center"  ? 2
                     : e.alignment == "right" ? 3
                                              : 1}};
        if (!fontId.empty())
            format["font"] = std::string(fontId);
        add("text.format", std::move(format));
        add("text.replace", {{"text", e.text}});
        add("text.finish", J::object());
    };
    const auto round = [](double x) { return std::floor(x + 0.5); };
    const auto drawShape = [&](const Element& e) {
        const double w = std::max(1., round(e.width)), h = std::max(1., round(e.height));
        if (e.kind == Kind::sticky) {
            add("appearance.defaults",
                {{"fillKind", "solid"},
                 {"fill", e.fill.enabled ? rgba(e.fill) : J::array({1, 1, 0, 1})},
                 {"strokeEnabled", false},
                 {"opacity", e.opacity}});
            add("sticky", {{"size", w}, {"x", e.x}, {"y", e.y}, {"sourceId", e.sourceId}});
            add("tool", {{"name", "select"}});
        } else {
            add("appearance",
                {{"selected", false},
                 {"fill", rgba(e.fill)},
                 {"stroke", rgba(e.stroke)},
                 {"fillEnabled", e.fill.enabled},
                 {"strokeEnabled", e.stroke.enabled},
                 {"strokeWidth", std::max(.1, e.strokeWidth)},
                 {"opacity", e.opacity}});
            add("shape",
                {{"x", e.x},
                 {"y", e.y},
                 {"sourceId", e.sourceId},
                 {"width", w},
                 {"height", h},
                 {"kind",
                  e.kind == Kind::rectangle ? 1
                  : e.kind == Kind::ellipse ? 2
                                            : 4}});
        }
    };
    // Match the legacy bunch layer: create non-ink bodies in zIndex order.
    // Connectors follow their targets because the native binding needs the
    // target identities; their ordering degradation is reported separately.
    if (phase == EmitPhase::all || phase == EmitPhase::bodies)
    for (const auto& e : plan.elements) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (e.kind != Kind::stroke && e.kind != Kind::connector)
            drawShape(e);
    }
    if (phase == EmitPhase::all || phase == EmitPhase::connectors)
    for (const auto& e : plan.elements) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (e.kind != Kind::connector)
            continue;
        add("appearance.defaults",
            {{"stroke", rgba(e.stroke)},
             {"strokeEnabled", true},
             {"strokeWidth", std::max(.1, e.strokeWidth)},
             {"opacity", e.opacity}});
        add("connector",
            {{"sourceId", e.sourceId},
             {"start",
              e.startTarget.empty() ? J{{"point", {round(e.start.x), round(e.start.y)}}}
                                    : J{{"sourceTarget", e.startTarget}, {"port", e.startPort}}},
             {"end",
              e.endTarget.empty() ? J{{"point", {round(e.end.x), round(e.end.y)}}}
                                  : J{{"sourceTarget", e.endTarget}, {"port", e.endPort}}},
             {"routing", e.routing == 0 ? 3 : 2},
             {"startArrow", e.startArrow},
             {"endArrow", e.endArrow}});
    }
    // Legacy text is a separate layer above shape bodies and sticky notes.
    // Keep the original relative order within this layer. Connector labels
    // are kept as independent editable text as in the existing import plan.
    if (phase == EmitPhase::all || phase == EmitPhase::text)
    for (const auto& e : plan.elements) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (e.text.empty() || e.kind == Kind::stroke) continue;
        if (e.kind == Kind::connector) {
            const double w = std::clamp(
                             std::hypot(e.end.x - e.start.x, e.end.y - e.start.y), 80., 400.),
                         fs = std::max(3., e.fontSize);
            text(e, (e.start.x + e.end.x) / 2. - w / 2., (e.start.y + e.end.y) / 2. - fs * .7, w);
        } else {
            const double w = std::max(1., round(e.width)), h = std::max(1., round(e.height));
            const auto lines = 1 + std::count(e.text.begin(), e.text.end(), '\n');
            const double fs = std::max(3., e.fontSize);
            text(e, e.x + 3.2,
                 e.y + std::max(3.2, (h - fs * 1.3 * static_cast<double>(lines)) / 2.),
                 std::max(1., w - 6.4));
        }
    }
    // Imported pen paths are VectorPaths, not the engine's ink objects, so
    // create them last to reproduce the legacy pencil overlay explicitly.
    if (phase == EmitPhase::all || phase == EmitPhase::ink)
    for (const auto& e : plan.elements) {
        if (cancelled && cancelled->load(std::memory_order_relaxed)) reject("CANCELLED");
        if (e.kind != Kind::stroke) continue;
        add("appearance.defaults", {{"strokeCap", 2}});
        add("appearance",
            {{"selected", false}, {"fillEnabled", false}, {"strokeEnabled", true},
             {"stroke", rgba(e.stroke)}, {"strokeWidth", std::max(.1, e.strokeWidth)},
             {"opacity", e.opacity}});
        J commands = J::array();
        std::vector<Point> path;
        path.reserve(e.points.size());
        for (const auto& point : e.points) {
            const Point p{round(point.x), round(point.y)};
            if (!path.empty() && path.back().x == p.x && path.back().y == p.y) continue;
            while (path.size() >= 2) {
                const auto a = path[path.size() - 2], b = path.back();
                const double abx = b.x - a.x, aby = b.y - a.y, bpx = p.x - b.x, bpy = p.y - b.y;
                // All coordinates are rounded integers. Removing only a point
                // on a forward collinear run preserves the exact polyline;
                // reversals and corners remain separate path segments.
                if (abx * bpy != aby * bpx || abx * bpx + aby * bpy < 0) break;
                path.pop_back();
            }
            path.push_back(p);
        }
        if (path.size() == 1) path.push_back(path.front());
        for (std::size_t i = 0; i < path.size(); ++i)
            commands.push_back({{"op", i ? "line" : "move"}, {"point", {path[i].x, path[i].y}}});
        add("vector", {{"x", e.x}, {"y", e.y}, {"commands", std::move(commands)}});
    }
    return J{{"steps", std::move(steps)},
             {"report",
              {{"converted", plan.elements.size()},
               {"skipped", std::move(skipped)},
               {"degradations", plan.degradations}}}}
        .dump();
}
} // namespace canvas::sdk::nearhub

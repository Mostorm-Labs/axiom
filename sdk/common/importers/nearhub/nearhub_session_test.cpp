#include "session.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/semantic/snapshot.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using canvas::sdk::Json;
class RasterHost final : public canvas::sdk::SessionPlatform {
    canvas::runtime::RuntimeComposition* owner_ = nullptr;
  public:
    Json open(canvas::runtime::RuntimeComposition& owner, const Json&) override {
        owner_ = &owner;
        return {{"ok", owner.bindSurface(512, 512)}};
    }
    bool resize(float w, float h, float) override {
        return owner_ && owner_->bindSurface(static_cast<unsigned>(w), static_cast<unsigned>(h));
    }
    bool lose() override { return false; }
    Json frame(bool) override {
        if (!owner_) return {{"ok", false}};
        auto& core = canvas::runtime::RuntimePlatformAccess::core(*owner_);
        canvas::runtime::RuntimeFrameOpportunity work;
        if (!core.serviceFrameOpportunity(false, work)) return {{"ok", false}};
        if (work.canonicalWork && !core.receivePlatformPresented({
                *work.canonicalWork, canvas::render::PresentOutcome::kPresented,
                canvas::render::PresentEvidenceKind::kPlatformQualified, {}})) return {{"ok", false}};
        return {{"ok", true}};
    }
    bool shutdown() override { return true; }
    void release() noexcept override { owner_ = nullptr; }
    std::uint64_t nowNs() const noexcept override { return 1000000000; }
};
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
Json call(canvas::sdk::Session& session, const Json& request, std::string_view bytes = {}) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
    if (request.value("command", "") == "legacyImport")
        return Json::parse(session.importLegacyAction(request.at("action").get<std::string>(),
            {data, bytes.size()}, request.value("font", "")));
    return Json::parse(session.call(request.dump(), {data, bytes.size()}));
}
Json checked(canvas::sdk::Session& session, const Json& request, std::string_view bytes = {}) {
    auto result = call(session, request, bytes);
    if (!result.value("ok", false)) throw std::runtime_error(request.dump() + ": " + result.dump());
    return result;
}
std::string page() {
    Json shape = {{"id", "shape"}, {"name", "displayGraphics"}, {"x", 20}, {"y", 20},
                  {"width", 100}, {"height", 60}, {"item", {{"id", 0}}},
                  {"bgColor", R"({"placeIndex":11})"}, {"lineColor", R"({"placeIndex":0})"},
                  {"fontColor", R"({"placeIndex":0})"}, {"text", "Synthetic \xE6\x96\x87\xE6\x9C\xAC \xF0\x9F\x98\x80"}, {"zIndex", 1}};
    Json note = {{"id", "note"}, {"name", "displayStickyNote"}, {"x", 40}, {"y", 40},
                 {"width", 100}, {"height", 100}, {"bgColor", R"({"placeIndex":11})"},
                 {"lineColor", R"({"placeIndex":0})"}, {"zIndex", 2}};
    return Json{{"version", 1}, {"rows", Json::array({{{"status", 1}, {"data", shape}},
                                                     {{"status", 1}, {"data", note}}})}}.dump();
}
std::vector<std::uint8_t> renderBlankFixture() {
    canvas::sdk::Session session(std::make_unique<RasterHost>());
    checked(session, {{"command", "open"}, {"documentId", std::string(32, '7')}});
    checked(session, {{"command", "exportImage"}, {"options", {{"format", "png"}, {"scale", 1},
        {"padding", 0}, {"background", Json::array({1,1,1,1})},
        {"bounds", Json::array({0,0,400,200})}}}});
    const auto view = session.bytes();
    std::vector<std::uint8_t> result(view.begin(), view.end());
    checked(session, {{"command", "close"}});
    return result;
}
// Exercise a real multi-object OperationEngine commit against the same input
// replayed one object at a time. A bound connector must resolve the identities
// returned by the grouped create, and a style change must break the group.
std::vector<std::uint8_t> renderBatchFixture(bool grouped, bool pending = false) {
    Json rows = Json::array();
    for (int i = 0; i < 3; ++i) {
        rows.push_back({{"status", 1}, {"sourceOrdinal", std::to_string(i)},
            {"data", {{"id", std::string("shape-") + std::to_string(i)}, {"name", "displayGraphics"},
                {"x", i == 2 ? 50 : 20 + i * 120}, {"y", 50}, {"width", 100}, {"height", 60},
                {"item", {{"id", i == 2 ? 2 : 0}}},
                {"bgColor", i == 2 ? R"({"placeIndex":3})" : R"({"placeIndex":11})"},
                {"lineColor", R"({"placeIndex":0})"}, {"zIndex", i + 1}}}});
    }
    rows.push_back({{"status", 1}, {"sourceOrdinal", "3"}, {"data", {
        {"id", "link"}, {"name", "displayLink"},
        {"from", {{"target", "shape-0"}, {"direction", "InRectPosition.rightCenter"}}},
        {"to", {{"target", "shape-1"}, {"direction", "InRectPosition.leftCenter"}}},
        {"linkStyle", 1}, {"lineColor", R"({"placeIndex":0})"},
        {"arrowStyle", Json::array({"none", "triangle"})}, {"zIndex", 4}}}});
    std::vector<std::string> batches;
    if (grouped) batches.push_back(Json{{"version", 1}, {"rows", rows}}.dump());
    else for (const auto& row : rows) batches.push_back(Json{{"version", 1}, {"rows", Json::array({row})}}.dump());
    std::size_t published = 0;
    canvas::sdk::Session session(std::make_unique<RasterHost>(),
        {&published, [](void* context, const std::uint8_t*, std::size_t) noexcept {
             ++*static_cast<std::size_t*>(context);
         }, nullptr});
    checked(session, {{"command", "open"}, {"documentId", std::string(32, '7')}});
    std::uint64_t grant = 0;
    if (pending) {
        grant = canvas::runtime::RuntimePlatformAccess::reserveCpuWorkerGrant(
            *session.composition(), 1, 64U * 1024U * 1024U);
        require(grant != 0, "pending quota reservation");
        checked(session, {{"command", "cpuPending"}, {"action", "bind"}, {"executor", "1"}});
    }
    checked(session, {{"command", "legacyImport"}, {"action", "beginStream"}});
    for (const auto& batch : batches)
        checked(session, {{"command", "legacyImport"}, {"action", "scanAppend"}}, batch);
    checked(session, {{"command", "legacyImport"}, {"action", "finishScan"}});
    bool sawPending = false;
    std::size_t expectedSteps = 0;
    for (int pass = 0; pass < 4; ++pass) {
        checked(session, {{"command", "legacyImport"}, {"action", "beginPass"}});
        for (const auto& batch : batches) {
            const auto admitted = checked(session, {{"command", "legacyImport"}, {"action", "append"}}, batch);
            expectedSteps += admitted.at("batchSteps").get<std::size_t>();
            bool drained = false;
            for (int step = 0; step < 1000; ++step) {
                const auto r = checked(session, {{"command", "legacyImport"}, {"action", "step"}});
                sawPending = sawPending || r.contains("pendingToken");
                if (r.value("phase", "") == "readyForBatch") { drained = true; break; }
                if (pending) checked(session, {{"command", "frame"}});
            }
            require(drained, "batch fixture did not drain");
            require(checked(session, {{"command", "legacyImport"}, {"action", "progress"}})
                        .at("processedSteps") == expectedSteps,
                    "batched pending progress lost logical steps");
        }
        const auto result = checked(session, {{"command", "legacyImport"}, {"action", "finishPass"}});
        if (pass == 3) require(result.at("report").at("converted") == 4, "batch conversion count");
    }
    require(checked(session, {{"command", "state"}}).at("value").at("objects") == 4,
            "batch object or bound connector missing");
    require(published == 0, "staged operations leaked through the subscriber");
    checked(session, {{"command", "exportImage"}, {"options", {{"format", "png"}, {"scale", 1},
        {"padding", 0}, {"background", Json::array({1,1,1,1})},
        {"bounds", Json::array({0,0,400,200})}}}});
    const auto view = session.bytes();
    std::vector<std::uint8_t> result(view.begin(), view.end());
    if (!pending) {
        canvas::runtime::ShapeCreateRequest shape{};
        shape.content.shape_kind = 1; shape.content.width = 40; shape.content.height = 40;
        shape.transform.tx = 20; shape.transform.ty = 140;
        require(canvas::runtime::RuntimePlatformAccess::createShape(*session.composition(), shape).state ==
                    canvas::runtime::ConnectorCommandState::kApplied, "post-import edit failed");
        require(published > 0, "normal edits stopped publishing after staging import");
        const auto state = checked(session, {{"command", "state"}}).at("value");
        require(state.at("objects") == 5, "post-import edit count");
        const Json frontier = Json::array({8,1,16,1,24,1});
        const auto saved = checked(session, {{"command", "snapshot"}, {"generation", state.at("generation")},
                                            {"documentRevision", "1"}, {"recoveryFrontier", frontier}});
        const auto snapshotView = session.bytes();
        const std::vector<std::uint8_t> snapshot(snapshotView.begin(), snapshotView.end());
        const Json metadata = {{"documentRevision", "1"}, {"recoveryFrontier", frontier},
                               {"checkpointDigest", saved.at("checkpointDigest")}, {"resourceBinding", "1"}};
        checked(session, {{"command", "close"}});
        const auto restored = Json::parse(session.call(Json{{"command", "open"},
            {"documentId", std::string(32, '7')}, {"restore", metadata}}.dump(), snapshot));
        require(restored.value("ok", false), "edited snapshot reopen failed");
        require(checked(session, {{"command", "state"}}).at("value").at("objects") == 5,
                "post-import edit not retained on reload");
        const auto retry = call(session, {{"command", "legacyImport"}, {"action", "beginStream"}});
        require(!retry.value("ok", true) && retry.at("code") == "IMPORT_REQUIRES_EMPTY_DOCUMENT",
                "reopened edited document accepted duplicate import");
    }
    if (pending) {
        require(sawPending, "batch test did not exercise pending receipt");
        require(canvas::runtime::RuntimePlatformAccess::releaseCpuWorkerGrant(
                    *session.composition(), 1, grant), "pending quota release");
    }
    checked(session, {{"command", "close"}});
    return result;
}
} // namespace
int main() {
    try {
        const auto singleShapeImage = renderBatchFixture(false);
        require(singleShapeImage != renderBlankFixture(), "batch render is indistinguishable from empty canvas");
        require(renderBatchFixture(true) == singleShapeImage,
                "batched shapes changed paint order, appearance or bound connector");
#if defined(AXIOM_CPU_PENDING_ERASE)
        require(renderBatchFixture(true, true) == singleShapeImage,
                "pending batched shapes changed rendering or connector binding");
#endif
        canvas::sdk::Session first(std::make_unique<RasterHost>());
        canvas::sdk::Session second(std::make_unique<RasterHost>());
        checked(first, {{"command", "open"}, {"documentId", std::string(32, '1')}});
        checked(second, {{"command", "open"}, {"documentId", std::string(32, '2')}});
        const auto generic = Json::parse(first.call(R"({"command":"legacyImport","action":"beginStream"})"));
        require(!generic.value("ok", true) && generic.at("code") == "UNSUPPORTED",
                "generic Session transport exposed the private importer protocol");
        const auto input = page();
        checked(first, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        checked(second, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        bool doneFirst = false, doneSecond = false;
        for (unsigned n = 0; n < 1000 && (!doneFirst || !doneSecond); ++n) {
            if (!doneFirst) {
                auto r = checked(first, {{"command", "legacyImport"}, {"action", "step"}});
                doneFirst = r.value("phase", "") == "completed";
                if (doneFirst) require(r.at("report").at("converted") == 2, "first conversion count");
            }
            if (!doneSecond) {
                auto r = checked(second, {{"command", "legacyImport"}, {"action", "step"}});
                doneSecond = r.value("phase", "") == "completed";
                if (doneSecond) require(r.at("report").at("converted") == 2, "second conversion count");
            }
        }
        require(doneFirst && doneSecond, "interleaved import did not complete");
        for (auto* s : {&first, &second}) {
            const auto state = checked(*s, {{"command", "state"}}).at("value");
            require(state.at("objects") == 3, "shape, sticky and text not retained");
            const auto repeated = call(*s, {{"command", "legacyImport"}, {"action", "begin"}}, input);
            require(!repeated.value("ok", true) && repeated.at("code") == "IMPORT_REQUIRES_EMPTY_DOCUMENT",
                    "duplicate import not rejected");
            const Json frontier = Json::array({8, 1, 16, 1, 24, 1});
            const auto saved = checked(*s, {{"command", "snapshot"}, {"generation", state.at("generation")},
                                            {"documentRevision", "1"}, {"recoveryFrontier", frontier}});
            const auto view = s->bytes();
            const std::vector<std::uint8_t> bytes(view.begin(), view.end());
            auto decoded = canvas::semantic::SnapshotCodec::decode(
                bytes, canvas::semantic::SnapshotCapability::kCurrent);
            require(decoded.ok(), "snapshot failed to decode");
            bool retained = false;
            for (const auto& object : decoded.snapshot->objects) {
                const auto* rich = std::get_if<canvas::semantic::RichTextContent>(&object.content);
                if (!rich) continue;
                for (const auto& paragraph : rich->document.paragraphs)
                    for (const auto& run : paragraph.runs)
                        if (run.text == "Synthetic \xE6\x96\x87\xE6\x9C\xAC \xF0\x9F\x98\x80") retained = true;
            }
            require(retained, "unicode text absent from snapshot");
            const Json restore = {{"documentRevision", "1"}, {"recoveryFrontier", frontier},
                                  {"checkpointDigest", saved.at("checkpointDigest")},
                                  {"resourceBinding", "1"}};
            const std::string doc = state.at("documentId");
            checked(*s, {{"command", "close"}});
            auto restored = Json::parse(s->call(Json{{"command", "open"}, {"documentId", doc},
                                                     {"restore", restore}}.dump(), bytes));
            require(restored.value("ok", false), "snapshot reload failed");
            require(checked(*s, {{"command", "state"}}).at("value").at("objects") == 3,
                    "objects changed on reload");
            checked(*s, {{"command", "close"}});
        }
        canvas::sdk::Session cancelled(std::make_unique<RasterHost>());
        checked(cancelled, {{"command", "open"}, {"documentId", std::string(32, '3')}});
        checked(cancelled, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        checked(cancelled, {{"command", "legacyImport"}, {"action", "step"}});
        checked(cancelled, {{"command", "legacyImport"}, {"action", "step"}});
        checked(cancelled, {{"command", "legacyImport"}, {"action", "cancel"}});
        const auto rejectedSnapshot = call(cancelled, {{"command", "snapshot"}, {"generation", "1"},
                                                       {"documentRevision", "1"},
                                                       {"recoveryFrontier", Json::array({8,1,16,1,24,1})}});
        require(!rejectedSnapshot.value("ok", true) && rejectedSnapshot.at("code") == "IMPORT_IN_PROGRESS",
                "cancelled staging snapshot was exposed");
        const auto rejectedRetry = call(cancelled, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        require(!rejectedRetry.value("ok", true) && rejectedRetry.at("code") == "IMPORT_ALREADY_ACTIVE",
                "cancelled staging allowed duplicate retry");
        checked(cancelled, {{"command", "close"}});
        canvas::sdk::Session textCancel(std::make_unique<RasterHost>());
        checked(textCancel, {{"command", "open"}, {"documentId", std::string(32, 'd')}});
        checked(textCancel, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        bool textActive = false;
        for (int i = 0; i < 100 && !textActive; ++i) {
            const auto result = checked(textCancel, {{"command", "legacyImport"}, {"action", "step"}});
            require(result.value("phase", "") != "completed", "text cancel test did not enter text editing");
            textActive = checked(textCancel, {{"command", "state"}}).at("value").at("text").at("phase") != 0;
        }
        require(textActive, "text cancel test did not create an editor");
        checked(textCancel, {{"command", "legacyImport"}, {"action", "cancel"}});
        checked(textCancel, {{"command", "close"}});
#if defined(AXIOM_CPU_PENDING_ERASE)
        std::size_t cancelledPublished = 0;
        canvas::sdk::Session pendingCancel(std::make_unique<RasterHost>(),
            {&cancelledPublished, [](void* context, const std::uint8_t*, std::size_t) noexcept {
                 ++*static_cast<std::size_t*>(context);
             }, nullptr});
        checked(pendingCancel, {{"command", "open"}, {"documentId", std::string(32, 'a')}});
        const auto pendingGrant = canvas::runtime::RuntimePlatformAccess::reserveCpuWorkerGrant(
            *pendingCancel.composition(), 1, 64U * 1024U * 1024U);
        require(pendingGrant != 0, "cancel quota reservation");
        checked(pendingCancel, {{"command", "cpuPending"}, {"action", "bind"}, {"executor", "1"}});
        checked(pendingCancel, {{"command", "legacyImport"}, {"action", "begin"}}, input);
        bool pendingTicket = false;
        for (int i = 0; i < 20 && !pendingTicket; ++i)
            pendingTicket = checked(pendingCancel, {{"command", "legacyImport"}, {"action", "step"}})
                                .contains("pendingToken");
        require(pendingTicket, "cancel test did not admit a pending create");
        checked(pendingCancel, {{"command", "legacyImport"}, {"action", "cancel"}});
        require(!call(pendingCancel, {{"command", "snapshot"}, {"generation", "0"},
                                     {"documentRevision", "1"},
                                     {"recoveryFrontier", Json::array({8,1,16,1,24,1})}})
                     .value("ok", true), "cancelled pending import exposed a snapshot");
        for (int i = 0; i < 100 && canvas::runtime::RuntimePlatformAccess::cpuPendingStatus(
                 *pendingCancel.composition()).pending; ++i)
            checked(pendingCancel, {{"command", "frame"}});
        require(canvas::runtime::RuntimePlatformAccess::cpuPendingStatus(*pendingCancel.composition()).pending == 0,
                "cancelled staging did not settle pending create");
        require(cancelledPublished == 0, "cancelled pending import published an operation");
        require(canvas::runtime::RuntimePlatformAccess::releaseCpuWorkerGrant(
                    *pendingCancel.composition(), 1, pendingGrant), "cancel quota release");
        checked(pendingCancel, {{"command", "close"}});
#endif
        canvas::sdk::Session attached(std::make_unique<RasterHost>());
        checked(attached, {{"command", "open"}, {"documentId", std::string(32, '9')}});
        checked(attached, {{"command", "data"}, {"action", "attach"}});
        for (const auto* action : {"begin", "beginStream"}) {
            const auto rejected = call(attached, {{"command", "legacyImport"}, {"action", action}},
                                       std::string(action) == "begin" ? input : "");
            require(!rejected.value("ok", true) && rejected.at("code") == "IMPORT_REQUIRES_ISOLATED_DOCUMENT",
                    "attached data custody accepted staging import");
        }
        require(checked(attached, {{"command", "state"}}).at("value").at("objects") == 0,
                "rejected attached import changed the document");
        checked(attached, {{"command", "close"}});
        for (const bool streaming : {false, true}) {
            canvas::sdk::Session empty(std::make_unique<RasterHost>());
            checked(empty, {{"command", "open"}, {"documentId", std::string(32, 'b')}});
            if (streaming) {
                checked(empty, {{"command", "legacyImport"}, {"action", "beginStream"}});
                checked(empty, {{"command", "legacyImport"}, {"action", "finishScan"}});
                for (int pass = 0; pass < 4; ++pass) {
                    checked(empty, {{"command", "legacyImport"}, {"action", "beginPass"}});
                    const auto result = checked(empty, {{"command", "legacyImport"}, {"action", "finishPass"}});
                    if (pass == 3) require(result.at("phase") == "completed", "empty stream completion");
                }
            } else {
                checked(empty, {{"command", "legacyImport"}, {"action", "begin"}}, R"({"version":1,"rows":[]})");
                require(checked(empty, {{"command", "legacyImport"}, {"action", "step"}}).at("phase") == "completed",
                        "empty one-shot completion");
            }
            require(checked(empty, {{"command", "state"}}).at("value").at("objects") == 0,
                    "empty import unexpectedly created objects");
            const auto repeated = call(empty, {{"command", "legacyImport"}, {"action", "beginStream"}});
            require(!repeated.value("ok", true) && repeated.at("code") == "IMPORT_REQUIRES_EMPTY_DOCUMENT",
                    "completed empty import accepted another import");
            checked(empty, {{"command", "close"}});
        }
        // A restored blank page is still an existing document; never infer
        // migration permission from object count alone.
        canvas::sdk::Session blank(std::make_unique<RasterHost>());
        checked(blank, {{"command", "open"}, {"documentId", std::string(32, '6')}});
        const auto blankSaved = checked(blank, {{"command", "snapshot"}, {"generation", "0"},
                                         {"documentRevision", "1"},
                                         {"recoveryFrontier", Json::array({8,1,16,1,24,1})}});
        const auto blankView = blank.bytes();
        const std::vector<std::uint8_t> blankBytes(blankView.begin(), blankView.end());
        const Json blankRestore = {{"documentRevision", "1"}, {"recoveryFrontier", Json::array({8,1,16,1,24,1})},
                                   {"checkpointDigest", blankSaved.at("checkpointDigest")}, {"resourceBinding", "1"}};
        checked(blank, {{"command", "close"}});
        require(Json::parse(blank.call(Json{{"command", "open"}, {"documentId", std::string(32, '6')},
                                         {"restore", blankRestore}}.dump(), blankBytes)).value("ok", false),
                "blank snapshot reopen");
        for (const auto* action : {"begin", "beginStream"}) {
            const auto rejectedBlank = call(blank, {{"command", "legacyImport"}, {"action", action}},
                                             std::string(action) == "begin" ? input : "");
            require(!rejectedBlank.value("ok", true) && rejectedBlank.at("code") == "IMPORT_REQUIRES_EMPTY_DOCUMENT",
                    "restored blank document accepted import");
        }
        checked(blank, {{"command", "close"}});
        canvas::sdk::Session editedBlank(std::make_unique<RasterHost>());
        checked(editedBlank, {{"command", "open"}, {"documentId", std::string(32, 'c')}});
        canvas::runtime::ShapeCreateRequest temporaryShape{};
        temporaryShape.content.shape_kind = 1;
        temporaryShape.content.width = 50; temporaryShape.content.height = 50;
        require(canvas::runtime::RuntimePlatformAccess::createShape(*editedBlank.composition(), temporaryShape).state ==
                    canvas::runtime::ConnectorCommandState::kApplied, "blank edit create");
        checked(editedBlank, {{"command", "control"}, {"kind", "undo"}});
        const auto afterUndo = checked(editedBlank, {{"command", "state"}}).at("value");
        require(afterUndo.at("objects") == 0 && afterUndo.at("generation") != "0",
                "undo did not leave an edited empty document");
        const auto rejectedEdited = call(editedBlank, {{"command", "legacyImport"}, {"action", "beginStream"}});
        require(!rejectedEdited.value("ok", true) && rejectedEdited.at("code") == "IMPORT_REQUIRES_EMPTY_DOCUMENT",
                "edited empty document accepted import");
        checked(editedBlank, {{"command", "close"}});
        const auto full = Json::parse(input).at("rows");
        auto sourceShape = full.at(0), sourceNote = full.at(1);
        sourceShape["sourceOrdinal"] = "0"; sourceNote["sourceOrdinal"] = "1";
        const auto batch = [](Json rows) { return Json{{"version", 1}, {"rows", std::move(rows)}}.dump(); };
        const auto firstBatch = batch(Json::array({sourceShape}));
        const auto secondBatch = batch(Json::array({sourceNote}));
        canvas::sdk::Session stream(std::make_unique<RasterHost>());
        checked(stream, {{"command", "open"}, {"documentId", std::string(32, '4')}});
        checked(stream, {{"command", "legacyImport"}, {"action", "beginStream"}});
        require(checked(stream, {{"command", "legacyImport"}, {"action", "progress"}}).at("totalRows").is_null(),
                "unknown scan total not represented");
        checked(stream, {{"command", "legacyImport"}, {"action", "scanAppend"}}, firstBatch);
        checked(stream, {{"command", "legacyImport"}, {"action", "scanAppend"}}, secondBatch);
        require(checked(stream, {{"command", "legacyImport"}, {"action", "finishScan"}}).at("total") == 2,
                "stream scan count");
        Json completed;
        for (int pass = 0; pass < 4; ++pass) {
            checked(stream, {{"command", "legacyImport"}, {"action", "beginPass"}});
            int index = 0;
            for (const auto& chunk : {firstBatch, secondBatch}) {
                const auto admitted = checked(stream, {{"command", "legacyImport"}, {"action", "append"}}, chunk);
                if (pass == 0 && index == 0) {
                    require(admitted.at("batchSteps").get<std::size_t>() > 0, "expected body commands");
                    const auto blocked = call(stream, {{"command", "legacyImport"}, {"action", "append"}}, secondBatch);
                    require(!blocked.value("ok", true) && blocked.at("code") == "IMPORT_BACKPRESSURE",
                            "undrained batch accepted");
                }
                bool drained = false;
                for (int step = 0; step < 1000; ++step) {
                    const auto r = checked(stream, {{"command", "legacyImport"}, {"action", "step"}});
                    if (r.value("phase", "") == "readyForBatch") { drained = true; break; }
                }
                require(drained, "stream batch did not drain");
                ++index;
            }
            const auto progress = checked(stream, {{"command", "legacyImport"}, {"action", "progress"}});
            require(progress.at("replayedRows") == 2 && progress.at("totalRows") == 2,
                    "stream progress counts");
            completed = checked(stream, {{"command", "legacyImport"}, {"action", "finishPass"}});
        }
        require(completed.at("phase") == "completed" && completed.at("report").at("converted") == 2,
                "stream conversion report");
        require(checked(stream, {{"command", "state"}}).at("value").at("objects") == 3,
                "stream shape, sticky and text count");
        checked(stream, {{"command", "close"}});
        canvas::sdk::Session corrupt(std::make_unique<RasterHost>());
        checked(corrupt, {{"command", "open"}, {"documentId", std::string(32, '5')}});
        checked(corrupt, {{"command", "legacyImport"}, {"action", "beginStream"}});
        checked(corrupt, {{"command", "legacyImport"}, {"action", "scanAppend"}}, firstBatch);
        checked(corrupt, {{"command", "legacyImport"}, {"action", "scanAppend"}}, secondBatch);
        checked(corrupt, {{"command", "legacyImport"}, {"action", "finishScan"}});
        checked(corrupt, {{"command", "legacyImport"}, {"action", "beginPass"}});
        sourceShape["data"]["x"] = 21;
        const auto bad = call(corrupt, {{"command", "legacyImport"}, {"action", "append"}},
                              batch(Json::array({sourceShape})));
        if (bad.value("ok", true) || bad.value("cause", "") != "REPLAY_CONTENT_CHANGED")
            throw std::runtime_error("changed replay response: " + bad.dump());
        require(checked(corrupt, {{"command", "legacyImport"}, {"action", "progress"}}).at("phase") == "failed",
                "failed stream progress");
        checked(corrupt, {{"command", "legacyImport"}, {"action", "cancel"}});
        require(checked(corrupt, {{"command", "legacyImport"}, {"action", "progress"}}).at("phase") == "cancelled",
                "cancelled stream progress");
        checked(corrupt, {{"command", "close"}});
        canvas::sdk::Session overLimit(std::make_unique<RasterHost>());
        checked(overLimit, {{"command", "open"}, {"documentId", std::string(32, '8')}});
        checked(overLimit, {{"command", "legacyImport"}, {"action", "beginStream"}});
        for (int base = 0; base < 10001; base += 100) {
            auto chunk = Json::array();
            for (int i = base; i < std::min(10001, base + 100); ++i) {
                auto row = full.at(0);
                row["sourceOrdinal"] = std::to_string(i);
                row["data"]["id"] = "limit-" + std::to_string(i);
                row["data"]["text"] = "";
                chunk.push_back(std::move(row));
            }
            checked(overLimit, {{"command", "legacyImport"}, {"action", "scanAppend"}}, batch(chunk));
        }
        const auto limit = call(overLimit, {{"command", "legacyImport"}, {"action", "finishScan"}});
        require(!limit.value("ok", true) && limit.value("cause", "") == "PAGE_ROW_LIMIT" &&
                    limit.value("discardStaging", false), "large page did not fail before replay");
        require(checked(overLimit, {{"command", "state"}}).at("value").at("objects") == 0,
                "page limit left committed objects");
        checked(overLimit, {{"command", "legacyImport"}, {"action", "cancel"}});
        checked(overLimit, {{"command", "close"}});
        std::cout << "portable Sessions, streaming staging, snapshot reload and cancellation passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

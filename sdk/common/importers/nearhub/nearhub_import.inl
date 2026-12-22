struct NearHubImportState {
    J steps, report, pending;
    std::size_t next = 0;
    bool failed = false, cancelled = false;
    J targets = J::object();
    std::set<std::string> requiredTargets;
    bool restrictTargets = false;
    std::unique_ptr<nearhub::IncrementalScan> scan;
    std::unique_ptr<nearhub::SingleInput> single;
#if !defined(__EMSCRIPTEN__)
    std::unique_ptr<nearhub::AsyncSingle> asyncSingle;
    std::size_t singleRows = 0, singleBytes = 0;
    bool singleFinishing = false, singleEmitting = false;
#endif
    std::string font;
    std::size_t totalRows = 0, converted = 0, processedSteps = 0;
    std::size_t pendingSteps = 0;
    std::size_t shapeBatchLimit = 32;
    unsigned fastShapeBatches = 0;
    std::size_t cancelledScanned = 0, cancelledReplayed = 0, cancelledSkipped = 0;
    unsigned pass = 0;
    bool scanFinished = false, passActive = false, singleMode = false;
#if defined(__EMSCRIPTEN__)
    bool externalPlan = false, externalPlanDone = false, externalReport = false;
#endif
};
std::optional<NearHubImportState> nearHubImport;
bool nearHubExecuting = false;
bool nearHubCompleted = false;
J nearHubTerminal = nullptr;

static J nearHubUtf16(std::string_view text) {
    J units = J::array();
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        std::uint32_t cp = 0;
        unsigned continuation = 0;
        if (first < 0x80)
            cp = first;
        else if (first >= 0xc2 && first <= 0xdf) {
            cp = first & 0x1f;
            continuation = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            cp = first & 0x0f;
            continuation = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            cp = first & 0x07;
            continuation = 3;
        } else
            throw std::invalid_argument("INVALID_UTF8");
        for (unsigned j = 0; j < continuation; ++j) {
            if (i >= text.size())
                throw std::invalid_argument("INVALID_UTF8");
            const auto b = static_cast<unsigned char>(text[i++]);
            if ((b & 0xc0) != 0x80)
                throw std::invalid_argument("INVALID_UTF8");
            cp = (cp << 6) | (b & 0x3f);
        }
        if ((continuation == 1 && cp < 0x80) || (continuation == 2 && cp < 0x800) ||
            (continuation == 3 && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            throw std::invalid_argument("INVALID_UTF8");
        if (cp < 0x10000)
            units.push_back(cp);
        else {
            cp -= 0x10000;
            units.push_back(0xd800 + (cp >> 10));
            units.push_back(0xdc00 + (cp & 0x3ff));
        }
        if (units.size() > 65536)
            throw std::invalid_argument("TEXT_LIMIT");
    }
    return units;
}
J nearHubTextIntent(int kind, const J& args) {
    auto& f = facade();
    runtime::TextIntent intent{};
    intent.target = target();
    intent.clientId = 4999221;
    intent.requestId = ++sequence;
    intent.kind = static_cast<runtime::TextIntentKind>(kind);
    intent.token = f.readTextEditor().token;
    intent.viewX = args.value("x", 0.0F);
    intent.viewY = args.value("y", 0.0F);
    intent.width = args.value("width", 320.0);
    if (kind == 15) intent.format = parseFormat(args);
    const auto queued = f.submitTextIntent(intent);
    if (queued.status != runtime::TextStatus::kQueued || !owner->ownerPump())
        return error("TEXT_REJECTED");
    const auto receipt = f.textIntentReceipt(intent.clientId, intent.requestId);
    if (!receipt) return error("TEXT_RECEIPT_MISSING");
    return {{"ok", receipt->status == runtime::TextStatus::kApplied ||
                       receipt->status == runtime::TextStatus::kObserved},
            {"code", "TEXT_REJECTED"}, {"status", receipt->status}};
}

J nearHubExecute(const J& step) {
    const auto method = step.at("method").get<std::string>();
    J args = step.at("args");
    if (method == "appearance.defaults")
        return dispatch(
            "appearance", {{"command", "appearance"}, {"action", "defaults"}, {"patch", args}}, {});
    if (method == "appearance") {
        args["command"] = "control";
        args["kind"] = "appearance";
        return dispatch("control", args, {});
    }
    if (method == "tool")
        return dispatch("control", {{"command", "control"}, {"kind", "tool"}, {"value", 1}}, {});
    if (method == "vector" || method == "sticky" || method == "connector") {
        const std::string command = method == "vector" ? "vectorPath" : method;
        const auto sourceId = args.value("sourceId", std::string{});
        args.erase("sourceId");
        if (method == "connector") {
            for (const auto* side : {"start", "end"}) {
                auto& endpoint = args.at(side);
                if (!endpoint.contains("sourceTarget"))
                    continue;
                const auto target = endpoint.at("sourceTarget").get<std::string>();
                if (!nearHubImport->targets.contains(target))
                    return error("MISSING_IMPORTED_TARGET");
                endpoint = {{"objectId", nearHubImport->targets.at(target)},
                            {"port", endpoint.at("port")}};
            }
        }
        args["command"] = command;
        args["action"] = "create";
        auto result = dispatch(command, args, {});
        const auto connectorReason = result.value("reason", -1);
        if (method == "connector" && !result.value("ok", false) &&
            (connectorReason == static_cast<int>(runtime::ConnectorFailureReason::kNoRouteInDomain) ||
             connectorReason == static_cast<int>(runtime::ConnectorFailureReason::kBudgetExceeded)) &&
            args.at("routing") != 1) {
            args["routing"] = 1;
            result = dispatch(command, args, {});
            if (result.value("ok", false)) {
                if (!nearHubImport->report.contains("degradedItems"))
                    nearHubImport->report["degradedItems"] = J::array();
                nearHubImport->report["degradedItems"].push_back(
                    {{"id", sourceId},
                     {"reason", connectorReason == static_cast<int>(runtime::ConnectorFailureReason::kBudgetExceeded)
                                    ? "connector-straight-route-budget" : "connector-straight-route"}});
            }
        }
        return result;
    }
    if (method == "shape") {
        runtime::ShapeCreateRequest request{};
        request.content.shape_kind = args.at("kind").get<std::uint32_t>();
        request.content.width = args.at("width").get<double>();
        request.content.height = args.at("height").get<double>();
        request.transform.tx = args.at("x").get<double>();
        request.transform.ty = args.at("y").get<double>();
        const auto result = runtime::RuntimePlatformAccess::createShape(*owner, request);
        if (result.state == runtime::ConnectorCommandState::kPending)
            return {{"ok", true},
                    {"pendingToken", pendingTicket(result.pendingSerial)},
                    {"objectId", hexId(result.objectId)}};
        return {{"ok", result.state == runtime::ConnectorCommandState::kApplied},
                {"objectId", hexId(result.objectId)}};
    }
    if (method == "text.create")
        return nearHubTextIntent(0, args);
    if (method == "text.width")
        return nearHubTextIntent(5, args);
    if (method == "text.format")
        return nearHubTextIntent(15, args);
    if (method == "text.finish") {
        if (facade().readTextEditor().phase == runtime::TextPhase::kClosed)
            return {{"ok", true}};
        return nearHubTextIntent(2, J::object());
    }
    if (method == "text.replace") {
        auto& f = facade();
        const auto state = f.readTextEditor();
        const auto codes = nearHubUtf16(args.at("text").get<std::string>())
                               .get<std::vector<std::uint16_t>>();
        runtime::TextInputEvent event{};
        event.token = state.token;
        event.sequence = state.nextInputSequence;
        event.kind = runtime::TextInputKind::kReplace;
        event.range = state.selection;
        event.text.assign(codes.begin(), codes.end());
        if (f.submitTextInput(event).status != runtime::TextStatus::kQueued ||
            !owner->ownerPump()) return error("TEXT_REJECTED");
        const auto receipt = f.textInputReceipt(event.token, event.sequence);
        if (!receipt) return error("TEXT_RECEIPT_MISSING");
        const bool ok = receipt->status == runtime::TextStatus::kApplied ||
                        receipt->status == runtime::TextStatus::kObserved;
        if (ok) (void)f.acknowledgeTextInput(event.token, event.sequence);
        return {{"ok", ok}, {"code", "TEXT_REJECTED"}, {"status", receipt->status}};
    }
    return error("INVALID_IMPORT_STEP");
}
J nearHubAdmission() {
    const auto current = state();
    // Existing Data custody must never observe a partially built staging page.
    if (dataPort.attached) return error("IMPORT_REQUIRES_ISOLATED_DOCUMENT");
    // An empty restored or previously edited document is still existing data;
    // only a fresh staging document can accept legacy creation operations.
    if (nearHubCompleted || openedFromSnapshot || current.at("objects") != 0 || current.at("generation") != "0")
        return error("IMPORT_REQUIRES_EMPTY_DOCUMENT");
    if (current.at("activeContacts") != 0 || facade().readTextEditor().phase != runtime::TextPhase::kClosed ||
        runtime::RuntimePlatformAccess::cpuPendingStatus(*owner).pending)
        return error("BUSY");
    return {{"ok", true}};
}
#if !defined(__EMSCRIPTEN__)
J nearHubHarvest(NearHubImportState& state) {
    if (!state.asyncSingle) return {{"ok", true}};
    // A worker may have only one unconsumed output chunk. Keep it there until
    // the owner has committed the preceding chunk and its pending receipt.
    if (state.singleEmitting && (state.next < state.steps.size() || !state.pending.is_null()))
        return {{"ok", true}};
    auto result = state.asyncSingle->take();
    if (!result) return {{"ok", true}};
    if (result->kind == nearhub::AsyncSingle::Result::Kind::failed) {
        state.failed = true;
        const auto& reason = result->payload;
        const bool safe = !reason.empty() && reason.size() <= 64 &&
            std::all_of(reason.begin(), reason.end(), [](char c) {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
            });
        nearHubTerminal = {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                           {"cause", safe ? reason : "INVALID_INPUT"}, {"discardStaging", true}};
        state.asyncSingle.reset(); // release the worker's private spool on failure
        return nearHubTerminal;
    }
    if (result->kind == nearhub::AsyncSingle::Result::Kind::append) {
        state.singleRows = result->rows; state.singleBytes = result->bytes;
        return {{"ok", true}};
    }
    try {
        if (result->kind == nearhub::AsyncSingle::Result::Kind::report) {
            state.report = std::move(result->plan.at("report"));
            for (const auto& target : result->plan.at("targets"))
                state.requiredTargets.insert(target.get<std::string>());
            state.restrictTargets = true;
            state.singleRows = result->rows; state.singleBytes = result->bytes;
            return {{"ok", true}};
        }
        if (result->kind == nearhub::AsyncSingle::Result::Kind::chunk) {
            state.steps = std::move(result->plan.at("steps"));
            state.next = 0;
            state.singleEmitting = true;
            return {{"ok", true}};
        }
        if (result->kind == nearhub::AsyncSingle::Result::Kind::done) {
            state.asyncSingle.reset(); state.singleFinishing = false;
            return {{"ok", true}};
        }
        J encoded = std::move(result->plan);
        state.steps = std::move(encoded.at("steps")); state.report = std::move(encoded.at("report"));
        state.asyncSingle.reset(); state.singleFinishing = false;
        return {{"ok", true}};
    } catch (...) {
        state.failed = true;
        nearHubTerminal = {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                           {"cause", "INTERNAL_FAILURE"}, {"discardStaging", true}};
        return nearHubTerminal;
    }
}
#endif
J nearHubCommand(const J& j, std::vector<std::uint8_t> bytes) {
    const auto action = j.at("action").get<std::string>();
#if defined(__EMSCRIPTEN__)
    if (action == "beginPlanned") {
        if (!bytes.empty()) return error("INVALID_ARGUMENT");
        if (nearHubImport) return error("IMPORT_ALREADY_ACTIVE");
        const auto admission = nearHubAdmission();
        if (!admission.at("ok").get<bool>()) return admission;
        NearHubImportState state;
        state.singleMode = true; state.externalPlan = true; state.steps = J::array(); state.pending = nullptr;
        state.report = {{"converted", 0}, {"skipped", J::array()}};
        nearHubTerminal = nullptr; nearHubImport = std::move(state);
        return {{"ok", true}, {"phase", "scanning"}, {"processed", 0}, {"total", nullptr}};
    }
    if (action == "reportPlanned" || action == "appendPlanned" || action == "finishPlanned") {
        if (!nearHubImport || !nearHubImport->externalPlan || nearHubImport->failed)
            return error("IMPORT_NOT_ACTIVE");
        auto& state = *nearHubImport;
        if (action == "finishPlanned") {
            if (!bytes.empty() || !state.externalReport) return error("INVALID_ARGUMENT");
            state.externalPlanDone = true;
            return {{"ok", true}, {"phase", "converting"}};
        }
        if (bytes.empty() || bytes.size() > 32 * 1024 * 1024) return error("INVALID_ARGUMENT");
        if (action == "appendPlanned" &&
            (state.next != state.steps.size() || !state.pending.is_null() || state.externalPlanDone))
            return error("IMPORT_BACKPRESSURE");
        try {
            auto value = J::parse(bytes.begin(), bytes.end());
            if (action == "reportPlanned") {
                if (state.externalReport || !value.is_object() || !value.contains("report") ||
                    !value.at("report").is_object() || !value.at("report").contains("converted") ||
                    !value.at("report").at("converted").is_number_unsigned() ||
                    !value.at("report").contains("skipped") || !value.at("report").at("skipped").is_array() ||
                    !value.at("report").contains("degradations") || !value.at("report").at("degradations").is_array() ||
                    !value.contains("targets") || !value.at("targets").is_array() || value.at("targets").size() > 100000)
                    return error("INVALID_ARGUMENT");
                for (const auto& target : value.at("targets")) {
                    if (!target.is_string() || target.get_ref<const std::string&>().size() > 512)
                        return error("INVALID_ARGUMENT");
                    state.requiredTargets.insert(target.get<std::string>());
                }
                state.report = std::move(value["report"]); state.restrictTargets = true; state.externalReport = true;
            } else {
                if (!state.externalReport || !value.is_array() || value.empty() || value.size() > 160)
                    return error("INVALID_ARGUMENT");
                state.steps = std::move(value); state.next = 0;
            }
        } catch (...) { state.failed = true; return error("IMPORT_FAILED_DISCARD_STAGING"); }
        return {{"ok", true}, {"phase", "converting"}};
    }
#endif
    if (action == "begin" || action == "beginOnce") {
        if (nearHubImport)
            return error("IMPORT_ALREADY_ACTIVE");
        const auto admission = nearHubAdmission();
        if (!admission.at("ok").get<bool>()) return admission;
        const auto font = j.value("font", std::string{});
#if !defined(__EMSCRIPTEN__)
        if (action == "beginOnce") {
            if (bytes.empty()) return error("INVALID_INPUT_SIZE");
            (void)nearhub::encodeCommands(nearhub::Plan{}, font);
            NearHubImportState state;
            state.asyncSingle = std::make_unique<nearhub::AsyncSingle>(font, j.value("temporaryRoot", std::string{}));
            state.singleMode = true; state.singleFinishing = true;
            state.steps = J::array(); state.pending = nullptr;
            state.report = {{"converted", 0}, {"skipped", J::array()}};
            if (!state.asyncSingle->once(std::move(bytes)))
                return error("IMPORT_BACKPRESSURE");
            nearHubTerminal = nullptr;
            nearHubImport = std::move(state);
            return {{"ok", true}, {"phase", "planning"}, {"processed", 0}, {"total", nullptr}};
        }
#endif
        nearhub::SingleInput collector;
        collector.append(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        const auto plan = collector.finish();
        const J encoded = J::parse(nearhub::encodeCommands(plan, font));
        NearHubImportState state;
        state.steps = encoded.at("steps");
        state.report = encoded.at("report");
        state.pending = nullptr;
        state.singleMode = action == "beginOnce";
        nearHubTerminal = nullptr;
        nearHubImport = std::move(state);
        return {{"ok", true},
                {"phase", "prepared"},
                {"processed", 0},
                {"total", nearHubImport->steps.size()}};
    }
    if (action == "beginSingle") {
        if (!bytes.empty()) return error("INVALID_ARGUMENT");
        if (nearHubImport) return error("IMPORT_ALREADY_ACTIVE");
        const auto admission = nearHubAdmission();
        if (!admission.at("ok").get<bool>()) return admission;
        const auto font = j.value("font", std::string{});
        (void)nearhub::encodeCommands(nearhub::Plan{}, font);
        NearHubImportState staging;
#if defined(__EMSCRIPTEN__)
        staging.single = std::make_unique<nearhub::SingleInput>();
#else
        staging.asyncSingle = std::make_unique<nearhub::AsyncSingle>(font, j.value("temporaryRoot", std::string{}));
#endif
        staging.singleMode = true;
        staging.font = font;
        staging.steps = J::array();
        staging.pending = nullptr;
        staging.report = {{"converted", 0}, {"skipped", J::array()}};
        nearHubTerminal = nullptr;
        nearHubImport = std::move(staging);
        return {{"ok", true}, {"phase", "scanning"}, {"processed", 0}, {"total", nullptr}};
    }
    if (action == "beginStream") {
        if (!bytes.empty()) return error("INVALID_ARGUMENT");
        if (nearHubImport) return error("IMPORT_ALREADY_ACTIVE");
        const auto admission = nearHubAdmission();
        if (!admission.at("ok").get<bool>()) return admission;
        const auto font = j.value("font", std::string{});
        // Reuse the one-shot font validation without constructing a document.
        (void)nearhub::encodeCommands(nearhub::Plan{}, font);
        NearHubImportState staging;
        staging.scan = std::make_unique<nearhub::IncrementalScan>();
        staging.font = font;
        staging.steps = J::array();
        staging.report = {{"converted", 0}, {"skipped", J::array()},
            {"degradations", J::array({"vector-strokes", "separate-text",
                                      "connectors-rendered-after-objects", "estimated-eraser-radius"})}};
        nearHubImport = std::move(staging);
        return {{"ok", true}, {"phase", "scanning"}, {"processed", 0}, {"total", nullptr}};
    }
    if (!nearHubImport) {
        if (action == "statusSingle" && !nearHubTerminal.is_null()) return nearHubTerminal;
        return error("IMPORT_NOT_ACTIVE");
    }
    auto& streaming = *nearHubImport;
    if (action == "statusSingle" || action == "advanceSingle") {
        if (!bytes.empty()) return error("INVALID_ARGUMENT");
#if !defined(__EMSCRIPTEN__)
        const auto harvested = nearHubHarvest(streaming);
        if (!harvested.value("ok", false)) return harvested;
#endif
        if (streaming.failed) {
            if (!streaming.cancelled && !nearHubTerminal.is_null()) return nearHubTerminal;
            return {{"ok", true}, {"phase", streaming.cancelled ? "cancelled" : "failed"}};
        }
        if (streaming.single) return {{"ok", true}, {"phase", "scanning"},
                                      {"processed", streaming.single->rows()}, {"total", nullptr}};
#if defined(__EMSCRIPTEN__)
        if (streaming.externalPlan && streaming.next == streaming.steps.size() &&
            streaming.pending.is_null() && !streaming.externalPlanDone)
            return {{"ok", true}, {"phase", "readyForChunk"},
                    {"processed", streaming.processedSteps}, {"total", nullptr}};
#endif
#if !defined(__EMSCRIPTEN__)
        if (streaming.asyncSingle &&
            (!streaming.singleEmitting || (streaming.next == streaming.steps.size() && streaming.pending.is_null()))) {
            J progress = {{"ok", true},
            {"phase", !streaming.singleFinishing || streaming.asyncSingle->stage() == nearhub::AsyncSingle::Stage::scanning
                          ? "scanning" : streaming.asyncSingle->stage() == nearhub::AsyncSingle::Stage::planning
                          ? "planning" : "converting"},
            {"processed", streaming.singleFinishing && streaming.singleEmitting ? streaming.processedSteps
                                                               : streaming.asyncSingle->processedRows()}, {"total", nullptr},
            {"readyForInput", !streaming.singleFinishing && !streaming.asyncSingle->busy()}};
            if (streaming.report.is_object() && streaming.report.contains("skipped"))
                progress["skipped"] = streaming.report.at("skipped").size();
            return progress;
        }
#endif
        if (action == "statusSingle") {
            J total = streaming.steps.size();
#if !defined(__EMSCRIPTEN__)
            if (streaming.singleEmitting) total = nullptr;
#endif
            J progress = {{"ok", true}, {"phase", "converting"},
                          {"processed", streaming.processedSteps}, {"total", std::move(total)}};
            if (streaming.report.is_object() && streaming.report.contains("skipped"))
                progress["skipped"] = streaming.report.at("skipped").size();
            return progress;
        }
        auto result = nearHubCommand({{"action", "step"}}, {});
        if (result.value("phase", "") == "completed" || !result.value("ok", false)) nearHubTerminal = result;
        return result;
    }
    if (streaming.singleMode && (action == "appendSingle" || action == "finishSingle" ||
        action == "beginFragment" || action == "appendFragment" || action == "endFragment")) {
        if (streaming.failed) return error("IMPORT_FAILED_DISCARD_STAGING");
#if !defined(__EMSCRIPTEN__)
        if (streaming.asyncSingle) {
            const auto harvested = nearHubHarvest(streaming);
            if (!harvested.value("ok", false)) return harvested;
            if (!streaming.asyncSingle || streaming.singleFinishing) return error("INVALID_IMPORT_PHASE");
            if (streaming.asyncSingle->busy()) return error("IMPORT_BACKPRESSURE");
            if (action == "beginFragment" || action == "appendFragment" || action == "endFragment") {
                if ((action == "appendFragment") != !bytes.empty()) return error("INVALID_ARGUMENT");
                bool accepted = false;
                if (action == "beginFragment") accepted = streaming.asyncSingle->beginSource();
                else if (action == "appendFragment") accepted = streaming.asyncSingle->appendSource(std::move(bytes));
                else accepted = streaming.asyncSingle->endSource();
                if (!accepted) return error("IMPORT_BACKPRESSURE");
                return {{"ok", true}, {"phase", "scanning"}, {"processed", streaming.singleRows},
                        {"total", nullptr}, {"readyForInput", false}};
            }
            if (action == "appendSingle") {
                if (bytes.empty()) return error("INVALID_ARGUMENT");
                if (!streaming.asyncSingle->append(std::move(bytes)))
                    return error("IMPORT_BACKPRESSURE");
                return {{"ok", true}, {"phase", "scanning"}, {"processed", streaming.singleRows},
                        {"total", nullptr}, {"readyForInput", false}};
            }
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            if (!streaming.asyncSingle->finish()) return error("IMPORT_BACKPRESSURE");
            streaming.singleFinishing = true;
            return {{"ok", true}, {"phase", "planning"}, {"processed", streaming.singleRows}, {"total", nullptr}};
        }
#endif
        if (!streaming.single) return error("INVALID_IMPORT_PHASE");
        if (action != "appendSingle" && action != "finishSingle") return error("UNSUPPORTED");
        try {
            if (action == "appendSingle") {
                if (bytes.empty()) return error("INVALID_ARGUMENT");
                streaming.single->append(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                return {{"ok", true}, {"phase", "scanning"},
                        {"processed", streaming.single->rows()}, {"total", nullptr}};
            }
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            const auto plan = streaming.single->finish();
            const J encoded = J::parse(nearhub::encodeCommands(plan, streaming.font));
            streaming.steps = encoded.at("steps");
            streaming.report = encoded.at("report");
            streaming.single.reset();
            return {{"ok", true}, {"phase", "converting"}, {"processed", 0},
                    {"total", streaming.steps.size()}};
        } catch (const std::invalid_argument& exception) {
            streaming.failed = true;
            const std::string reason = exception.what();
            const bool safeCode = !reason.empty() && reason.size() <= 64 &&
                std::all_of(reason.begin(), reason.end(), [](char c) {
                    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
                });
            nearHubTerminal = {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                               {"cause", safeCode ? reason : "INVALID_INPUT"}, {"discardStaging", true}};
            return nearHubTerminal;
        } catch (...) {
            streaming.failed = true;
            nearHubTerminal = {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                               {"cause", "INTERNAL_FAILURE"}, {"discardStaging", true}};
            return nearHubTerminal;
        }
    }
    if (streaming.scan && action == "progress") {
        if (!bytes.empty()) return error("INVALID_ARGUMENT");
        return {{"ok", true}, {"phase", streaming.cancelled ? "cancelled" : streaming.failed ? "failed" :
                !streaming.scanFinished ? "scanning" : streaming.passActive ? "replaying" : "prepared"},
                {"pass", streaming.pass}, {"scannedRows", streaming.cancelled ? streaming.cancelledScanned : streaming.scan->scannedRows()},
                {"replayedRows", streaming.cancelled ? streaming.cancelledReplayed : streaming.scan->replayedRows()},
                {"totalRows", streaming.scanFinished ? J(streaming.totalRows) : J(nullptr)},
                {"processedSteps", streaming.processedSteps},
                {"skipped", streaming.cancelled ? streaming.cancelledSkipped : streaming.report.at("skipped").size()}};
    }
    if (streaming.scan && (action == "scanAppend" || action == "finishScan" ||
                           action == "beginPass" || action == "append" || action == "finishPass")) {
        if (streaming.failed) return error("IMPORT_FAILED_DISCARD_STAGING");
        try {
            if (action == "scanAppend") {
                if (streaming.scanFinished || bytes.empty()) return error("INVALID_IMPORT_PHASE");
                streaming.scan->append(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                if (!streaming.scan->hasExplicitOrdinals()) throw std::invalid_argument("SOURCE_ORDINAL_REQUIRED");
                return {{"ok", true}, {"phase", "scanning"},
                        {"processed", streaming.scan->scannedRows()}, {"total", nullptr}};
            }
            if (action == "finishScan") {
                if (!bytes.empty() || streaming.scanFinished) return error("INVALID_IMPORT_PHASE");
                const auto result = streaming.scan->finish();
                // Runtime staging currently has no independent canonical-memory
                // budget; fail before creating objects rather than admit an
                // arbitrarily large document under the scanner's higher cap.
                if (result.rows > 10000) throw std::invalid_argument("PAGE_ROW_LIMIT");
                streaming.totalRows = result.rows;
                streaming.scanFinished = true;
                return {{"ok", true}, {"phase", "prepared"}, {"processed", result.rows},
                        {"total", result.rows}, {"plannedErased", result.erasedIds.size()},
                        {"missingConnectors", result.missingConnectors}};
            }
            if (action == "beginPass") {
                if (!bytes.empty() || !streaming.scanFinished || streaming.passActive || streaming.pass >= 4)
                    return error("INVALID_IMPORT_PHASE");
                streaming.scan->beginReplay();
                streaming.passActive = true;
                return {{"ok", true}, {"phase", "replaying"}, {"pass", streaming.pass},
                        {"total", streaming.totalRows}};
            }
            if (action == "append") {
                if (!streaming.passActive || bytes.empty()) return error("INVALID_IMPORT_PHASE");
                if (!streaming.pending.is_null() || streaming.next != streaming.steps.size())
                    return error("IMPORT_BACKPRESSURE");
                const auto part = streaming.scan->verifyReplay(
                    std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                const auto emit = static_cast<nearhub::EmitPhase>(streaming.pass + 1);
                const J commands = J::parse(nearhub::encodeCommands(part, streaming.font, emit));
                streaming.steps = commands.at("steps");
                streaming.next = 0;
                for (const auto& skipped : commands.at("report").at("skipped"))
                    streaming.report["skipped"].push_back(skipped);
                auto& degradations = streaming.report["degradations"];
                for (const auto& reason : part.degradations)
                    if (std::find(degradations.begin(), degradations.end(), J(reason)) == degradations.end())
                        degradations.push_back(reason);
                if (streaming.pass != 2) streaming.converted += part.elements.size();
                return {{"ok", true}, {"phase", "converting"}, {"pass", streaming.pass},
                        {"batchSteps", streaming.steps.size()}, {"processedSteps", streaming.processedSteps},
                        {"replayedRows", streaming.scan->replayedRows()}, {"totalRows", streaming.totalRows},
                        {"skipped", streaming.report.at("skipped").size()}};
            }
            if (!bytes.empty() || !streaming.passActive || !streaming.pending.is_null() ||
                streaming.next != streaming.steps.size()) return error("IMPORT_BACKPRESSURE");
            streaming.scan->finishReplay();
            streaming.passActive = false;
            ++streaming.pass;
            if (streaming.pass == 4) {
                auto report = streaming.report;
                report["converted"] = streaming.converted;
                const auto processed = streaming.processedSteps;
                nearHubCompleted = true;
                nearHubImport.reset();
                return {{"ok", true}, {"phase", "completed"}, {"processed", processed}, {"report", report}};
            }
            return {{"ok", true}, {"phase", "prepared"}, {"pass", streaming.pass},
                    {"total", streaming.totalRows}};
        } catch (const std::invalid_argument& exception) {
            streaming.failed = true;
            const std::string reason = exception.what();
            const bool safeCode = !reason.empty() && reason.size() <= 64 &&
                std::all_of(reason.begin(), reason.end(), [](char c) {
                    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
                });
            return {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                    {"cause", safeCode ? reason : "INVALID_INPUT"}, {"discardStaging", true}};
        } catch (...) {
            streaming.failed = true;
            return {{"ok", false}, {"code", "IMPORT_FAILED_DISCARD_STAGING"},
                    {"cause", "INTERNAL_FAILURE"}, {"discardStaging", true}};
        }
    }
    if (!bytes.empty()) return error("IMPORT_NOT_ACTIVE");
    if (action == "cancel") {
        nearHubImport->failed = true;
        nearHubImport->cancelled = true;
        if (nearHubImport->single) { nearHubImport->single->cancel(); nearHubImport->single.reset(); }
#if !defined(__EMSCRIPTEN__)
        if (nearHubImport->asyncSingle) { nearHubImport->asyncSingle->cancel(); nearHubImport->asyncSingle.reset(); }
#endif
        if (nearHubImport->scan) {
            nearHubImport->cancelledScanned = nearHubImport->scan->scannedRows();
            nearHubImport->cancelledReplayed = nearHubImport->scan->replayedRows();
            nearHubImport->cancelledSkipped = nearHubImport->report.at("skipped").size();
            nearHubImport->scan->cancel();
            nearHubImport->steps = J::array();
            nearHubImport->targets = J::object();
            nearHubImport->report = {{"skipped", J::array()}};
        }
        return {{"ok", true}, {"phase", "cancelled"}, {"discardStaging", true}};
    }
    if (action != "step")
        return error("INVALID_IMPORT_ACTION");
    auto& s = *nearHubImport;
    if (s.failed)
        return error("IMPORT_FAILED_DISCARD_STAGING");
    if (!s.pending.is_null()) {
        J receipt = s.pending;
        receipt["command"] = "pendingReceipt";
        receipt = dispatch("pendingReceipt", receipt, {});
        if (!receipt.value("ok", false)) {
            s.failed = true;
            return error("IMPORT_FAILED_DISCARD_STAGING");
        }
        if (!receipt.value("done", false))
            return {{"ok", true},
                    {"phase", "waiting"},
                    {"processed", s.next},
                    {"total", s.steps.size()},
                    {"pendingToken", s.pending}};
        s.pending = nullptr;
        if (s.scan || s.singleMode) s.processedSteps += s.pendingSteps; // pending receipt is now terminal
        s.pendingSteps = 0;
    }
    if (s.next == s.steps.size()) {
#if defined(__EMSCRIPTEN__)
        if (s.externalPlan && !s.externalPlanDone)
            return {{"ok", true}, {"phase", "readyForChunk"},
                    {"processed", s.processedSteps}, {"total", nullptr}};
#endif
#if !defined(__EMSCRIPTEN__)
        if (s.asyncSingle) return {{"ok", true}, {"phase", "planning"},
                                   {"processed", s.processedSteps}, {"total", nullptr}};
#endif
        if (s.scan) return {{"ok", true}, {"phase", "readyForBatch"}, {"pass", s.pass},
                            {"processed", s.processedSteps}, {"totalRows", s.totalRows}};
        J report = s.report;
        nearHubCompleted = true;
        nearHubImport.reset();
        return {{"ok", true}, {"phase", "completed"}, {"report", std::move(report)}};
    }
    struct ExecutionScope {
        bool& flag;
        explicit ExecutionScope(bool& value) : flag(value) {
            flag = true;
        }
        ~ExecutionScope() {
            flag = false;
        }
    } scope(nearHubExecuting);
    J result;
    std::size_t consumed = 1;
    std::vector<std::string> batchSources;
    bool measuredShape = false;
    const auto stepStarted = std::chrono::steady_clock::now();
    try {
        // Coalesce only adjacent native shapes with exactly the same complete
        // appearance; sticky notes, other styles and layers are barriers.
        if (s.steps.at(s.next).at("method") == "shape" && s.next > 0 &&
            s.steps.at(s.next - 1).at("method") == "appearance") {
            measuredShape = true;
            const auto& appearance = s.steps.at(s.next - 1).at("args");
            std::vector<runtime::ShapeCreateRequest> requests;
            for (std::size_t index = s.next; index < s.steps.size() && requests.size() < s.shapeBatchLimit;) {
                const auto& step = s.steps.at(index);
                if (step.at("method") != "shape") break;
                const auto& args = step.at("args");
                runtime::ShapeCreateRequest request{};
                request.content.shape_kind = args.at("kind").get<std::uint32_t>();
                request.content.width = args.at("width").get<double>();
                request.content.height = args.at("height").get<double>();
                request.transform.tx = args.at("x").get<double>();
                request.transform.ty = args.at("y").get<double>();
                requests.push_back(request);
                batchSources.push_back(args.at("sourceId").get<std::string>());
                consumed = index - s.next + 1;
                if (index + 2 >= s.steps.size() || s.steps.at(index + 1).at("method") != "appearance" ||
                    s.steps.at(index + 1).at("args") != appearance) break;
                index += 2;
            }
            if (requests.size() > 1) {
                const auto batch = runtime::RuntimePlatformAccess::createNearHubShapeBatch(*owner, requests);
                result = {{"ok", batch.state != runtime::ConnectorCommandState::kRejected},
                          {"objectIds", J::array()}};
                for (const auto id : batch.objectIds) result["objectIds"].push_back(hexId(id));
                if (batch.state == runtime::ConnectorCommandState::kPending)
                    result["pendingToken"] = pendingTicket(batch.pendingSerial);
            } else {
                batchSources.clear();
                result = nearHubExecute(s.steps.at(s.next));
            }
        } else result = nearHubExecute(s.steps.at(s.next));
    } catch (...) {
        s.failed = true;
        return error("IMPORT_FAILED_DISCARD_STAGING");
    }
    if (!result.value("ok", false)) {
        s.failed = true;
        J failure = {{"ok", false},
                     {"code", "IMPORT_STEP_FAILED"},
                     {"discardStaging", true},
                     {"cause", result.value("code", std::string("UNKNOWN"))}};
        if (result.contains("status"))
            failure["status"] = result.at("status");
        if (result.contains("reason"))
            failure["reason"] = result.at("reason");
        if (result.contains("receipt") && result.at("receipt").contains("status"))
            failure["status"] = result.at("receipt").at("status");
        return failure;
    }
    if (measuredShape) {
        const auto elapsed = std::chrono::steady_clock::now() - stepStarted;
        if (elapsed > std::chrono::milliseconds(8)) {
            s.shapeBatchLimit = std::max<std::size_t>(1, s.shapeBatchLimit / 2); s.fastShapeBatches = 0;
        } else if (elapsed < std::chrono::milliseconds(2)) {
            if (++s.fastShapeBatches >= 4) {
                s.shapeBatchLimit = std::min<std::size_t>(32, s.shapeBatchLimit * 2); s.fastShapeBatches = 0;
            }
        } else s.fastShapeBatches = 0;
    }
    const auto& completedStep = s.steps.at(s.next);
    if (!batchSources.empty()) {
        if (!result.contains("objectIds") || result.at("objectIds").size() != batchSources.size()) {
            s.failed = true;
            return error("MISSING_IMPORTED_IDENTITY");
        }
        for (std::size_t i = 0; i < batchSources.size(); ++i)
            if (!s.restrictTargets || s.requiredTargets.contains(batchSources[i]))
                s.targets[batchSources[i]] = result.at("objectIds").at(i);
    } else if (completedStep.at("method") == "shape" || completedStep.at("method") == "sticky") {
        if (!result.contains("objectId")) {
            s.failed = true;
            return error("MISSING_IMPORTED_IDENTITY");
        }
        const auto sourceId = completedStep.at("args").at("sourceId").get<std::string>();
        if (!s.restrictTargets || s.requiredTargets.contains(sourceId))
            s.targets[sourceId] = result.at("objectId");
    }
    s.next += consumed;
    if ((s.scan || s.singleMode) && !result.contains("pendingToken")) s.processedSteps += consumed;
    J out = {
        {"ok", true}, {"phase", "converting"}, {"processed", s.next}, {"total", s.steps.size()}};
    if (result.contains("pendingToken")) {
        s.pending = result.at("pendingToken");
        s.pendingSteps = consumed;
        out["pendingToken"] = s.pending;
    }
    return out;
}

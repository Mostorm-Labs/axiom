#define NOMINMAX
#include <axiom/axiom.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <windows.h>

using J = axiom::Json;
static void require(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
int main() {
    const auto parent = CreateWindowExW(0,
                                        L"STATIC",
                                        L"Axiom bridge test",
                                        WS_OVERLAPPEDWINDOW,
                                        0,
                                        0,
                                        800,
                                        600,
                                        nullptr,
                                        nullptr,
                                        GetModuleHandleW(nullptr),
                                        nullptr);
    if (!parent)
        return 2;
    try {
        axiom::Options options{parent};
        {
            axiom::Options diagnostic{parent};
            diagnostic.open = {{"diagnostics", {{"cacheProfile", "unlimited"}}}};
            axiom::Runtime runtime(diagnostic);
            const auto state = runtime.invoke("diagnostics", {{"action", "readCacheProfile"}}).value.at("value");
            require(state.at("profile") == "unlimited" && state.at("limits").at("optionalBytes").is_null() &&
                        state.at("limits").at("sharedBytes").is_null() && state.at("limits").at("entryBytes").is_null(),
                    "Windows consumer reads the configured cache profile");
            const auto camera = runtime.state().at("camera");
            runtime.setPanConstraint(false, true);
            runtime.control("pan", {{"x", 40}, {"y", 25}});
            const auto moved = runtime.state().at("camera");
            require(moved.at("x") == camera.at("x") &&
                        moved.at("y") == camera.at("y").get<double>() - 25,
                    "Windows pan constraint");
            runtime.setCanvasBounds(100.f);
            runtime.setCanvasBounds();
            runtime.setPanConstraint(true, true);
            require(runtime.close(), "close diagnostic Runtime");
        }
        options.open = {{"documentId", "11112222333344445555666677778888"}};
        axiom::Runtime a(options);
        require(a.resourceManifest().at("entries").empty(), "new Runtime already contains resources");
        const auto startupFonts = a.listFonts();
        require(std::count_if(startupFonts.begin(), startupFonts.end(),
                    [](const auto& font) { return font.at("loaded") == true; }) == 2,
                "Windows startup faces are unavailable");
        (void)a.textIntent(0, {{"x",24},{"y",24}});
        const auto fontGeneration = a.state().at("generation");
        unsigned chunks = 0, bindings = 0;
        axiom::FontLoadOptions fontOptions;
        fontOptions.onProgress = [&](const axiom::FontLoadProgress& progress) {
            if (progress.phase == axiom::FontLoadProgress::Phase::binding) ++bindings;
            else ++chunks;
        };
        const auto managed = a.loadFont("noto-sans-cjk-sc", fontOptions);
        require(managed.at("fontId") == "0202fc00000000000000000000000000" &&
                    chunks > 1 && bindings == 1 && a.state().at("generation") == fontGeneration &&
                    a.state().at("canUndo") == false && a.resourceManifest().at("entries").empty() &&
                    a.textSnapshot().at("phase") == 1,
                "Windows managed font was not bound outside canonical history");
        require(a.loadFont("noto-sans-cjk-sc", fontOptions) == managed && bindings == 1 &&
                    a.loadFonts().at("loaded").empty(), "Windows redundant font load");
        (void)a.textIntent(2);
        wchar_t executable[32768]{};
        const auto length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
        require(length != 0 && length < std::size(executable), "cannot locate host font fixture");
        const auto directory = std::filesystem::path(executable).parent_path();
        std::ifstream fontFile(directory / L"share/axiom/fonts/Excalifont/Excalifont-Regular.ttf", std::ios::binary);
        const std::vector<uint8_t> fontBytes{std::istreambuf_iterator<char>(fontFile), {}};
        require(!fontBytes.empty(), "cannot read host font fixture");
        const auto font = a.importFont(fontBytes);
        require(font.at("family") == "Excalifont", "host font family differs");
        const auto resources = a.resourceManifest();
        require(resources.at("entries").size() == 1 &&
                resources.at("entries").front().at("resourceId") == font.at("fontId"),
                "external data owner cannot enumerate the imported font");
        const auto resourceToken = resources.at("entries").front().at("token");
        require(a.readResourceBytes(resourceToken) == fontBytes,
                "external data owner cannot retrieve the imported font bytes");
        a.attachData({{"capacity", 2}});
        std::vector<J> metadata;
        std::vector<std::vector<uint8_t>> operations;
        unsigned states = 0;
        int reentry = 0;
        const auto listener = a.subscribe(
            AXIOM_EVENT_OPERATION | AXIOM_EVENT_STATE,
            [&](uint32_t kind, const J& event, std::span<const uint8_t> bytes) {
                if (kind == AXIOM_EVENT_STATE) {
                    ++states;
                    return;
                }
                metadata.push_back(event);
                operations.emplace_back(bytes.begin(), bytes.end());
                axiom_buffer output = 0;
                reentry = axiom_call(
                    a.handle(), "{\"command\":\"state\"}", 19, nullptr, 0, &output, nullptr);
                require(output == 0, "reentry allocated output");
            });
        a.dispatchEvents();
        require(states == 1, "initial shell event missing");
        a.createSticky({{"objectId", "00000000000000000000000000004001"}, {"size", 80}});
        a.createSticky(
            {{"objectId", "00000000000000000000000000004002"}, {"size", 80}, {"x", 100}});
        require(metadata.empty(), "callback ran during canonical command");
        a.dispatchEvents();
        require(metadata.size() == 2 && reentry == AXIOM_REENTRANT,
                "operation dispatch/reentry failed");
        require(metadata[0].at("operationId") != metadata[1].at("operationId"),
                "operation IDs lost");
        require(metadata[0].at("commit") != metadata[1].at("commit"), "commit order lost");
        const auto before = a.state();
        bool rejected = false;
        try {
            a.createSticky({{"objectId", "00000000000000000000000000004003"}, {"size", 80}});
        } catch (const axiom::Error&) {
            rejected = true;
        }
        require(rejected && a.state() == before,
                "full publication queue mutated canonical/history");
        a.reportOperationStatus(metadata.back(), 3, 1);
        require(a.state().at("lastCommit").at("localDurable") == 3,
                "Axis status not wired to real owner");
        bool foreign = false;
        auto wrong = metadata.back();
        wrong["binding"] = "18446744073709551615";
        try {
            a.reportOperationStatus(wrong, 3, 3);
        } catch (const axiom::Error&) {
            foreign = true;
        }
        require(foreign, "foreign status accepted");
        axiom::Runtime replica(options);
        require(replica.importFont(fontBytes).at("fontId") == font.at("fontId"),
            "same host font bytes yielded a different identity");
        const auto replicaResources=replica.resourceManifest();
        require(replicaResources.at("entries").front().at("token").at("instance")!=resourceToken.at("instance"),
            "resource instance identities collide");
        bool wrongResource=false;
        try { (void)replica.readResourceBytes(resourceToken); } catch(const axiom::Error&){wrongResource=true;}
        require(wrongResource,"foreign resource completion accepted");
        J batch = J::array();
        for (std::size_t i = 0; i < operations.size(); ++i)
            batch.push_back(
                {{"operationId", metadata[i].at("operationId")}, {"bytes", operations[i]}});
        batch.push_back(batch[0]);
        batch.push_back(
            {{"operationId", "00000000000000000000000000000001"}, {"bytes", operations[0]}});
        batch.push_back(
            {{"operationId", "00000000000000000000000000000002"}, {"bytes", J::array({255})}});
        replica.attachData();
        const auto outcomes = replica.applyRemoteBatch(batch);
        require(outcomes.size() == 5 && outcomes[0].at("ok") == true &&
                    outcomes[1].at("ok") == true && outcomes[2].at("ok") == true &&
                    outcomes[3].at("ok") == false && outcomes[4].at("ok") == false,
                "mixed remote batch outcomes wrong");
        require(!outcomes[2].contains("commit"), "duplicate remote minted a commit");
        require(replica.state().at("objects") == 2 && replica.dataStatus().at("pending") == 0,
                "remote echoed locally");
        axiom::Runtime recovered(options);recovered.attachData();
        const auto replayed=recovered.invoke("replayBatch",{{"packets",batch}}).value.at("value");
        require(replayed[0].at("source")==4 && replayed[1].at("source")==4 &&
                recovered.state().at("objects")==2 && !recovered.state().at("canUndo").get<bool>() &&
                recovered.dataStatus().at("pending")==0,"local replay was remote/echoed/recorded as History");
        require(recovered.close(),"replay close failed");
        const auto checkpoint=a.snapshot({{"generation",a.state().at("generation")},
            {"documentRevision","1"},{"recoveryFrontier",{8,1,16,1,24,1}}});
        auto restoreOptions=options;
        restoreOptions.open["restore"]={{"documentRevision","1"},
            {"recoveryFrontier",{8,1,16,1,24,1}},
            {"checkpointDigest",checkpoint.value.at("checkpointDigest")},{"resourceBinding","55"}};
        restoreOptions.snapshot=checkpoint.bytes;
        axiom::Runtime restored(restoreOptions);restored.attachData();
        std::vector<J> restoredMetadata;
        const auto restoredListener=restored.subscribe(AXIOM_EVENT_OPERATION,
            [&](uint32_t,const J& event,std::span<const uint8_t>){restoredMetadata.push_back(event);});
        restored.createSticky({{"objectId","00000000000000000000000000006101"},{"size",80}});
        restored.undo();restored.redo();restored.dispatchEvents();
        require(restoredMetadata.size()==3 && restored.state().at("objects")==3,
            "restored edit/History failed");
        for (size_t i=0;i<restoredMetadata.size();++i) {
            for (const auto& old:metadata)
                require(old.at("operationId")!=restoredMetadata[i].at("operationId"),"recovery reused checkpoint OperationId");
            for (size_t j=0;j<i;++j)
                require(restoredMetadata[j].at("operationId")!=restoredMetadata[i].at("operationId"),"Undo/Redo reused OperationId");
        }
        restored.unsubscribe(restoredListener);restored.releaseOperations(restoredMetadata.back());
        require(restored.close(),"restored owner close failed");
        a.unsubscribe(listener);
        const auto count = metadata.size();
        require(!a.close(), "close silently dropped retained operations");
        const auto barrierState=a.state();
        const auto closingCanvas=static_cast<HWND>(a.window());
        SendMessageW(closingCanvas,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(250,250));
        SendMessageW(closingCanvas,WM_LBUTTONUP,0,MAKELPARAM(300,300));
        require(a.state()==barrierState,"native input continued through close barrier");
        a.releaseOperations(metadata.back());
        a.reportOperationStatus(metadata.front(), 3, 3);
        a.releaseOperations(metadata.front()); // idempotent older custody release
        require(a.dataStatus().at("pending") == 0, "custody release failed");
        a.dispatchEvents();
        require(metadata.size() == count, "callback after unsubscribe");
        const auto closing = a.state();
        rejected = false;
        try {
            a.undo();
        } catch (const axiom::Error&) {
            rejected = true;
        }
        require(rejected && a.state() == closing, "canonical mutation after close barrier");
        require(a.close() && replica.close(), "drained close failed");
        // Real existing Undo/Redo must also reserve publication capacity.
        axiom::Runtime history(options);
        history.attachData({{"capacity", 1}});
        history.createSticky({{"objectId", "00000000000000000000000000005001"}, {"size", 80}});
        auto packet = history.nextOperation();
        const auto historyBefore = history.state();
        rejected = false;
        try {
            history.undo();
        } catch (const axiom::Error&) {
            rejected = true;
        }
        require(rejected && history.state() == historyBefore, "Undo bypassed queue admission");
        history.ink();
        const auto canvas = static_cast<HWND>(history.window());
        SendMessageW(canvas, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 30));
        SendMessageW(canvas, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 100));
        SendMessageW(canvas, WM_LBUTTONUP, 0, MAKELPARAM(100, 100));
        require(history.state().at("objects") == 1 && history.state().at("activeContacts") == 0,
                "native input bypassed pressure or retained a contact");
        history.select(); // rejected Brush publication must cancel its transient session
        history.releaseOperations(packet.value.at("value"));
        history.undo();
        packet = history.nextOperation();
        require(packet.value.at("value").at("source") == 2, "Undo source missing");
        history.releaseOperations(packet.value.at("value"));
        history.redo();
        packet = history.nextOperation();
        history.releaseOperations(packet.value.at("value"));
        require(history.state().at("objects") == 1 && history.close(), "History changed by bridge");
        axiom::Runtime byteLimit(options);byteLimit.attachData({{"byteCapacity",1}});
        const auto beforeBytes=byteLimit.state();rejected=false;
        try {byteLimit.createSticky({{"objectId","00000000000000000000000000007001"},{"size",80}});}
        catch(const axiom::Error&){rejected=true;}
        require(rejected && byteLimit.state()==beforeBytes && byteLimit.close(),"byte admission mutated canonical state");
        axiom::Runtime retry(options);
        retry.attachData();
        unsigned attempts = 0;
        const auto retried = retry.subscribe(
            AXIOM_EVENT_OPERATION, [&](uint32_t, const J&, std::span<const uint8_t>) {
                if (++attempts == 1)
                    throw std::runtime_error("application queue unavailable");
            });
        retry.createSticky({{"objectId", "00000000000000000000000000006001"}, {"size", 80}});
        rejected = false;
        try {
            retry.dispatchEvents();
        } catch (const axiom::Error&) {
            rejected = true;
        }
        require(rejected && retry.dataStatus().at("pending") == 1, "listener failure lost custody");
        retry.dispatchEvents();
        require(attempts == 2, "listener retry skipped its failed cursor");
        retry.unsubscribe(retried);
        auto retained = retry.nextOperation();
        retry.releaseOperations(retained.value.at("value"));
        require(retry.close(), "retry close failed");
        std::puts("PASS ShellAxisBridge: deferred subscription, identity, custody, overload, "
                  "status, mixed remote, no-echo, close, Undo/Redo");
        DestroyWindow(parent);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        DestroyWindow(parent);
        return 1;
    }
}

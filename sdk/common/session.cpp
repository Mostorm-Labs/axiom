#include "canvas/runtime/internal/runtime_platform_access.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
#include "canvas/foundation/internal/frame_timing.hpp"
#include "canvas/foundation/internal/worker_status_metrics.hpp"
namespace g5 = canvas::foundation::internal::g5;
#include "session.hpp"
#include "managed_fonts.hpp"
#include "importers/nearhub/nearhub_legacy.hpp"
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT) && !defined(__EMSCRIPTEN__)
#include "importers/nearhub/async_single.hpp"
#endif

#include "data_port.hpp"

#include <algorithm>
#include <atomic>
#include <canvas/control/build_info.hpp>
#include <canvas/text/section_title.hpp>
#include <canvas/semantic/codec.hpp>
#include <cmath>
#include <chrono>
#include <cstring>
#if defined(AXIOM_ENABLE_FRAME_TIMING)
#include <cstdio>
#endif
#include <map>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif
using namespace canvas;
namespace {
using BackgroundMode = foundation::BackgroundMode;
constexpr std::pair<BackgroundMode, std::string_view> kBackgroundModes[] = {
    {BackgroundMode::kPlain, "plain"}, {BackgroundMode::kDots, "dots"},
    {BackgroundMode::kGrid, "grid"}, {BackgroundMode::kParchment, "parchment"},
    {BackgroundMode::kNotebook, "notebook"},
};

// This gate covers the SDK command boundary, including commands that would
// otherwise report a generic receipt failure. The Runtime also enforces its
// immutable local-write admission independently of this transport.
bool readOnlyCommandAllowed(const std::string& command, const sdk::Json& j, bool selection) {
    static const std::set<std::string> safe = {
        "close", "state", "frame", "resize", "lose", "pointer", "hover", "presets",
        "selection", "cancelSelection", "background", "boardColorMode", "touchPolicy", "readBoardOverview", "readSection",
        "readSceneIndex", "readPlainText", "readTextObject", "readShape", "readRoundStroke",
        "readSimpleConnector", "readSelectedShapeType", "readInkBrush", "queryObjects",
        "exportImage", "snapshot", "data", "resource", "remote", "remoteBatch", "replay",
        "replayBatch", "cpuPending", "cpuWorkerGrant", "pendingReceipt", "diagnostics", "fonts"
    };
    if (safe.contains(command)) return true;
    if (command == "control") {
        const auto kind = j.value("kind", std::string{});
        if (kind == "pan" || kind == "zoom" || kind == "fit" || kind == "panConstraint" || kind == "canvasBounds") return true;
        if (kind == "tool") return j.value("value", -1) == 3 || (selection && j.value("value", -1) == 1);
        return selection && kind == "selectionMode";
    }
    if (command == "section") {
        const auto action = j.value("action", -1);
        return selection && action >= 6 && action <= 9;
    }
    const auto action = j.value("action", std::string{});
    if (command == "multi") return action == "read" || action == "values" || action == "permission";
    if (command == "clipboard") return action == "copy";
    if (command == "text") return action == "snapshot" || action == "fonts" || action == "fontStatus" || action == "readCreationDefaults";
    if (command == "appearance") return action == "read" || action == "readDefaults";
    if (command == "connector") return action == "read" || action == "readDefaults";
    if (command == "image") return action == "read" || action == "readCrop";
    if (command == "table" || command == "sticky" || command == "vectorPath") return action == "read";
    return false;
}

struct Lifecycle {
    runtime::RuntimeComposition* owner = nullptr;
    runtime::RuntimeComposition& composition() {
        return *owner;
    }
    runtime::RuntimeFacade& facade() {
        return owner->controlFacade();
    }
};
struct TextInstance {
    Lifecycle lifecycle;
    std::uint64_t request = 0, lastTextIntent = 0;
    bool importBlocked = false;
};
thread_local TextInstance* activeText = nullptr;
std::atomic<std::uint64_t> nextDataBinding{1};
TextInstance* instance(std::uintptr_t h) {
    return h == 1 && activeText && activeText->lifecycle.owner ? activeText : nullptr;
}
} // namespace
#include "text_bridge.inl"
namespace canvas::sdk {
constexpr auto kMaxCreationPreset = static_cast<std::uint32_t>(runtime::CanvasCreationPreset::kParallelogram);

namespace {
#if defined(__EMSCRIPTEN__)
bool runnableErase(const interaction::CpuPendingEraseStatus& cpu) noexcept {
    // Contacts, waiting workers and other edits stay on their normal path.
    return cpu.pending && cpu.enabled && !cpu.suspended && !cpu.requestReady && cpu.head &&
           (cpu.state == "PreparingLocalQuery" || cpu.state == "OwnerExactConfirmation" ||
            cpu.state == "OwnerExactReady" || cpu.state == "PreparingAtomicCommit");
}
#endif
using CacheProfile = runtime::DiagnosticCacheProfile;
constexpr std::pair<std::string_view, CacheProfile> kCacheProfiles[]{
    {"low", CacheProfile::kLow}, {"medium", CacheProfile::kMedium},
    {"high", CacheProfile::kHigh}, {"higher", CacheProfile::kHigher},
    {"extreme", CacheProfile::kExtreme}, {"maximum", CacheProfile::kMaximum},
    {"ultra", CacheProfile::kUltra}, {"unlimited", CacheProfile::kUnlimited},
};

std::optional<CacheProfile> startupCacheProfile(const Json& options) {
    if (options.contains("diagnosticCacheProfile"))
        throw std::invalid_argument("Use diagnostics.cacheProfile");
    const auto diagnostics = options.find("diagnostics");
    if (diagnostics == options.end()) return std::nullopt;
    if (!diagnostics->is_object()) throw std::invalid_argument("Expected diagnostics options");
    if (diagnostics->empty()) return std::nullopt;
    const auto profile = diagnostics->find("cacheProfile");
    if (diagnostics->size() == 1 && profile != diagnostics->end() && profile->is_string()) {
        const std::string_view profileName = profile->get_ref<const std::string&>();
        for (const auto& [name, id] : kCacheProfiles)
            if (profileName == name) return id;
    }
    throw std::invalid_argument("Invalid diagnostics.cacheProfile");
}
} // namespace

void validateStartupDiagnostics(const Json& options) {
    (void)startupCacheProfile(options);
}

void validateTransportEnums(const Json& j) {
    const auto bounded = [](const Json& value, uint64_t max) {
        if (!value.is_number_integer() || value.get<uint64_t>() > max)
            throw std::invalid_argument("integer range");
    };
    const auto command = j.at("command").get<std::string>();
    if (command == "control") {
        const auto kind = j.at("kind").get<std::string>();
        if (kind == "tool")
            bounded(j.at("value"), 4);
        else if (kind == "shape")
            bounded(j.at("value"), kMaxCreationPreset);
        else if (kind == "selectionMode")
            bounded(j.at("value"), 2);
        else if (kind == "fit")
            bounded(j.value("target", Json(0)), 2);
        else if (kind == "preset")
            bounded(j.at("revision"), 0xffffffffULL);
    } else if (command == "multi") {
        const auto action = j.at("action").get<std::string>();
        if (action == "permission")
            bounded(j.at("mode"), 2);
        else if (action != "read" && action != "values" && action != "set" && action != "width")
            throw std::invalid_argument("multi action");
    } else if (command == "text" && j.value("action", std::string{}) == "intent")
        bounded(j.at("intent").at("kind"), 15);
    else if (command == "textEdit" || command == "textInput")
        bounded(j.at("kind"), 6);
    else if (command == "section")
        bounded(j.at("action"), static_cast<unsigned>(runtime::SectionAction::kSetTitleEditor));
    else if (command == "pointer")
        bounded(j.at("phase"), 3);
}
class Session::Impl {
    FontTransport fonts;
  public:
    using J = Json;
    std::unique_ptr<runtime::RuntimeComposition> owner;
    std::optional<CacheProfile> cacheProfile;
    std::unique_ptr<SessionPlatform> adapter;
    std::map<std::pair<std::uint64_t, std::uint64_t>, input::PointerKey> contacts;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> contactTimes;
    std::uint64_t sequence = 0;
    bool lost = false;
    bool openedFromSnapshot = false;
    bool initialBackgroundAllowed = false;
    static foundation::DocumentBackground parseDocumentBackground(const J& value) {
        if (!value.is_object() || value.size()!=3 || !value.contains("mode") ||
            !value.contains("color") || !value.contains("patternColor")) throw std::invalid_argument("background fields");
        const auto mode=std::ranges::find(kBackgroundModes,value.at("mode").get<std::string>(),
            &std::pair<BackgroundMode,std::string_view>::second);
        if (mode==std::end(kBackgroundModes)) throw std::invalid_argument("background mode");
        const auto color=[](const J& input) {
            if (!input.is_array() || input.size()!=4) throw std::invalid_argument("background color");
            std::array<float,4> output{};
            for (unsigned i=0;i<4;++i) {
                if (!input[i].is_number()) throw std::invalid_argument("background component");
                const auto n=input[i].get<double>();
                if (!std::isfinite(n) || n<0 || n>1) throw std::invalid_argument("background range");
                output[i]=static_cast<float>(n);
            }
            return output;
        };
        foundation::DocumentBackground result; result.mode=mode->first;
        result.color=color(value.at("color")); result.patternColor=color(value.at("patternColor"));
        if (value.at("color")[3].get<double>()!=1.0 || !foundation::validDocumentBackground(result))
            throw std::invalid_argument("background must be opaque");
        return result;
    }
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
    bool nearHubApiAccess = false;
#endif
    std::vector<std::uint8_t> outputBytes;
    TextInstance textInstance;
    SessionCallbacks callbacks;
    DataPort dataPort;
    const std::uint64_t dataBinding = nextDataBinding++;
    const std::thread::id thread = std::this_thread::get_id();
    void notifyOperation(const std::uint8_t* data, std::size_t size) noexcept {
        if (callbacks.operation)
            callbacks.operation(callbacks.context, data, size);
    }
    void notifyDeliveryFailure() noexcept {
        if (callbacks.deliveryError)
            callbacks.deliveryError(callbacks.context);
    }
    static void localOperation(void* context,
                               const semantic::Operation& op,
                               const semantic::CanonicalCommitRecord& record) noexcept {
        auto& self = *static_cast<Impl*>(context);
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
        // A staging document is not a stream of published edits. Its final
        // result is consumed through a validated snapshot after import.
        if (self.nearHubImport) { self.dataPort.prepared.clear(); return; }
#endif
        if (self.dataPort.attached) {
            const auto* packet = self.dataPort.commit(op, record);
            if (!packet) {
                self.notifyDeliveryFailure();
                return;
            }
            self.notifyOperation(packet->bytes.data(), packet->bytes.size());
            return;
        }
        if(!self.dataPort.prepared.empty()&&self.dataPort.prepared.front().id==op.id){
            const auto& bytes=self.dataPort.prepared.front().bytes;self.notifyOperation(bytes.data(),bytes.size());self.dataPort.prepared.clear();return;
        }
        if (!self.callbacks.operation) return;
        try {
            auto encoded = semantic::SemanticCodec::encodeProtobufOperation(op);
            if (!encoded.ok()) {
                self.notifyDeliveryFailure();
                return;
            }
            self.notifyOperation(encoded.bytes.data(), encoded.bytes.size());
        } catch (...) {
            self.notifyDeliveryFailure();
        }
    }
    static bool preparePublication(void* context,
                                   std::span<const semantic::Operation> ops) noexcept {
        return static_cast<Impl*>(context)->dataPort.prepare(ops);
    }
    static bool prepareEncodedPublication(void* context,const semantic::Operation& op,std::span<const std::uint8_t> bytes)noexcept{
        auto& self = *static_cast<Impl*>(context);
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
        if (self.nearHubImport) return !self.dataPort.attached;
#endif
        if (!self.dataPort.attached && op.kind() == semantic::OperationKind::kAddStroke) {
            // A detached legacy subscriber has no pre-commit custody requirement.
            // If the optional packet copy cannot be kept, localOperation encodes on delivery.
            if (!self.callbacks.operation) return true;
            if (!self.dataPort.prepareEncoded(op, bytes)) return self.dataPort.prepare({&op, 1});
            return true;
        }
        return self.dataPort.prepareEncoded(op, bytes);
    }
    static void abortPublication(void* context) noexcept {
        static_cast<Impl*>(context)->dataPort.prepared.clear();
    }
    static runtime::RuntimeComposition::OperationDataStatus
    operationStatus(void* context,
                    const semantic::OperationId& id,
                    const semantic::CanonicalCommitStamp& stamp) noexcept {
        const auto* p = static_cast<Impl*>(context)->dataPort.find(id, stamp);
        return p ? runtime::RuntimeComposition::OperationDataStatus{p->durable, p->synced}
                 : runtime::RuntimeComposition::OperationDataStatus{};
    }
    J packet(const DataPort::Packet& p) const {
        return {{"version", 1},
                {"binding", std::to_string(dataBinding)},
                {"operationId", hexId(p.id.value())},
                {"documentId", hexId(p.document.value())},
                {"kind", p.kind},
                {"source", p.source},
                {"beforeGeneration", std::to_string(p.before)},
                {"afterGeneration", std::to_string(p.after)},
                {"commit",
                 {{"runtimeEpoch", std::to_string(p.stamp.runtime_epoch.value())},
                  {"ordinal", std::to_string(p.stamp.ordinal.value())}}},
                {"localDurable", p.durable},
                {"cloudSynced", p.synced}};
    }
    J dataStatus() const {
        J latest = nullptr;
        if (const auto* p = dataPort.latest())
            latest = packet(*p);
        return {{"attached", dataPort.attached},
                {"closing", dataPort.closing},
                {"fault", dataPort.fault},
                {"pending", dataPort.retained.size()},
                {"pendingBytes", dataPort.retainedBytes},
                {"capacity", dataPort.maxPackets},
                {"byteCapacity", dataPort.maxBytes},
                {"latest", latest},
                {"statusCapacity", 4096},
                {"statusRecords", dataPort.receipts.size()},
                {"releasedOrdinal", std::to_string(dataPort.released.stamp.ordinal.value())}};
    }
    static J error(const char* code) {
        return {{"ok", false}, {"code", code}};
    }
    static std::uint32_t unsignedValue(const J& j, std::uint32_t max) {
        if (!j.is_number_integer())
            throw std::invalid_argument("integer required");
        const auto n = j.get<std::uint64_t>();
        if (n > max)
            throw std::invalid_argument("integer range");
        return static_cast<std::uint32_t>(n);
    }
    static std::vector<std::uint8_t> byteArray(const J& j) {
        if (!j.is_array() || j.size() > 1048576)
            throw std::invalid_argument("byte array");
        std::vector<std::uint8_t> result;
        result.reserve(j.size());
        for (const auto& v : j)
            result.push_back(static_cast<std::uint8_t>(unsignedValue(v, 255)));
        return result;
    }
    static J ids(const std::vector<foundation::ObjectId>& values) {
        J out = J::array();
        for (auto id : values)
            out.push_back(hexId(id));
        return out;
    }
    static std::vector<foundation::ObjectId> parseIds(const J& values) {
        std::vector<foundation::ObjectId> out;
        for (const auto& id : values)
            out.push_back(rawId(id));
        return out;
    }
    static J stampJson(const runtime::MultiSelectionStamp& s) {
        return {std::to_string(s.runtimeInstance),
                std::to_string(s.lifetimeGeneration),
                std::to_string(s.attachmentEpoch),
                std::to_string(s.selectionRevision),
                std::to_string(s.semanticGeneration),
                std::to_string(s.sceneGeneration),
                std::to_string(s.sceneRevision),
                std::to_string(s.permissionRevision)};
    }
    static runtime::MultiSelectionStamp parseStamp(const J& j) {
        if (!j.is_array() || j.size() != 8)
            throw std::invalid_argument("stamp");
        return {decimal(j[0]),
                decimal(j[1]),
                decimal(j[2]),
                decimal(j[3]),
                decimal(j[4]),
                decimal(j[5]),
                decimal(j[6]),
                decimal(j[7])};
    }
    static semantic::ColorValue color(const J& j) {
        auto c = j.get<std::array<float, 4>>();
        return {c[0], c[1], c[2], c[3]};
    }
    static J colorJson(semantic::ColorValue c) {
        return {c.r, c.g, c.b, c.a};
    }
    static J appearanceValues(const runtime::AppearanceValues& v) {
        static constexpr const char* fills[]={"none","solid","hachure","crosshatch"};
        return {{"enabled",v.enabled},{"roughness",v.roughness},{"seed",v.seed?J(std::to_string(v.seed)):J(nullptr)},{"styleVersion",1},
          {"fillKind",fills[static_cast<unsigned>(v.fillKind)]},{"fill",colorJson(v.fill)},{"stroke",colorJson(v.stroke)},
          {"cornerRadius",v.cornerRadius},{"angle",v.angle},{"gap",v.gap},{"hatchWidth",v.hatchWidth},{"strokeWidth",v.strokeWidth},{"strokeEnabled",v.strokeEnabled},{"opacity",v.opacity},{"dash",v.dash},{"dashOffset",v.dashOffset},{"strokeCap",v.strokeCap}};
    }
    static runtime::AppearancePatch appearancePatch(const J& j) {
        if(!j.is_object())throw std::invalid_argument("appearance patch");
        const std::set<std::string> fields{"cornerRadius","enabled","roughness","reseed","fillKind","fill","angle","gap","hatchWidth","stroke","strokeEnabled","strokeWidth","opacity","dash","dashOffset","strokeCap"};
        for(const auto& f:j.items())if(!fields.contains(f.key()))throw std::invalid_argument("appearance field");
        const auto number=[](const J& value){if(!value.is_number()||!std::isfinite(value.get<double>()))throw std::invalid_argument("appearance number");return value.get<double>();};
        runtime::AppearancePatch p;
        if(j.contains("enabled"))p.enabled=j.at("enabled").get<bool>();
        if(j.contains("strokeEnabled"))p.strokeEnabled=j.at("strokeEnabled").get<bool>();
        if(j.contains("reseed"))p.reseed=j.at("reseed").get<bool>();
        if(j.contains("cornerRadius"))p.cornerRadius=number(j.at("cornerRadius"));
        if(j.contains("roughness"))p.roughness=number(j.at("roughness"));
        if(j.contains("angle"))p.angle=number(j.at("angle"));
        if(j.contains("gap"))p.gap=number(j.at("gap"));
        if(j.contains("hatchWidth"))p.hatchWidth=number(j.at("hatchWidth"));
        if(j.contains("strokeWidth"))p.strokeWidth=number(j.at("strokeWidth"));
        if(j.contains("opacity"))p.opacity=number(j.at("opacity"));
        if(j.contains("dashOffset"))p.dashOffset=number(j.at("dashOffset"));
        if(j.contains("strokeCap"))p.strokeCap=static_cast<semantic::StrokeCap>(unsignedValue(j.at("strokeCap"), 3));
        if(j.contains("fill"))p.fill=color(j.at("fill"));if(j.contains("stroke"))p.stroke=color(j.at("stroke"));
        if(j.contains("dash")){if(!j.at("dash").is_array()||j.at("dash").size()>64)throw std::invalid_argument("dash");p.dash=std::vector<double>{};for(const auto& n:j.at("dash"))p.dash->push_back(number(n));}
        if(j.contains("fillKind")){const auto f=j.at("fillKind").get<std::string>();if(f=="none")p.fillKind=runtime::AppearanceFill::kNone;else if(f=="solid")p.fillKind=runtime::AppearanceFill::kSolid;else if(f=="hachure")p.fillKind=runtime::AppearanceFill::kDiagonal;else if(f=="crosshatch")p.fillKind=runtime::AppearanceFill::kCrosshatch;else throw std::invalid_argument("fill kind");}
        return p;
    }
    static J propertyJson(const semantic::PropertyValue& value) {
        return std::visit(
            [](const auto& v) -> J {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, bool>)
                    return {{"type", "boolean"}, {"value", v}};
                else if constexpr (std::is_same_v<T, float>)
                    return {{"type", "float"}, {"value", v}};
                else if constexpr (std::is_same_v<T, semantic::ColorValue>)
                    return {{"type", "color"}, {"value", colorJson(v)}};
                else if constexpr (std::is_same_v<T, semantic::FillStyleValue>) {
                    if(const auto* p=std::get_if<semantic::PatternFillV1>(&v))return {{"type","patternFill"},{"value",{{"version",p->version},{"color",colorJson(p->color)},{"kind",static_cast<unsigned>(p->kind)},{"angle",p->angle},{"gap",p->gap},{"width",p->width}}}};
                    const auto* fill = std::get_if<semantic::SolidFill>(&v);
                    return {{"type", "fill"},
                            {"value", fill ? colorJson(fill->color) : J(nullptr)}};
                } else if constexpr (std::is_same_v<T, semantic::StrokeStyleValue>) {
                    const auto* s = std::get_if<semantic::SolidStroke>(&v);
                    if (!s)
                        return {{"type", "stroke"}, {"value", nullptr}};
                    J j = {{"color", colorJson(s->color)}, {"width", s->width}, {"cap", s->cap}};
                    if (const auto* m = std::get_if<semantic::MiterJoin>(&s->join))
                        j["join"] = {{"kind", "miter"}, {"limit", m->limit}};
                    else
                        j["join"] = {{"kind",
                                      std::holds_alternative<semantic::RoundJoin>(s->join)
                                          ? "round"
                                          : "bevel"}};
                    if (const auto* d = std::get_if<semantic::DashPattern>(&s->dash))
                        j["dash"] = {{"segments", d->segments}, {"offset", d->offset}};
                    else
                        j["dash"] = nullptr;
                    return {{"type", "stroke"}, {"value", j}};
                } else if constexpr(std::is_same_v<T,semantic::CornerStyleV1>)
                    return {{"type","cornerStyle"},{"value",{{"version",v.version},{"radius",v.radius}}}};
                else if constexpr(std::is_same_v<T,semantic::SketchStyleV1>)
                    return {{"type","sketchStyle"},{"value",{{"version",v.version},{"seed",std::to_string(v.seed)},{"roughness",v.roughness},{"enabled",v.enabled}}}};
                else
                    return {{"type",
                             std::is_same_v<T, semantic::BlendModeValue> ? "blend" : "decoration"},
                            {"value", v}};
            },
            value);
    }
    static semantic::PropertyValue parseProperty(const J& j) {
        const auto type = j.at("type").get<std::string>();
        const auto& v = j.at("value");
        if (type == "boolean")
            return v.get<bool>();
        if (type == "float")
            return v.get<float>();
        if (type == "color")
            return color(v);
        if (type == "fill") {
            if (v.is_null())
                return semantic::FillStyleValue{semantic::NoFill{}};
            return semantic::FillStyleValue{semantic::SolidFill{color(v)}};
        }
        if(type=="patternFill") {
            if(!v.is_object()||v.size()!=6)throw std::invalid_argument("pattern fill");
            return semantic::FillStyleValue{semantic::PatternFillV1{static_cast<std::uint32_t>(unsignedValue(v.at("version"),1)),color(v.at("color")),static_cast<semantic::PatternKind>(unsignedValue(v.at("kind"),2)),v.at("angle").get<double>(),v.at("gap").get<double>(),v.at("width").get<double>()}};
        }
        if (type == "blend")
            return static_cast<semantic::BlendModeValue>(unsignedValue(v, 1));
        if (type == "decoration")
            return static_cast<semantic::ConnectorDecorationValue>(unsignedValue(v, 2));
        if (type == "stroke") {
            if (v.is_null())
                return semantic::StrokeStyleValue{semantic::NoStroke{}};
            semantic::SolidStroke s;
            s.color = color(v.at("color"));
            s.width = v.at("width");
            s.cap = static_cast<semantic::StrokeCap>(unsignedValue(v.at("cap"), 3));
            const auto& join = v.at("join");
            const auto kind = join.at("kind").get<std::string>();
            if (kind == "miter")
                s.join = semantic::MiterJoin{join.at("limit")};
            else if (kind == "round")
                s.join = semantic::RoundJoin{};
            else if (kind == "bevel")
                s.join = semantic::BevelJoin{};
            else
                throw std::invalid_argument("join");
            if (!v.at("dash").is_null())
                s.dash =
                    semantic::DashPattern{v.at("dash").at("segments").get<std::vector<double>>(),
                                          v.at("dash").at("offset")};
            return semantic::StrokeStyleValue{s};
        }
        throw std::invalid_argument("property type");
    }
    J tokenJson(const runtime::ResourceBindingToken& t) const {
        return {{"resourceId", hexId(t.resourceId)},
                {"documentBinding", std::to_string(t.documentBinding)},
                {"providerEpoch", std::to_string(t.providerEpoch)},
                {"resourceVersion", std::to_string(t.resourceVersion)},
                {"expectedSha256", t.expectedSha256},
                {"requestId", std::to_string(t.requestId)},
                {"lifetimeGeneration", std::to_string(t.lifetimeGeneration)},
                {"instance",std::to_string(dataBinding)}};
    }
    runtime::ResourceBindingToken parseResourceToken(const J& j) const {
        if (decimal(j.at("instance"))!=dataBinding) throw std::invalid_argument("foreign resource instance");
        return {rawId(j.at("resourceId")),
                decimal(j.at("documentBinding")),
                decimal(j.at("providerEpoch")),
                decimal(j.at("resourceVersion")),
                j.at("expectedSha256"),
                decimal(j.at("requestId")),
                decimal(j.at("lifetimeGeneration"))};
    }
    static semantic::ConnectorEndpoint endpoint(const J& j) {
        semantic::ConnectorEndpoint e;
        if(!j.is_object())throw std::invalid_argument("connector endpoint");
        if (j.contains("point")) {
            if(j.size()!=1||!j.at("point").is_array()||j.at("point").size()!=2)throw std::invalid_argument("free endpoint");
            auto p=j.at("point").get<std::array<double,2>>();
            if(!std::isfinite(p[0])||!std::isfinite(p[1]))throw std::invalid_argument("free endpoint");
            e.value=semantic::FreePointEndpoint{{p[0],p[1]}};
        } else {
            semantic::AttachedEndpoint a;a.target_object_id=rawId(j.at("objectId"));
            if(a.target_object_id.isZero() || j.size()!=1+std::size_t(j.contains("port")||j.contains("hint")))throw std::invalid_argument("attached endpoint");
            if(j.contains("port")){
                const auto port=unsignedValue(j.at("port"),4);if(!port)throw std::invalid_argument("port");a.anchor=semantic::StablePortAnchor{port};
            } else if(j.contains("hint")){
                if(!j.at("hint").is_array()||j.at("hint").size()!=2)throw std::invalid_argument("perimeter hint");
                const auto q=j.at("hint").get<std::array<double,2>>();
                if(!(q[0]>=0&&q[0]<=1&&q[1]>=0&&q[1]<=1))throw std::invalid_argument("perimeter hint");
                a.anchor=semantic::AutoPerimeterAnchor{semantic::Vec2{q[0],q[1]}};
            } else a.anchor=semantic::AutoPerimeterAnchor{};
            e.value=a;
        }
        return e;
    }
    static J endpointJson(const semantic::ConnectorEndpoint& e) {
        if (const auto* f = std::get_if<semantic::FreePointEndpoint>(&e.value))
            return {{"point", {f->point.x, f->point.y}}};
        const auto& a = std::get<semantic::AttachedEndpoint>(e.value);
        J j = {{"objectId", hexId(a.target_object_id)}};
        if (const auto* p = std::get_if<semantic::StablePortAnchor>(&a.anchor))
            j["port"] = p->port_id;
        else if(const auto& hint=std::get<semantic::AutoPerimeterAnchor>(a.anchor).hint)
            j["hint"]={hint->x,hint->y};
        return j;
    }
    static J imageContent(const semantic::ImageContent& c) {
        const auto r = c.source_rect.value_or(semantic::NormalizedRect{0, 0, 1, 1});
        return {{"resourceId", hexId(c.resource_id.value)},
                {"width", c.width},
                {"height", c.height},
                {"intrinsicWidth", c.intrinsic_width},
                {"intrinsicHeight", c.intrinsic_height},
                {"sourceRect", {r.x, r.y, r.width, r.height}}};
    }
    runtime::RuntimeFacade& facade() {
        if (!owner)
            throw std::runtime_error("CLOSED");
        return owner->controlFacade();
    }
    runtime::CanvasTargetKey target() {
        const auto t = facade().mountedCanvasTargets();
        if (t.empty())
            throw std::runtime_error("NOT_READY");
        return t.front();
    }
    J pendingTicket(std::uint64_t serial) {
        const auto pending=runtime::RuntimePlatformAccess::pendingLocalValue(*owner);
        return {{"runtimeInstance",std::to_string(pending.owner[0])},{"lifetimeGeneration",std::to_string(pending.owner[1])},{"serial",std::to_string(serial)}};
    }
    J receipt(const runtime::CanvasControlRequest& r) {
        G5_SCOPE(g5Control,g5::Tag::control_result,g5::Purpose::input);
        auto& f = facade();
        const auto queued = f.submitCanvasControl(r);
        if (queued.state != runtime::ProductControlState::kQueued || !owner->ownerPump())
            return error("ADMISSION_REJECTED");
        const auto done = f.canvasControlReceipt({r.clientId, r.requestId});
        if (!done)
            return error("RECEIPT_MISSING");
        G5_OBSERVE(g5::Kind::Admission,g5::Tag::control_result,true,r.clientId,r.requestId,static_cast<unsigned>(r.payload.kind),r.target.runtimeEpoch,r.target.viewId,r.target.viewEpoch,r.target.attachmentEpoch,static_cast<unsigned>(done->state),static_cast<unsigned>(done->error),done->appliedRevision);
        J result = {{"ok",
                     done->state == runtime::CanvasControlReceiptState::kApplied ||
                         done->state == runtime::CanvasControlReceiptState::kDuplicate},
                    {"code", "COMMAND_REJECTED"},
                    {"state", done->state},
                    {"error", done->error},
                    {"requestId", std::to_string(r.requestId)},
                    {"revision", std::to_string(done->appliedRevision)}};
        if(done->state==runtime::CanvasControlReceiptState::kQueued){result["ok"]=true;result["pendingToken"]=pendingTicket(done->pendingSerial);result["pendingToken"]["control"]=J{{"clientId",std::to_string(r.clientId)},{"requestId",std::to_string(r.requestId)}};result.erase("revision");}
        if (done->section) {
            const auto& s = *done->section;
            result["section"] = {{"objectId", hexId(s.objectId)},
                                 {"operationId", hexId(s.operationId)},
                                 {"generation", std::to_string(s.semanticGeneration)},
                                 {"canonical", s.canonical},
                                 {"projection", s.projection},
                                 {"failure", s.failure}};
        }
        return result;
    }
    runtime::CanvasControlRequest request() {
        runtime::CanvasControlRequest r;
        r.target = target();
        r.clientId = 0x4A53;
        r.requestId = ++sequence;
        return r;
    }
    J pendingState() {
        const auto value=runtime::RuntimePlatformAccess::pendingLocalValue(*owner);J intents=J::array();
        for(const auto& intent:value.intents){J dependencies=J::array();for(auto n:intent.dependencies)dependencies.push_back(std::to_string(n));intents.push_back({{"token",{{"runtimeInstance",std::to_string(intent.token[0])},{"lifetimeGeneration",std::to_string(intent.token[1])},{"serial",std::to_string(intent.token[2])}}},{"kind",intent.kind},{"phase",intent.phase},{"objectIds",ids(intent.objects)},{"dependsOn",dependencies}});}
        return {{"revision",std::to_string(value.revision)},{"intents",intents},{"selection",{{"selected",ids(value.selected)},{"primary",value.selected.empty()?J(nullptr):J(hexId(value.selected.front()))},{"bounds",value.bounds?J(*value.bounds):J(nullptr)}}}};
    }
    J state() {
        const auto s = facade().readCanvasControlSnapshot(target());
        const auto selected = facade().readSelectionSummary();
        const auto m = owner->surfaceMetrics();
        const auto o = owner->hostObservation();
        const auto text = facade().readTextEditor();
        const auto table = facade().readTable();
        static constexpr const char* modes[] = {"view", "inspect", "edit"};
        J result = {
            {"pending",pendingState()},
            {"documentId", hexId(*owner->documentId())},
            {"target", jsonTarget(s.target)},
            {"generation", std::to_string(s.semanticGeneration)},
            {"selectionRevision", std::to_string(s.selectionRevision)},
            {"tool", s.tool},
            {"selectionMode", s.selectionAcquisitionMode},
            {"creationMode", s.creationMode},
            {"shape", s.creationPreset},
            {"eraserMode", s.eraserMode},
            {"eraserDiameter", s.eraserDiameterLogicalPx},
            {"inkStrokeCount", s.inkStrokeCount},
            {"objects", o ? o->objectCount : 0},
            {"activeContacts", contacts.size() + adapter->activeContacts()},
            {"selected", ids(selected.roots)},
            {"primary", hexId(selected.primary)},
            {"canUndo", s.canUndo},
            {"canRedo", s.canRedo},
            {"text",
             {{"phase", text.phase},
              {"session", std::to_string(text.token.session)},
              {"sequence", std::to_string(text.nextInputSequence)},
              {"composition", std::to_string(text.composition)},
              {"selection", {text.selection.start, text.selection.length}}}},
            {"lastCommit",
             {{"operationId", hexId(s.lastAppliedOperation.value_or(foundation::ObjectId{}))},
              {"runtimeEpoch", std::to_string(s.appliedCommitEpoch)},
              {"ordinal", std::to_string(s.appliedCommitOrdinal)},
              {"presentedGeneration", std::to_string(s.presentedSemanticGeneration)},
              {"localDurable", s.axisLocalDurable},
              {"cloudSynced", s.axisCloudSynced}}},
            {"data", dataStatus()},
            {"table",{{"objectId",hexId(table.object)},{"rowId",hexId(table.row)},{"columnId",hexId(table.column)}}},
            {"camera",
             {{"scale", s.cameraScale}, {"x", s.cameraTranslationX}, {"y", s.cameraTranslationY}}},
            {"surface",
             {{"available", m && m->available},
              {"width", m ? m->logicalWidth : 0},
              {"height", m ? m->logicalHeight : 0}}}};
        if (adapter->supportsInteractionMode())
            result["interactionMode"] = modes[runtime::RuntimePlatformAccess::interactionMode(*owner)];
        return result;
    }
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
#include "importers/nearhub/nearhub_import.inl"
#endif
    J dispatch(const std::string& command, const J& j, std::vector<std::uint8_t> bytes) {
        using K = runtime::CanvasControlPayloadKind;
        if (command == "version") {
            const auto b = runtime::readRuntimeBuildInfo();
            J result = {{"ok", true},
                    {"apiVersion", 1},
                    {"features", {{"objectClipboard", 1}, {"livePartialErase", 1}, {"shellAxis", 1}, {"resourceCustody", 1}, {"documentBackground", 1}, {"paperBackground", 1}, {"imageExport", 1}, {"table", 1}, {"tableBulkEdit", 1}, {"sketchStyle",1}, {"patternFill",1}, {"appearancePreview",1}, {"sketchExtended",1}, {"vectorPath",1}, {"roundedCorners",1}, {"fontFallback",2}, {"fontImport",1}, {"managedFonts",1}, {"inkV2",1}, {"compactStroke",1}, {"materialInk",1}, {"simulatedPressure",1}, {"devicePressure",1}, {"laserTransient",1}, {"programmaticInk",1}, {"flowchart",1}, {"textCreationDefaults",1},{"templateTextDefaults",1},{"shapeTypeChange",1},{"shapeCreationPreviewOpacity",1},{"stickyCreationPreviewOpacity",1}, {"diagnosticCacheProfiles",1}, {"diagnosticCacheUsage",1}, {"inkPreviewColor",1}, {"inkPreviewHold",1}, {"clearInk",1}, {"boardColorMode",1}, {"panConstraint",1}, {"canvasBounds",1}}},
                    {"sdkVersion", AXIOM_SDK_VERSION},
                    {"sdkSemver", AXIOM_SDK_SEMVER},
                    {"version", AXIOM_SDK_SEMVER},
                    {"buildNumber", AXIOM_SDK_BUILD_NUMBER},
                    {"sourceRevision", b.sourceRevision},
                    {"dirty", b.dirty},
                    {"platform", b.platform}};
#if defined(__EMSCRIPTEN__)
            result["features"]["interactionMode"] = 1;
            result["features"]["quickConnectorAppearance"] = 1;
            result["features"]["initialDocumentBackground"] = 1;
#endif
            if (adapter->annotationOverlay()) result["features"]["windowsAnnotationOverlay"] = 1;
            if (const auto nativeInk = adapter->annotationNativeInk())
                result["features"]["windowsAnnotationNativeInk"] = *nativeInk ? 1 : 0;
            if (const auto presenter = adapter->annotationInkPresenter())
                result["features"]["windowsAnnotationInkPresenter"] = *presenter ? 1 : 0;
            if (const auto roundInk = adapter->windowsRoundInk())
                result["features"]["windowsRoundInk"] = *roundInk ? 1 : 0;
            if (const auto boardInk = adapter->windowsBoardInkPreview())
                result["features"]["windowsBoardInkPreview"] = *boardInk ? 1 : 0;
            if (adapter->windowsRoundInk() || adapter->windowsBoardInkPreview() || adapter->annotationInkPresenter())
                result["features"]["windowsInkPreview"] = 1;
            if (adapter->windowsBoardInkPreview() || adapter->annotationInkPresenter())
                result["features"]["windowsInkPreviewEvents"] = 1;
            result["features"]["nativeTextInput"] = 1;
            result["features"]["programmaticShapes"] = 1;
            result["features"]["scenePatchAtomic"] = 1;
            result["features"]["programmaticText"] = 1;
            result["features"]["programmaticTransform"] = 1;
            result["features"]["programmaticDelete"] = 1;
            result["features"]["programmaticQuery"] = 1;
            result["features"]["programmaticGroup"] = 1;
            result["features"]["programmaticStyle"] = 1;
            result["features"]["programmaticOrder"] = 1;
            result["features"]["programmaticCell"] = 1;
            result["features"]["programmaticImage"] = 1;
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
            result["features"]["nearhubLegacyImport"] = 1;
#else
            result["features"]["nearhubLegacyImport"] = 0;
#endif
            return result;
        }
        if (command == "open") {
            if (owner)
                return error("ALREADY_OPEN");
            const auto mode = adapter->supportsInteractionMode()
                ? j.value("interactionMode", std::string{"edit"}) : std::string{"edit"};
            if (mode != "view" && mode != "inspect" && mode != "edit")
                return error("INVALID_ARGUMENT");
            try {
                cacheProfile = startupCacheProfile(j);
            } catch (const std::invalid_argument& e) {
                return {{"ok", false}, {"code", "INVALID_ARGUMENT"}, {"message", e.what()}};
            }
            owner = std::make_unique<runtime::RuntimeComposition>();
            bool opened = false;
            if (j.contains("restore")) {
                const auto& v = j.at("restore");
                runtime::DocumentRestoreRequest r;
                r.bytes = bytes;
                r.expectedDocumentId = rawId(j.at("documentId"));
                r.documentRevision = decimal(v.at("documentRevision"));
                r.recoveryFrontier = byteArray(v.at("recoveryFrontier"));
                r.checkpointDigest = byteArray(v.at("checkpointDigest"));
                r.resourceBinding = decimal(v.at("resourceBinding"));
                opened =
                    owner->openDocumentFromSnapshot(r) == runtime::DocumentRestoreStatus::kRestored;
            } else
                opened = owner->openDocument(rawId(j.at("documentId")));
            if (!opened) {
                owner.reset();
                return error("OPEN_REJECTED");
            }
            const auto modeValue = mode == "view" ? 0U : mode == "inspect" ? 1U : 2U;
            if (adapter->supportsInteractionMode() &&
                !runtime::RuntimePlatformAccess::configureInteractionMode(*owner, modeValue)) {
                owner.reset();
                return error("OPEN_REJECTED");
            }
            if (cacheProfile &&
                !runtime::RuntimePlatformAccess::configureDiagnosticCache(*owner, *cacheProfile)) {
                owner.reset();
                return error("DIAGNOSTIC_CACHE_REJECTED");
            }
            openedFromSnapshot = j.contains("restore");
            initialBackgroundAllowed = !openedFromSnapshot;
            textInstance.lifecycle.owner = owner.get();
            auto bound = adapter->open(*owner, j);
            if (!bound.value("ok", false))
                return bound;
            if (j.contains("initialResources")) {
                if (j.contains("restore"))
                    return error("RESOURCE_STARTUP_CONFLICT");
                const auto& spec = j.at("initialResources");
                semantic::ResourceManifest manifest;
                manifest.manifest_revision = decimal(spec.at("revision"));
                for (const auto& e : spec.at("entries")) {
                    semantic::ResourceManifestEntry entry;
                    entry.resource_id = semantic::ResourceId{rawId(e.at("resourceId"))};
                    entry.resource_kind =
                        static_cast<semantic::ResourceKind>(unsignedValue(e.at("kind"), 3));
                    entry.resource_revision = decimal(e.at("revision"));
                    entry.content_hash = e.at("sha256");
                    entry.byte_length = decimal(e.at("byteLength"));
                    entry.decode_version = unsignedValue(e.at("decodeVersion"), 0xFFFFFFFFU);
                    entry.layout_version = unsignedValue(e.at("layoutVersion"), 0xFFFFFFFFU);
                    entry.metadata = byteArray(e.at("metadata"));
                    manifest.entries.push_back(std::move(entry));
                }
                if (!owner->bindInitialResourceManifest(manifest, decimal(spec.at("binding"))))
                    return error("RESOURCE_MANIFEST_REJECTED");
            }
            if (!bindStartupFonts(*owner)) return error("FONT_STARTUP_FAILED");
            for (unsigned source = 1; source <= 3; ++source)
                if (!owner->registerSource(source))
                    return error("INPUT_SOURCE_FAILED");
            if (!owner->setLocalOperationCallbacks(
                    localOperation, this, preparePublication, abortPublication, operationStatus))
                return error("CALLBACK_FAILED");
            if(!runtime::RuntimePlatformAccess::setPreparedEncodedPublication(*owner,prepareEncodedPublication))return error("ENCODED_CALLBACK_FAILED");
            return {{"ok", true}, {"apiVersion", 1}};
        }
        if (!owner)
            return error("CLOSED");
#if defined(__EMSCRIPTEN__)
        if (command == "temporaryOverlay") {
            auto& core = runtime::RuntimePlatformAccess::core(*owner);
            const auto action = j.at("action").get<std::string>();
            if (action == "create") {
                const auto id = core.createTemporaryLayer();
                return id ? J{{"ok",true},{"layer",std::to_string(*id)}} : error("CAPACITY");
            }
            const auto id = decimal(j.at("layer"));
            if (action == "dispose") { core.disposeTemporaryLayer(id); return {{"ok",true}}; }
            interaction::OverlayResult result = interaction::OverlayResult::invalid;
            if (action == "clear") result = core.clearTemporaryLayer(id);
            else if (action == "visible") result = core.setTemporaryLayerVisible(id,j.at("visible").get<bool>());
            else if (action == "remove") result = core.removeTemporaryOverlay(id,j.at("id").get<std::string>());
            else if (action == "set") {
                const auto& v = j.at("value");
                interaction::OverlayValue value;
                value.id = v.at("id").get<std::string>();
                value.color = v.at("color").get<std::uint32_t>();
                if (v.contains("label")) value.label = v.at("label").get<std::string>();
                const auto type = v.at("type").get<std::string>();
                if (type == "bounds") {
                    const auto& b = v.at("bounds");
                    value.content = interaction::OverlayRange{{b.at("left").get<double>(),b.at("top").get<double>(),
                                                                b.at("right").get<double>(),b.at("bottom").get<double>()}};
                } else if (type == "cursor") {
                    const auto& p = v.at("position");
                    value.content = interaction::OverlayCursor{{p.at("x").get<double>(),p.at("y").get<double>()}};
                } else if (type == "highlight") {
                    interaction::OverlayHighlight highlight;
                    for (const auto& object : v.at("ids")) highlight.ids.push_back(rawId(object.get<std::string>()));
                    value.content = std::move(highlight);
                } else return {{"ok",true},{"status","invalid"}};
                result = core.setTemporaryOverlay(id,std::move(value));
            }
            const char* status = result == interaction::OverlayResult::accepted ? "accepted" :
                                 result == interaction::OverlayResult::inactive ? "inactive" : "invalid";
            return {{"ok",true},{"status",status}};
        }
#endif
#if defined(AXIOM_TOUCH_ACCEPTANCE_DIAGNOSTICS)
        if(command=="__touchAcceptance") {
            if(j.size()!=1 || !bytes.empty())return error("INVALID_ARGUMENT");
            const auto facts=runtime::RuntimePlatformAccess::touchDiagnostics(*owner);
            J diagnosticContacts=J::array();
            for(const auto& row:facts.contacts) {
                const char* kind=row.kind==interaction::TouchContactKind::kPen?"pen":
                    row.kind==interaction::TouchContactKind::kFinger?"finger":
                    row.kind==interaction::TouchContactKind::kPalm?"palm":"other";
                diagnosticContacts.push_back({{"source",std::to_string(row.sample.key.source)},
                    {"pointer",std::to_string(row.sample.key.pointer)},
                    {"generation",std::to_string(row.sample.key.generation)},
                    {"width",row.sample.contact.width},{"height",row.sample.contact.height},
                    {"geometryAvailable",row.sample.contact.available},
                    {"classification",row.classified?J(kind):J(nullptr)},
                    {"action",row.action},{"writing",row.writing}});
            }
            return {{"ok",true},{"value",{{"contacts",std::move(diagnosticContacts)},
                    {"writers",facts.writers},{"erasers",facts.erasers},{"unit","screen-logical-px"}}}};
        }
#endif
        const auto interactionMode = runtime::RuntimePlatformAccess::interactionMode(*owner);
        if (interactionMode != 2 && !readOnlyCommandAllowed(command, j, interactionMode == 1))
            return error("PERMISSION_DENIED");
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
        if (command == "legacyImport") {
            if (!nearHubApiAccess) return error("UNSUPPORTED");
            if (dataPort.closing) return error("DOCUMENT_CLOSING");
            return nearHubCommand(j, std::move(bytes));
        }
        if (nearHubImport && !nearHubExecuting && command != "state" && command != "frame" &&
            command != "cpuPending" && command != "cpuWorkerGrant" && command != "pendingReceipt" &&
            command != "resize" && command != "lose" && command != "close")
            return error("IMPORT_IN_PROGRESS");
#endif
        if (command == "diagnostics") {
            const auto action = j.value("action", std::string{});
            if (action == "readInkPreviewHoldMs" || action == "setInkPreviewHoldMs") {
                if (!bytes.empty()) return error("INVALID_ARGUMENT");
                if (action == "setInkPreviewHoldMs") {
                    const auto ms = j.find("ms");
                    if (ms == j.end() || !ms->is_number_integer() || *ms < 0 || *ms > 1000)
                        return error("INVALID_ARGUMENT");
                    if (!runtime::RuntimePlatformAccess::setInkPreviewHoldMs(*owner, ms->get<std::uint32_t>()))
                        return error("REJECTED");
                }
                return {{"ok", true}, {"value", runtime::RuntimePlatformAccess::readInkPreviewHoldMs(*owner)}};
            }
            if (action == "readInkPreviewColor" || action == "setInkPreviewColor") {
                if (!bytes.empty()) return error("INVALID_ARGUMENT");
                if (action == "setInkPreviewColor") {
                    const auto color = j.find("color");
                    if (color == j.end()) return error("INVALID_ARGUMENT");
                    std::optional<runtime::RgbaColor> fixed;
                    if (!color->is_null()) {
                        if (!color->is_array() || color->size() != 4) return error("INVALID_ARGUMENT");
                        std::array<float, 4> channels{};
                        for (std::size_t i = 0; i < channels.size(); ++i) {
                            if (!(*color)[i].is_number()) return error("INVALID_ARGUMENT");
                            const double channel = (*color)[i].get<double>();
                            if (!std::isfinite(channel) || channel < 0.0 || channel > 1.0)
                                return error("INVALID_ARGUMENT");
                            channels[i] = static_cast<float>(channel);
                        }
                        fixed = runtime::RgbaColor{channels[0], channels[1], channels[2], channels[3]};
                    }
                    if (!runtime::RuntimePlatformAccess::setInkPreviewColor(*owner, fixed))
                        return error("REJECTED");
                }
                const auto color = runtime::RuntimePlatformAccess::readInkPreviewColor(*owner);
                J value = color ? J::array({color->r, color->g, color->b, color->a}) : J(nullptr);
                return {{"ok", true}, {"value", std::move(value)}};
            }
            if (action == "readCacheUsage") {
                if (!bytes.empty()) return error("INVALID_ARGUMENT");
                const auto [canonical, preview] = runtime::RuntimePlatformAccess::readDiagnosticCacheUsage(*owner);
                return {{"ok", true}, {"value", {{"canonicalBytes", std::to_string(canonical)},
                                                {"previewBytes", std::to_string(preview)}}}};
            }
            if (action != "readCacheProfile")
                return error("UNSUPPORTED");
            const auto limits = runtime::RuntimePlatformAccess::readDiagnosticCacheLimits(*owner);
            const auto asValue = [](const auto& limit) -> J { return limit ? J(*limit) : J(nullptr); };
            auto supported = J::array();
            std::string_view profile = "default";
            for (const auto& [name, id] : kCacheProfiles) {
                supported.push_back(name);
                if (cacheProfile == id) profile = name;
            }
            return {{"ok", true}, {"value", {{"profile", profile}, {"supportedProfiles", std::move(supported)},
                    {"limits", {{"optionalBytes", asValue(limits.optionalBytes)},
                                {"sharedBytes", asValue(limits.sharedBytes)},
                                {"entryBytes", asValue(limits.entryBytes)}}}}}};
        }
        if (command == "data") {
            const auto action = j.at("action").get<std::string>();
            if (action == "attach") {
                if (!dataPort.attached) {
                    const auto cap = j.value("capacity", std::size_t{1024});
                    const auto byteCap = j.value("byteCapacity", std::size_t{32 * 1024 * 1024});
                    if (cap == 0 || cap > 4096 || byteCap == 0 || byteCap > 134217728)
                        return error("INVALID_CAPACITY");
                    dataPort.maxPackets = cap;
                    dataPort.maxBytes = byteCap;
                    dataPort.attached = true;
                }
                return {{"ok", true}, {"value", dataStatus()}};
            }
            if (action == "status")
                return {{"ok", true}, {"value", dataStatus()}};
            if (!dataPort.attached)
                return error("DATA_NOT_ATTACHED");
            const auto identity = [&](const J& p) {
                if (decimal(p.at("binding")) != dataBinding)
                    throw std::invalid_argument("foreign data binding");
                if (p.at("version")!=1 || rawId(p.at("documentId"))!=*owner->documentId())
                    throw std::invalid_argument("invalid publication document/version");
                const auto& c = p.at("commit");
                return std::pair{semantic::OperationId{rawId(p.at("operationId"))},
                                 semantic::CanonicalCommitStamp{
                                     semantic::RuntimeEpoch{decimal(c.at("runtimeEpoch"))},
                                     semantic::CommitOrdinal{decimal(c.at("ordinal"))}}};
            };
            if (action == "next") {
                std::uint64_t ordinal = dataPort.released.stamp.ordinal.value();
                if (j.contains("after") && !j.at("after").is_null()) {
                    const auto [id, stamp] = identity(j.at("after"));
                    if (stamp.ordinal.value() < ordinal)
                        return error("PUBLICATION_GAP");
                    if (!dataPort.find(id, stamp))
                        return error("INVALID_PUBLICATION_CURSOR");
                    ordinal = stamp.ordinal.value();
                }
                for (const auto& p : dataPort.retained)
                    if (p.stamp.ordinal.value() > ordinal) {
                        outputBytes = p.bytes;
                        return {{"ok", true}, {"value", packet(p)}};
                    }
                return {{"ok", true}, {"value", nullptr}};
            }
            if (action == "release" || action == "report") {
                const auto [id, stamp] = identity(j.at("packet"));
                const bool accepted =
                    action == "release"
                        ? dataPort.release(id, stamp)
                        : dataPort.report(
                              id,
                              stamp,
                              static_cast<std::uint8_t>(unsignedValue(j.at("localDurable"), 3)),
                              static_cast<std::uint8_t>(unsignedValue(j.at("cloudSynced"), 3)));
                return {{"ok", accepted}, {"code", "INVALID_PUBLICATION_IDENTITY"}};
            }
            return error("UNSUPPORTED");
        }
        if (command == "close") {
            if(runtime::RuntimePlatformAccess::cpuPendingStatus(*owner).pending)return error("BUSY");
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
            if (nearHubImport && facade().readTextEditor().phase != runtime::TextPhase::kClosed) {
                if (!nearHubTextIntent(2, J::object()).value("ok", false)) return error("BUSY");
            }
#endif
            if ((!contacts.empty() || adapter->activeContacts() != 0) ||
                facade().readTextEditor().phase != runtime::TextPhase::kClosed)
                return error("BUSY");
            if (dataPort.attached) {
                dataPort.closing = true;
                if (dataPort.fault || !dataPort.retained.empty())
                    return error("PUBLICATION_PENDING");
            }
            if (adapter && !adapter->shutdown())
                return error("SHUTDOWN_FAILED");
            if (!owner->close())
                return error("CLOSE_FAILED");
            adapter->release();
            owner.reset();
            openedFromSnapshot = false;
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
            nearHubImport.reset();
            nearHubCompleted = false;
            nearHubTerminal = nullptr;
            textInstance.importBlocked = false;
#endif
            fonts = {};
            textInstance.lifecycle.owner = nullptr;
            return {{"ok", true}};
        }
        if (dataPort.closing && command!="state" && command!="frame" && command!="selection" &&
            command!="resource" && command!="snapshot" &&
            !(command=="fonts" && (j.value("action",std::string{})=="list" || j.value("action",std::string{})=="plan")) && command!="readSection" &&
            command!="readBoardOverview" && command!="presets" &&
            !(command=="cpuPending" && j.value("action",std::string{})=="closePreflight") &&
            !(command=="cpuWorkerGrant" && (j.value("action",std::string{})=="observe" ||
                j.value("action",std::string{})=="basis" || j.value("action",std::string{})=="release")) &&
            !(command=="text" && j.value("action",std::string{})!="intent" &&
                j.value("action",std::string{})!="importFont"))
            return error("DOCUMENT_CLOSING");
        if (command == "touchPolicy") {
            using interaction::PalmEraserMode;using interaction::PalmMode;using interaction::PenFingerMode;using interaction::TouchPolicy;
            if (!bytes.empty() || !j.contains("action") || !j.at("action").is_string()) return error("INVALID_ARGUMENT");
            const auto action=j.at("action").get<std::string>();
            const auto current=runtime::RuntimePlatformAccess::readTouchPolicy(*owner);
            if (!current) return error("BUSY");
            TouchPolicy policy=*current;
            if (action=="reset") {
                if (j.size()!=2) return error("INVALID_ARGUMENT");
                policy=TouchPolicy{};
            } else if (action=="set") {
                if (j.size()!=3 || !j.contains("policy") || !j.at("policy").is_object()) return error("INVALID_ARGUMENT");
                const auto& value=j.at("policy");
                for (const auto& [key, ignored]:value.items()) {
                    (void)ignored;
                    if (key!="penFingerMode" && key!="palmMode" && key!="stylusThreshold" && key!="palmThreshold" && key!="palmEraser") return error("INVALID_ARGUMENT");
                }
                if (value.contains("penFingerMode")) {
                    if (value.at("penFingerMode")=="unified") policy.penFingerMode=PenFingerMode::kUnified;
                    else if (value.at("penFingerMode")=="separated") policy.penFingerMode=PenFingerMode::kSeparated;
                    else return error("INVALID_ARGUMENT");
                }
                if (value.contains("palmMode")) {
                    if (value.at("palmMode")=="off") policy.palmMode=PalmMode::kOff;
                    else if (value.at("palmMode")=="reject") policy.palmMode=PalmMode::kReject;
                    else if (value.at("palmMode")=="smartEraser") policy.palmMode=PalmMode::kSmartEraser;
                    else return error("INVALID_ARGUMENT");
                }
                const auto dimension=[](const J& obj,const char* field,float& out) {
                    if (!obj.contains(field)) return true;
                    const auto& v=obj.at(field);if(!v.is_number())return false;
                    const double n=v.get<double>();if(!std::isfinite(n)||n<=0||n>10000)return false;
                    out=static_cast<float>(n);return out>0;
                };
                for (const char* name:{"stylusThreshold","palmThreshold"}) if(value.contains(name)) {
                    const auto& obj=value.at(name);
                    if(!obj.is_object())return error("INVALID_ARGUMENT");
                    for(const auto& [key, ignored]:obj.items()){(void)ignored;if(key!="width"&&key!="height")return error("INVALID_ARGUMENT");}
                    auto& width=std::string_view(name)=="stylusThreshold"?policy.stylusWidth:policy.palmWidth;
                    auto& height=std::string_view(name)=="stylusThreshold"?policy.stylusHeight:policy.palmHeight;
                    if(!dimension(obj,"width",width)||!dimension(obj,"height",height))return error("INVALID_ARGUMENT");
                }
                if(value.contains("palmEraser")) {
                    const auto& obj=value.at("palmEraser");if(!obj.is_object())return error("INVALID_ARGUMENT");
                    for(const auto& [key, ignored]:obj.items()){(void)ignored;if(key!="mode"&&key!="size"&&key!="minMoveDistance"&&key!="disableWhenWritingCount")return error("INVALID_ARGUMENT");}
                    if(obj.contains("mode")) {
                        const auto& mode=obj.at("mode");
                        if(mode=="followTool") policy.palmEraserMode=PalmEraserMode::kFollowTool;
                        else if(mode=="partial") policy.palmEraserMode=PalmEraserMode::kPartial;
                        else if(mode=="object") policy.palmEraserMode=PalmEraserMode::kObject;
                        else return error("INVALID_ARGUMENT");
                    }
                    if(!dimension(obj,"size",policy.eraserSize)||!dimension(obj,"minMoveDistance",policy.minMoveDistance)||
                       (obj.contains("disableWhenWritingCount") && obj.at("disableWhenWritingCount")!=2))return error("INVALID_ARGUMENT");
                }
            } else if (action!="read" || j.size()!=2) return error("INVALID_ARGUMENT");
            if(action!="read" && !runtime::RuntimePlatformAccess::setTouchPolicy(*owner,policy)) return error("REJECTED");
            return {{"ok",true},{"value",{{"penFingerMode",policy.penFingerMode==PenFingerMode::kUnified?"unified":"separated"},
                {"palmMode",policy.palmMode==PalmMode::kOff?"off":policy.palmMode==PalmMode::kReject?"reject":"smartEraser"},
                {"stylusThreshold",{{"width",policy.stylusWidth},{"height",policy.stylusHeight}}},
                {"palmThreshold",{{"width",policy.palmWidth},{"height",policy.palmHeight}}},
                {"palmEraser",{{"mode",policy.palmEraserMode==PalmEraserMode::kObject?"object":
                    policy.palmEraserMode==PalmEraserMode::kPartial?"partial":"followTool"},{"size",policy.eraserSize},{"minMoveDistance",policy.minMoveDistance},{"disableWhenWritingCount",2}}}}}};
        }
        if (command == "boardColorMode") {
            using foundation::BoardColorMode;
            if (!bytes.empty() || !j.contains("action"))
                return error("INVALID_ARGUMENT");
            if (j.at("action") == "set") {
                if (j.size() != 3 || !j.contains("mode") || (j.at("mode") != "light" && j.at("mode") != "dark"))
                    return error("INVALID_ARGUMENT");
                const auto mode = j.at("mode") == "dark" ? BoardColorMode::kDark : BoardColorMode::kLight;
                if (!runtime::RuntimePlatformAccess::setBoardColorMode(*owner, mode))
                    return error("BUSY");
            } else if (j.at("action") != "read" || j.size() != 2) {
                return error("INVALID_ARGUMENT");
            }
            const auto mode = runtime::RuntimePlatformAccess::readBoardColorMode(*owner);
            return {{"ok", true}, {"value", mode == BoardColorMode::kDark ? "dark" : "light"}};
        }
        if(runtime::RuntimePlatformAccess::cpuPendingStatus(*owner).pending){
            const bool readCommand=command=="touchPolicy"||command=="state"||command=="frame"||command=="selection"||command=="presets"||command=="hover"||command=="cpuPending"||command=="cpuWorkerGrant"||(command=="table"&&j.value("action",std::string{})=="create")||(command=="sticky"&&j.value("action",std::string{})=="create")||(command=="image"&&j.value("action",std::string{})=="import")||command=="pendingReceipt"||command=="resize"||command=="lose";
            const auto action=j.value("action",std::string{});
            // These owner-thread resource reads inspect committed immutable
            // manifest/bytes; Axis needs them while an unrelated local intent
            // is pending in order to make earlier commits durable.
            const bool resourceRead=command=="resource" && (action=="list" || action=="bytes" || action=="token" || action=="receipt");
            // The brush tray reads the tool snapshot when returning from an
            // eraser. Pending strokes already own their input and style.
            const bool readOnlyAction=resourceRead||command=="readInkBrush"||
                (command=="fonts" && (action=="list" || action=="plan"))||command=="readBoardOverview"||action=="read"||(command=="connector"&&action=="readDefaults")||action=="snapshot"||action=="fonts"||action=="fontStatus"||action=="status";
            if(!readCommand&&command!="control"&&command!="pointer"&&!readOnlyAction)return error("BUSY");
        }
        if (command == "fonts") {
            auto result = fonts.call(*owner, j, std::move(bytes));
            if (j.at("action") == "plan" && result.value("ok", false))
                if (const auto root = adapter->fontAssetBase()) result["value"]["assetBase"] = *root;
            return result;
        }
        if (command == "windowsInkPreview") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            if (!contacts.empty() && j.value("action", std::string{}) == "configure") return error("BUSY");
            return adapter->windowsInkPreview(j);
        }
        if (command == "resize") {
            if (!contacts.empty() || adapter->activeContacts() != 0)
                return error("BUSY");
            const auto w = j.at("width").get<float>(), h = j.at("height").get<float>(),
                       d = j.at("dpr").get<float>();
            if (!std::isfinite(w) || !std::isfinite(h) || !std::isfinite(d) || w <= 0 || h <= 0 ||
                d <= 0 || w * d > 16384 || h * d > 16384)
                return error("INVALID_SIZE");
            const auto pw = static_cast<std::uint32_t>(std::round(w * d)),
                       ph = static_cast<std::uint32_t>(std::round(h * d));
            if (!pw || !ph || !adapter->resize(w, h, d))
                return error("SURFACE_REJECTED");
            lost = false;
            return {{"ok", true}};
        }
        if (command == "lose") {
            if (lost)
                return {{"ok", true}};
            for (const auto& [id, key] : contacts) {
                ++sequence;
                const auto time = std::max(contactTimes.at(id) + 1, adapter->nowNs());
                if (!owner->cancelContact(key, sequence, time))
                    return error("CANCEL_REJECTED");
            }
            contacts.clear();
            contactTimes.clear();
            lost = true;
            return {{"ok", adapter->lose()}, {"code", "SURFACE_REJECTED"}};
        }
        if (command == "frame") {
            if (lost)
                return {{"ok", true}, {"pending", false}, {"lost", true}};
            auto result=adapter->frame(j.value("force", false));
            const auto cpu=runtime::RuntimePlatformAccess::cpuPendingStatus(*owner);
#if defined(__EMSCRIPTEN__)
            // Down reserves space for a possible erase. Once its preview is
            // current, only new input, a completion or real frame work can
            // advance it. Preserve adapter retries, sealed intents and laser.
            if(facade().transientInkActive()||cpu.pending||cpu.requestReady)result["retry"]=true;
            if (runnableErase(cpu)) result["eraseTurn"] = std::to_string(cpu.head);
            if(cpu.requestReady||cpu.suspended)result["workerPoll"]=true;
            if(cpu.failed)result["workerFailures"]=std::to_string(cpu.failed);
#else
            if(facade().transientInkActive()||cpu.reserved)result["retry"]=true;
#endif
            return result;
        }
        if (command == "state")
            return {{"ok", true}, {"value", state()}};
        if (command == "cancelSelection") {
            if (!contacts.empty() || adapter->activeContacts()) return error("BUSY");
            return runtime::RuntimePlatformAccess::clearLocalSelection(*owner)
                ? J{{"ok",true}} : error("BUSY");
        }
        if (command == "initializeDocumentBackground") {
            if (j.size()!=2 || !j.contains("value")) return error("INVALID_ARGUMENT");
            const auto background=parseDocumentBackground(j.at("value"));
            if (!initialBackgroundAllowed || !dataPort.attached) return error("NOT_FRESH_DOCUMENT");
            if (!runtime::RuntimePlatformAccess::initializeDocumentBackground(*owner,background)) return error("BACKGROUND_REJECTED");
            initialBackgroundAllowed=false;
            return {{"ok",true}};
        }
        if (command == "captureQuickConnectorAppearance") {
            if (j.size()!=1) return error("INVALID_ARGUMENT");
            return runtime::RuntimePlatformAccess::captureQuickConnectorAppearance(*owner)
                ? J{{"ok",true}} : error("BUSY");
        }
        if (command == "readSelectedShapeType") {
            if (j.size()!=1) return error("INVALID_ARGUMENT");
            const auto selection=facade().readSelectionSummary();
            const auto projection=facade().readMultiSelection();
            const auto control=facade().readCanvasControlSnapshot(target());
            static constexpr const char* names[]={"", "rectangle", "ellipse", "triangle", "diamond", "parallelogram"};
            const auto kind=control.selectedShapeKind;
            if (selection.count!=1 || control.selectedKind!=static_cast<unsigned>(semantic::ObjectKind::kShape) || kind<1 || kind>5)
                return {{"ok",true},{"value",{{"objectId",nullptr},{"kind",nullptr},{"canChange",false},{"stamp",nullptr}}}};
            if (!projection.available || projection.roots.size()!=1 || projection.roots.front()!=selection.primary)
                return {{"ok",true},{"value",{{"objectId",hexId(selection.primary)},{"kind",names[kind]},{"canChange",false},{"stamp",nullptr}}}};
            const bool can=runtime::RuntimePlatformAccess::canChangeSelectedShapeKind(*owner,selection.primary,kind,selection.semanticGeneration,selection.selectionRevision);
            J stamp={{"documentId",hexId(*owner->documentId())},{"objectId",hexId(selection.primary)}, {"kind",kind},{"selection",stampJson(projection.stamp)}};
            return {{"ok",true},{"value",{{"objectId",hexId(selection.primary)},{"kind",names[kind]},{"canChange",can},{"stamp",stamp}}}};
        }
        if (command == "changeShapeType") {
            if (j.size()!=3 || !j.contains("kind") || !j.contains("stamp") || !j.at("kind").is_string()) return error("INVALID_ARGUMENT");
            static constexpr std::array<std::string_view,5> names{"rectangle","ellipse","triangle","diamond","parallelogram"};
            const auto name=j.at("kind").get<std::string>();const auto it=std::ranges::find(names,name);
            if (it==names.end()) return error("INVALID_ARGUMENT");
            const auto& stamp=j.at("stamp");
            if (!stamp.is_object() || stamp.size()!=4 || !stamp.contains("documentId") || !stamp.contains("objectId") || !stamp.contains("kind") || !stamp.contains("selection")) return error("INVALID_ARGUMENT");
            foundation::ObjectId document,id;runtime::MultiSelectionStamp expected;std::uint32_t kind;
            try {document=rawId(stamp.at("documentId"));id=rawId(stamp.at("objectId"));expected=parseStamp(stamp.at("selection"));kind=unsignedValue(stamp.at("kind"),5);}
            catch(...) {return error("INVALID_ARGUMENT");}
            if(kind<1) return error("INVALID_ARGUMENT");
            const auto selection=facade().readSelectionSummary();const auto projection=facade().readMultiSelection();
            const auto control=facade().readCanvasControlSnapshot(target());
            if (!projection.available || document!=*owner->documentId() || selection.count!=1 || selection.primary!=id ||
                projection.roots.size()!=1 || projection.roots.front()!=id || control.selectedShapeKind!=kind ||
                projection.stamp.runtimeInstance!=expected.runtimeInstance || projection.stamp.lifetimeGeneration!=expected.lifetimeGeneration ||
                projection.stamp.attachmentEpoch!=expected.attachmentEpoch ||
                projection.stamp.selectionRevision!=expected.selectionRevision || projection.stamp.semanticGeneration!=expected.semanticGeneration ||
                projection.stamp.permissionRevision!=expected.permissionRevision) return error("STALE_SELECTION");
            if(!runtime::RuntimePlatformAccess::canChangeSelectedShapeKind(*owner,id,kind,expected.semanticGeneration,expected.selectionRevision)) return error("SHAPE_CHANGE_REJECTED");
            const auto replacement=static_cast<std::uint32_t>(it-names.begin()+1);
            if(!runtime::RuntimePlatformAccess::changeSelectedShapeKind(*owner,id,kind,replacement,expected.semanticGeneration,expected.selectionRevision)) return error("SHAPE_CHANGE_REJECTED");
            return {{"ok",true},{"changed",kind!=replacement}};
        }
        if (command == "setStickyCreationPreviewOpacity") {
            if (j.size()!=2 || !j.contains("value")) return error("INVALID_ARGUMENT");
            const auto& value=j.at("value");std::optional<float> opacity;
            if (!value.is_null()) {
                if (!value.is_number()) return error("INVALID_ARGUMENT");
                const double n=value.get<double>();if (!std::isfinite(n) || n<0 || n>1) return error("INVALID_ARGUMENT");
                opacity=static_cast<float>(n);
            }
            if (!runtime::RuntimePlatformAccess::setStickyCreationPreviewOpacity(*owner,opacity)) return error("BUSY");
            return {{"ok",true}};
        }
        if (command == "setShapeCreationPreviewOpacity") {
            if (j.size()!=2 || !j.contains("value")) return error("INVALID_ARGUMENT");
            const auto& value=j.at("value");std::optional<std::array<float,2>> opacity;
            if (!value.is_null()) {
                if (!value.is_object() || value.size()!=2 || !value.contains("strokeMultiplier") || !value.contains("fillMultiplier") ||
                    !value.at("strokeMultiplier").is_number() || !value.at("fillMultiplier").is_number()) return error("INVALID_ARGUMENT");
                const double stroke=value.at("strokeMultiplier").get<double>(),fill=value.at("fillMultiplier").get<double>();
                if (!std::isfinite(stroke) || !std::isfinite(fill) || stroke<0 || stroke>1 || fill<0 || fill>1) return error("INVALID_ARGUMENT");
                opacity=std::array<float,2>{static_cast<float>(stroke),static_cast<float>(fill)};
            }
            if (!runtime::RuntimePlatformAccess::setShapeCreationPreviewOpacity(*owner,opacity)) return error("BUSY");
            return {{"ok",true}};
        }
        if (command == "setShapeClickSize") {
            if (j.size() != 3 || !j.contains("width") || !j.contains("height") ||
                !j.at("width").is_number() || !j.at("height").is_number()) return error("INVALID_ARGUMENT");
            const auto width = j.at("width").get<double>(), height = j.at("height").get<double>();
            if (!std::isfinite(width) || !std::isfinite(height) || width < 1 || height < 1 ||
                width > 1000000 || height > 1000000) return error("INVALID_ARGUMENT");
            if (!runtime::RuntimePlatformAccess::setShapeClickSize(*owner, static_cast<float>(width), static_cast<float>(height)))
                return error("BUSY");
            return {{"ok", true}};
        }
        if (command == "text") {
            const auto action = j.at("action").get<std::string>();
            if (action == "importFont") {
                std::optional<foundation::ObjectId> fallback;
                if (j.contains("fallback")) fallback = rawId(j.at("fallback"));
                const auto result = runtime::RuntimePlatformAccess::importFont(*owner, std::move(bytes), fallback);
                using E = runtime::FontImportError;
                switch (result.error) {
                    case E::kInvalidArgument: return error("INVALID_ARGUMENT");
                    case E::kBusy: return error("BUSY");
                    case E::kDecodeFailed: return error("FONT_DECODE_FAILED");
                    case E::kInvalidFallback: return error("INVALID_FONT_FALLBACK");
                    case E::kResourceRejected: return error("RESOURCE_REJECTED");
                    case E::kNone:
                        return {{"ok", true}, {"value", {{"fontId", hexId(result.fontId)},
                                                         {"family", result.family}}}};
                }
            }
            if (action == "readCreationDefaults") {
                const auto defaults = facade().readTextCreationDefaults();
                J value = {{"font", defaults.font ? J(hexId(*defaults.font)) : J(nullptr)}, {"color", defaults.color}};
                if (defaults.fontSize) value["fontSize"] = *defaults.fontSize;
                if (defaults.stickyColor) value["stickyColor"] = *defaults.stickyColor;
                return {{"ok", true}, {"value", std::move(value)}};
            }
            if (action == "setCreationDefaults") {
                const auto& value = j.at("defaults");
                if (!value.is_object() || !value.contains("font") || !value.contains("color") ||
                    value.size() < 2 || value.size() > 4 || !value.at("color").is_array() ||
                    value.at("color").size() != 4) return error("INVALID_ARGUMENT");
                for (const auto& entry : value.items())
                    if (entry.key() != "font" && entry.key() != "color" && entry.key() != "fontSize" && entry.key() != "stickyColor")
                        return error("INVALID_ARGUMENT");
                runtime::TextCreationDefaults defaults;
                if (!value.at("font").is_null()) defaults.font = rawId(value.at("font"));
                defaults.color = value.at("color").get<std::array<float, 4>>();
                if (value.contains("fontSize")) {
                    if (!value.at("fontSize").is_number()) return error("INVALID_ARGUMENT");
                    defaults.fontSize = value.at("fontSize").get<double>();
                }
                if (value.contains("stickyColor")) {
                    if (!value.at("stickyColor").is_array() || value.at("stickyColor").size()!=4) return error("INVALID_ARGUMENT");
                    defaults.stickyColor = value.at("stickyColor").get<std::array<float,4>>();
                }
                const auto result = facade().setTextCreationDefaults(defaults);
                if (result == runtime::TextStatus::kObserved) return {{"ok", true}};
                return error(result == runtime::TextStatus::kBusy ? "BUSY" : "TEXT_REJECTED");
            }
            if (action == "snapshot")
                return {{"ok", true}, {"value", J::parse(axiom_web_text_snapshot(1))}};
            if (action == "fonts")
                return {{"ok", true}, {"value", J::parse(axiom_web_font_catalog(1))}};
            if (action == "fontStatus")
                return {
                    {"ok", true},
                    {"value",
                     J::parse(axiom_web_font_status(1, j.at("id").get<std::string>().c_str()))}};
            if (action == "intent") {
                const auto value = j.at("intent");
                const auto queued = axiom_web_text_intent_json(1, value.dump().c_str());
                if (queued != static_cast<int>(runtime::TextStatus::kQueued))
                    return {{"ok", false}, {"code", "TEXT_REJECTED"}, {"status", queued}};
                if (!owner->ownerPump())
                    return error("PUMP_FAILED");
                const auto done = J::parse(axiom_web_text_intent_receipt(
                    1,
                    value.at("clientId").get<std::string>().c_str(),
                    value.at("requestId").get<std::string>().c_str()));
                if (done.is_null())
                    return error("TEXT_RECEIPT_MISSING");
                const auto s = done.at("status").get<int>();
                return {{"ok",
                         s == static_cast<int>(runtime::TextStatus::kApplied) ||
                             s == static_cast<int>(runtime::TextStatus::kObserved)},
                        {"code", "TEXT_REJECTED"},
                        {"receipt", done}};
            }
            return error("UNSUPPORTED");
        }
        if (command == "textEdit") {
            auto& f = facade();
            const auto s = f.readTextEditor();
            if (s.composition)
                return error("BUSY");
            runtime::TextInputEvent e;
            e.token = s.token;
            e.sequence = s.nextInputSequence;
            if (j.contains("token"))
                e.token = parseToken(j.at("token").dump().c_str());
            const auto kind = unsignedValue(j.at("kind"), 6);
            if (kind != 4 && kind != 5)
                return error("UNSUPPORTED");
            e.kind = static_cast<runtime::TextInputKind>(kind);
            const auto& range = j.at("range");
            if (!range.is_array() || range.size() != 2)
                throw std::invalid_argument("text range");
            e.range = {unsignedValue(range[0], 65536), unsignedValue(range[1], 65536)};
            if (j.contains("units")) {
                const auto units = j.at("units").get<std::vector<std::uint16_t>>();
                if (units.size() > 65536)
                    return error("TEXT_LIMIT");
                e.text.assign(units.begin(), units.end());
            }
            if (f.submitTextInput(e).status != runtime::TextStatus::kQueued || !owner->ownerPump())
                return error("TEXT_REJECTED");
            const auto done = f.textInputReceipt(e.token, e.sequence);
            if (!done)
                return error("TEXT_RECEIPT_MISSING");
            const auto ok = done->status == runtime::TextStatus::kApplied ||
                            done->status == runtime::TextStatus::kObserved;
            if (ok)
                (void)f.acknowledgeTextInput(e.token, e.sequence);
            return {{"ok", ok}, {"code", "TEXT_REJECTED"}, {"status", done->status}};
        }
        if (command == "textInput") {
            auto& f = facade();
            const auto range = [](const J& value) -> runtime::TextRange {
                if (!value.is_array() || value.size() != 2)
                    throw std::invalid_argument("text range");
                return {unsignedValue(value[0], 65536), unsignedValue(value[1], 65536)};
            };
            runtime::TextInputEvent event;
            event.kind = static_cast<runtime::TextInputKind>(unsignedValue(j.at("kind"), 6));
            event.token = parseToken(j.at("token").dump().c_str());
            event.sequence = decimal(j.at("sequence"));
            event.composition = decimal(j.at("composition"));
            event.finishEffect = decimal(j.value("effect", J("0")));
            event.range = range(j.at("range"));
            if (j.contains("preeditSelection") && !j.at("preeditSelection").is_null())
                event.preeditSelection = range(j.at("preeditSelection"));
            if (j.contains("units")) {
                const auto& units = j.at("units");
                if (!units.is_array() || units.size() > 65536) return error("TEXT_LIMIT");
                event.text.reserve(units.size());
                for (const auto& unit : units)
                    event.text.push_back(static_cast<char16_t>(unsignedValue(unit, 65535)));
            }
            const auto accepted = f.submitTextInput(event);
            if (accepted.status != runtime::TextStatus::kQueued)
                return {{"ok", accepted.status == runtime::TextStatus::kObserved ||
                                  accepted.status == runtime::TextStatus::kApplied},
                        {"code", "TEXT_REJECTED"}, {"status", accepted.status}, {"receipt", jsonReceipt(accepted)}};
            if (!owner->ownerPump()) return error("PUMP_FAILED");
            const auto done = f.textInputReceipt(event.token, event.sequence);
            if (!done) return error("TEXT_RECEIPT_MISSING");
            const auto ok = done->status == runtime::TextStatus::kApplied ||
                            done->status == runtime::TextStatus::kObserved;
            if (ok) (void)f.acknowledgeTextInput(event.token, event.sequence);
            return {{"ok", ok}, {"code", "TEXT_REJECTED"}, {"status", done->status}, {"receipt", jsonReceipt(*done)}};
        }
        if (command == "exportImage") {
            runtime::ImageExportOptions options;
            const auto& input = j.at("options");
            if (!input.is_object()) throw std::invalid_argument("export options");
            for (auto it = input.begin(); it != input.end(); ++it)
                if (it.key() != "format" && it.key() != "scale" && it.key() != "padding" &&
                    it.key() != "quality" && it.key() != "background" && it.key() != "includePattern" &&
                    it.key() != "bounds" && it.key() != "generation") throw std::invalid_argument("export field");
            const auto format = input.value("format", std::string{"png"});
            if (format == "png") options.format = runtime::ImageExportFormat::kPng;
            else if (format == "jpg" || format == "jpeg") options.format = runtime::ImageExportFormat::kJpeg;
            else throw std::invalid_argument("export format");
            const auto number = [](const J& value) {
                if (!value.is_number()) throw std::invalid_argument("export number");
                const auto n = value.get<double>();
                if (!std::isfinite(n)) throw std::invalid_argument("export finite number");
                return n;
            };
            if (input.contains("scale")) options.scale = number(input.at("scale"));
            if (input.contains("quality")) options.quality = number(input.at("quality"));
            if (input.contains("padding")) {
                const auto value = number(input.at("padding"));
                if (value < 0 || value > 1024 || std::floor(value) != value) throw std::invalid_argument("export padding");
                options.padding = static_cast<std::uint32_t>(value);
            }
            if (input.contains("generation")) options.expectedGeneration = decimal(input.at("generation"));
            if (input.contains("includePattern")) {
                if (!input.at("includePattern").is_boolean()) throw std::invalid_argument("export pattern");
                options.includePattern = input.at("includePattern").get<bool>();
            }
            if (input.contains("bounds")) {
                const auto& value = input.at("bounds");
                if (!value.is_array() || value.size() != 4) throw std::invalid_argument("export bounds");
                options.bounds = std::array<double,4>{number(value[0]),number(value[1]),number(value[2]),number(value[3])};
            }
            if (input.contains("background")) {
                const auto& value = input.at("background");
                if (value == "document") options.background = runtime::ImageExportBackground::kDocument;
                else if (value == "transparent") options.background = runtime::ImageExportBackground::kTransparent;
                else {
                    if (!value.is_array() || value.size() != 4) throw std::invalid_argument("export background");
                    options.background = runtime::ImageExportBackground::kSolid;
                    for (std::size_t i=0; i<4; ++i) {
                        const auto n = number(value[i]);
                        if (n < 0 || n > 1 || (i == 3 && n != 1)) throw std::invalid_argument("export opaque color");
                        options.backgroundColor[i] = static_cast<float>(n);
                    }
                }
            }
            auto image = facade().exportImage(options);
            using S = runtime::ImageExportStatus;
            if (image.status != S::kExported) {
                switch (image.status) {
                    case S::kInvalidArgument: return error("INVALID_ARGUMENT");
                    case S::kTooLarge: return error("EXPORT_TOO_LARGE");
                    case S::kStale: return error("STALE_TARGET");
                    case S::kResourceUnavailable: return error("RESOURCE_UNAVAILABLE");
                    case S::kWrongThread: return error("WRONG_THREAD");
                    case S::kNotReady: return error("NOT_READY");
                    case S::kBusy: return error("BUSY");
                    case S::kUnsupported: return error("UNSUPPORTED");
                    default: return error("EXPORT_FAILED");
                }
            }
            outputBytes = std::move(image.bytes);
            return {{"ok",true},{"value",{{"mimeType",image.mimeType},{"width",image.width},
                {"height",image.height},{"bounds",image.bounds},{"generation",std::to_string(image.generation)}}}};
        }
        if (command == "background") {
            const auto value = facade().readBackground();
            if (!value) return error("NOT_READY");
            const auto mode = std::ranges::find(kBackgroundModes, value->mode,
                &std::pair<BackgroundMode, std::string_view>::first);
            if (mode == std::end(kBackgroundModes)) return error("UNSUPPORTED");
            return {{"ok", true}, {"value", {{"mode", mode->second}, {"color", value->color},
                                            {"patternColor", value->patternColor}}}};
        }
        if (command == "selection") {
            const auto s = facade().readSelectionSummary();
            J actions = J::array();
            for (const auto& a : s.actions)
                actions.push_back(
                    {{"available", a.available()}, {"state", a.state}, {"reason", a.reason}});
            const auto rect = [](const std::optional<foundation::WorldRect>& box) -> J {
                if (!box) return nullptr;
                return {box->left, box->top, box->right, box->bottom};
            };
            const auto c = facade().readCanvasControlSnapshot(target());
            J appearance = {{"fill",
                             {c.selectedAppearance.fill.r,
                              c.selectedAppearance.fill.g,
                              c.selectedAppearance.fill.b,
                              c.selectedAppearance.fill.a}},
                            {"stroke",
                             {c.selectedAppearance.stroke.r,
                              c.selectedAppearance.stroke.g,
                              c.selectedAppearance.stroke.b,
                              c.selectedAppearance.stroke.a}},
                            {"strokeWidth", c.selectedAppearance.strokeWidth},
                            {"opacity", c.selectedAppearance.opacity},
                            {"fillEnabled", c.selectedAppearance.fillEnabled},
                            {"strokeEnabled", c.selectedAppearance.strokeEnabled}};
            return {{"ok", true},
                    {"value",
                     {{"count", s.count},
                      {"roots", ids(s.roots)},
                      {"primary", hexId(s.primary)},
                      {"status", s.status},
                      {"reason", s.reason},
                      {"groupScope", s.groupScope ? J(hexId(*s.groupScope)) : J(nullptr)},
                      {"groupScopeBounds", rect(s.groupScopeBounds)},
                      {"bounds", rect(s.bounds.world)},
                      {"actions", actions},
                      {"generation", std::to_string(s.semanticGeneration)},
                      {"selectionRevision", std::to_string(s.selectionRevision)},
                      {"kind", c.selectedKind},
                      {"width", c.selectedWidth},
                      {"height", c.selectedHeight},
                      {"transform", s.count == 1 ? J(c.selectedTransform) : J(nullptr)},
                      {"appearance", s.count == 1 ? appearance : J(nullptr)}}}};
        }
        if (command == "presets") {
            J entries = J::array();
            for (const auto& p : facade().brushPresets())
                entries.push_back({{"profileId", p.profileId}, {"revision", p.revision}});
            return {{"ok", true}, {"value", entries}};
        }
        if(command=="readInkBrush"){
            const auto targets=facade().mountedCanvasTargets();
            if(targets.empty())return error("NOT_READY");
            const auto c=facade().readCanvasControlSnapshot(targets.front()).brushConfig;
            if(!c)return {{"ok",true},{"value",nullptr}};
            J value={{"version",c->version},{"family",static_cast<unsigned>(c->family)},
                {"roundMode",static_cast<unsigned>(c->roundMode)},{"pressureSource",static_cast<unsigned>(c->pressureSource)},
                {"size",c->size},{"opacity",c->opacity},{"color",c->color},{"markerAngle",c->markerAngle},
                {"markerFlatness",c->markerFlatness},{"density",c->density},{"textureScale",c->textureScale},
                {"deposition",c->deposition},{"wetEdge",c->wetEdge},{"laserFadeMs",c->laserFadeMs},{"laserTailLength",c->laserTailLength}};
            value.update({{"thinning",c->thinning},{"minWidthRatio",c->minWidthRatio},{"maxWidthRatio",c->maxWidthRatio},
                {"streamline",c->streamline},{"smoothing",c->smoothing},
                {"easing",static_cast<unsigned>(c->easing)},{"pressureModel",static_cast<unsigned>(c->pressureModel)},
                {"startTaper",c->startTaper},{"endTaper",c->endTaper},{"startCap",c->startCap},{"endCap",c->endCap}});
            return {{"ok",true},{"value",std::move(value)}};
        }
        if (command == "readBoardOverview") {
            const auto overview = facade().readBoardOverview();
            J bounds = nullptr;
            if (const auto& rect = overview.bounds; rect)
                bounds = {rect->left, rect->top, rect->right, rect->bottom};
            J sections = J::array();
            for (const auto& section : overview.sections)
                sections.push_back({{"objectId", hexId(section.objectId)}, {"title", section.title}});
            return {{"ok", true},
                    {"value", {{"available", overview.available},
                               {"generation", std::to_string(overview.semanticGeneration)},
                               {"bounds", std::move(bounds)}, {"sections", std::move(sections)}}}};
        }
        if (command == "readSection") {
            const auto s = facade().readSection(j.contains("objectId") ? rawId(j.at("objectId"))
                                                                       : foundation::ObjectId{});
            J titleFrame = nullptr;
            if (s.titleFrame) {
                const auto& f = *s.titleFrame;
                const auto& t = f.toWorld;
                titleFrame = {{"toWorld", {t.a, t.b, t.c, t.d, t.tx, t.ty}},
                              {"width", f.width}, {"height", f.height}, {"textWidth", f.textWidth}, {"textHeight", f.textHeight},
                              {"insetX", text::kSectionTitleInsetX}, {"insetY", text::kSectionTitleInsetY}, {"ellipsized", f.ellipsized},
                              {"fontSize", f.fontSize}, {"baseline", f.baseline}, {"lineHeight", f.lineHeight},
                              {"fontId", hexId(f.fontId)}};
            }
            return {{"ok", true},
                    {"value",
                     {{"available", s.available},
                      {"objectId", hexId(s.objectId)},
                      {"children", ids(s.directChildren)},
                      {"roots", ids(s.selectedRoots)},
                      {"groupScope", s.groupScope ? J(hexId(*s.groupScope)) : J(nullptr)},
                      {"title", s.content.title}, {"titleMaxCharacters", text::kSectionTitleMaxCharacters},
                      {"titleFrame", std::move(titleFrame)},
                      {"boundary",
                       {s.content.boundary.x,
                        s.content.boundary.y,
                        s.content.boundary.width,
                        s.content.boundary.height}},
                      {"generation", std::to_string(s.semanticGeneration)}}}};
        }
        if (command == "readSimpleConnector") {
            if(!bytes.empty() || j.size()!=2 || !j.contains("objectId")) return error("INVALID_ARGUMENT");
            foundation::ObjectId id;try{id=rawId(j.at("objectId"));}catch(...){return error("INVALID_ARGUMENT");}
            if(id.isZero())return error("INVALID_ARGUMENT");
            const auto value=facade().readProgrammaticConnector(id);if(!value.available)return error(value.reason==runtime::ConnectorFailureReason::kStale?"STALE":value.reason==runtime::ConnectorFailureReason::kNotReady?"BUSY":value.reason==runtime::ConnectorFailureReason::kInvalidRequest?"INVALID_ARGUMENT":"UNSUPPORTED");
            const auto& t=value.transform;J stroke=nullptr;
            if(value.style.stroke) {const auto& s=*value.style.stroke;stroke={{"color",{s.color.r,s.color.g,s.color.b,s.color.a}},{"width",s.width}};}
            return {{"ok",true},{"value",{{"id",hexId(value.objectId)},{"kind","connector"},{"generation",std::to_string(value.generation)},
                {"transform",{t.a,t.b,t.c,t.d,t.tx,t.ty}},{"start",endpointJson(value.content.start)},{"end",endpointJson(value.content.end)},
                {"routing",value.content.routing},{"bend",value.content.bend},{"startMarker",value.startMarker},{"endMarker",value.endMarker},
                {"style",{{"stroke",stroke},{"opacity",value.style.opacity}}}}}};
        }
        if (command == "connector") {
            const auto action = j.at("action").get<std::string>();
            auto& f = facade();
            if(action=="readDefaults"){
                const auto d=f.readConnectorDefaults();
                return {{"ok",true},{"value",{{"routing",d.routing},{"bend",d.bend},{"startArrow",d.startArrow},{"endArrow",d.endArrow},
                                              {"startMarker",d.startMarker},{"endMarker",d.endMarker}}}};
            }
            if (action == "read") {
                const auto s = j.contains("objectId")
                                   ? f.readConnectorState(rawId(j.at("objectId")))
                                   : f.readSelectedConnector();
                J points = J::array(), display=J::array();
                J pose=nullptr;
                if(s.worldTransform){const auto& t=*s.worldTransform;pose={t.a,t.b,t.c,t.d,t.tx,t.ty};}
                J edit=nullptr;
                if(s.editingEndpoint)edit={{"state","editing"},{"reason",0}};
                else if(s.lastEndpointEdit){
                    const auto& r=*s.lastEndpointEdit;
                    const auto phase=r.state==runtime::ConnectorCommandState::kApplied?(r.historyChanged?"applied":"unchanged"):
                        r.reason==runtime::ConnectorFailureReason::kCancelled?"cancelled":r.reason==runtime::ConnectorFailureReason::kStale?"stale":"rejected";
                    edit={{"state",phase},{"reason",r.reason}};
                }
                for(auto p:s.displayRoute)display.push_back({p.x,p.y});
                for (auto p : s.route)
                    points.push_back({p.x, p.y});
                return {{"ok", true},
                        {"value",
                         {{"available", s.available},
                          {"objectId", hexId(s.objectId)},
                          {"start", endpointJson(s.content.start)},
                          {"end", endpointJson(s.content.end)},
                          {"routing", s.content.routing}, {"bend", s.content.bend},
                          {"startMarker", s.startMarker}, {"endMarker", s.endMarker},
                          {"routeStatus", s.routeStatus},
                          {"route", points},{"worldTransform",pose},{"sceneRevision",std::to_string(s.sceneRevision)},{"displayRoute",display},{"endpointEdit",edit},{"startArrow",s.startArrow},{"endArrow",s.endArrow},
                          {"generation", std::to_string(s.semanticGeneration)}}}};
            }
            runtime::ConnectorCommandReceipt result;
            if(action=="endpoint" || action=="decoration"){
                const auto id=j.contains("objectId")?rawId(j.at("objectId")):foundation::ObjectId{};
                if(j.contains("objectId")&&id.isZero())throw std::invalid_argument("zero connector id");
                const auto generation=j.contains("generation")?decimal(j.at("generation")):0;
                if(action=="endpoint"){
                    const auto side=j.at("side").get<std::string>();
                    if(id.isZero() || (side!="start" && side!="end") || !j.contains("generation"))throw std::invalid_argument("endpoint edit");

                    result=f.setConnectorEndpoint({id,side=="start",endpoint(j.at("endpoint")),generation});
                } else {
                    runtime::ConnectorDecorationRequest request;
                    request.objectId = id;
                    request.expectedSemanticGeneration = generation;
                    if (j.contains("startMarker") || j.contains("endMarker")) {
                        if (j.contains("startArrow") || j.contains("endArrow")) throw std::invalid_argument("mixed connector markers");
                        if (j.contains("startMarker")) request.startMarker = static_cast<runtime::ConnectorMarker>(unsignedValue(j.at("startMarker"), 5));
                        if (j.contains("endMarker")) request.endMarker = static_cast<runtime::ConnectorMarker>(unsignedValue(j.at("endMarker"), 5));
                    } else {
                        request.startArrow = j.at("startArrow").get<bool>();
                        request.endArrow = j.at("endArrow").get<bool>();
                    }
                    result = f.setConnectorDecoration(request);
                }
            } else if (action == "routing") {
                runtime::ConnectorRoutingRequest r;
                r.routing =
                    static_cast<semantic::ConnectorRouting>(unsignedValue(j.at("routing"), 3));
                if (j.contains("bend")) r.bend = j.at("bend").get<double>();
                if (j.contains("objectId"))
                    r.objectId = rawId(j.at("objectId"));
                if (j.contains("generation"))
                    r.expectedSemanticGeneration = decimal(j.at("generation"));
                result = f.setConnectorRouting(r);
            } else if (action == "create") {
                const std::set<std::string> fields{"command","action","objectId","generation","transform","style","start","end","routing","bend","startArrow","endArrow","startMarker","endMarker"};
                if(!bytes.empty())throw std::invalid_argument("connector bytes");
                for(const auto& field:j.items())if(!fields.contains(field.key()))throw std::invalid_argument("connector create field");
                runtime::ConnectorCreateRequest r;
                r.objectId = j.contains("objectId") ? rawId(j.at("objectId")) : foundation::ObjectId{};
                if(j.contains("objectId") && r.objectId.isZero())throw std::invalid_argument("zero object id");
                if(j.contains("generation")) r.expectedSemanticGeneration=decimal(j.at("generation"));
                if(j.contains("transform")) {
                    const auto& v=j.at("transform");if(!v.is_array()||v.size()!=6||!std::all_of(v.begin(),v.end(),[](const J& n){return n.is_number();}))throw std::invalid_argument("connector transform");
                    const auto m=v.get<std::array<double,6>>();r.transform={m[0],m[1],m[2],m[3],m[4],m[5]};
                }
                if(j.contains("style")) {
                    const auto& s=j.at("style");if(!s.is_object()||s.size()!=2||!s.contains("stroke")||!s.contains("opacity"))throw std::invalid_argument("connector style");
                    runtime::ConnectorCreateRequest::SimpleStyle style;style.opacity=s.at("opacity").get<float>();
                    if(!s.at("stroke").is_null()) {
                        const auto& line=s.at("stroke");if(!line.is_object()||line.size()!=2||!line.contains("color")||!line.contains("width")||!line.at("color").is_array()||line.at("color").size()!=4)throw std::invalid_argument("connector stroke");
                        const auto color=line.at("color").get<std::array<float,4>>();
                        style.stroke=semantic::SolidStroke{{color[0],color[1],color[2],color[3]},line.at("width").get<double>(),semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}};
                    }
                    r.simpleStyle=style;
                }
                r.content.start = endpoint(j.at("start"));
                r.content.end = endpoint(j.at("end"));
                const auto defaults = f.readConnectorDefaults(true);
                r.content.routing = static_cast<semantic::ConnectorRouting>(
                    unsignedValue(j.value("routing", J(defaults.routing)), 3));
                const auto bend = r.content.routing == semantic::ConnectorRouting::kCurved
                    ? (defaults.routing == r.content.routing ? defaults.bend : semantic::kConnectorDefaultBend) : 0.0;
                r.content.bend = j.value("bend", bend);
                if (j.contains("startMarker")) r.startMarker = static_cast<runtime::ConnectorMarker>(unsignedValue(j.at("startMarker"), 5));
                if (j.contains("endMarker")) r.endMarker = static_cast<runtime::ConnectorMarker>(unsignedValue(j.at("endMarker"), 5));
                if(j.contains("startArrow"))r.startArrow=j.at("startArrow").get<bool>();
                if(j.contains("endArrow"))r.endArrow=j.at("endArrow").get<bool>();
                result = f.createConnector(r);
            } else
                return error("UNSUPPORTED");
            J reply={{"ok", result.state == runtime::ConnectorCommandState::kApplied},
                    {"code", result.reason==runtime::ConnectorFailureReason::kStale?"STALE":result.reason==runtime::ConnectorFailureReason::kLocked?"LOCKED":"CONNECTOR_REJECTED"},
                    {"reason", result.reason},{"changed",result.historyChanged},{"generation",std::to_string(result.semanticGeneration)},
                    {"objectId", hexId(result.objectId)}};
            if(!result.operationId.isZero())reply["commit"]={{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.commitEpoch)},{"ordinal",std::to_string(result.commitOrdinal)}};
            return reply;
        }
        if (command == "readSceneIndex") {
            if (!bytes.empty() || j.size()!=1) return error("INVALID_ARGUMENT");
            static const std::array<const char*,12> names{"","shape","image","vectorPath","text","vectorStroke","dabStroke","connector","sticky","group","section","table"};
            const auto result=facade().readProgrammaticSceneIndex();
            if(result.error!=runtime::ProgrammaticInkError::kNone) return error(result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":"UNSUPPORTED");
            J objects=J::array();for(const auto& [id,kind]:result.objects) objects.push_back({{"objectId",hexId(id)},{"kind",names.at(kind)}});
            return {{"ok",true},{"value",{{"generation",std::to_string(result.generation)},{"objects",std::move(objects)}}}};
        }
        if (command == "queryObjects") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            static const std::array<const char*,12> names{"","shape","image","vectorPath","text","vectorStroke","dabStroke","connector","sticky","group","section","table"};
            runtime::ProgrammaticObjectQuery request;
            try {
                const std::set<std::string> fields{"command","bounds","kinds"};
                for(const auto& field:j.items()) if(!fields.contains(field.key())) throw std::invalid_argument("query field");
                if (j.contains("bounds")) {
                    const auto& b=j.at("bounds");
                    if(!b.is_array() || b.size()!=4 || !std::all_of(b.begin(),b.end(),[](const J& n){return n.is_number();})) throw std::invalid_argument("query bounds");
                    request.bounds=b.get<std::array<double,4>>();
                }
                if (j.contains("kinds")) {
                    const auto& kinds=j.at("kinds");if(!kinds.is_array()||kinds.size()>11) throw std::invalid_argument("query kinds");
                    for(const auto& kind:kinds) {
                        const auto s=kind.get<std::string>();auto it=std::find(names.begin()+1,names.end(),s);
                        if(it==names.end())throw std::invalid_argument("query kind");
                        request.kinds.push_back(static_cast<std::uint32_t>(it-names.begin()));
                    }
                }
            } catch (...) {return error("INVALID_ARGUMENT");}
            const auto result=facade().queryProgrammaticObjects(request);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":"REJECTED");
            J objects=J::array();for(const auto& object:result.objects)
                objects.push_back({{"objectId",hexId(object.objectId)},{"kind",names.at(object.kind)},{"bounds",object.bounds},{"transform",object.transform}});
            return {{"ok",true},{"value",{{"generation",std::to_string(result.generation)},{"objects",objects}}}};
        }
        if (command == "groupObjects") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticGroupRequest request;
            try {
                const std::set<std::string> fields{"command","objectIds","generation"};
                for (const auto& field:j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("group field");
                const auto& values=j.at("objectIds");
                if (!values.is_array() || values.size()<2 || values.size()>65535) throw std::invalid_argument("group ids");
                request.objectIds=parseIds(values);request.generation=decimal(j.at("generation"));
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().groupProgrammaticObjects(request);
            if (result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            return {{"ok",true},{"objectId",hexId(result.objectId)},{"commit",{{"operationId",hexId(result.operationId)},
                {"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}}}};
        }
        if (command == "replaceImageById") {
            runtime::ImageReplaceRequest request;
            std::uint64_t generation;
            try {
                const std::set<std::string> fields{"command","objectId","generation","mime"};
                if (j.size()!=fields.size()) throw std::invalid_argument("image fields");
                for (const auto& field:j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("image field");
                request.objectId=rawId(j.at("objectId"));request.mimeType=j.at("mime").get<std::string>();
                generation=decimal(j.at("generation"));request.bytes.assign(bytes.begin(),bytes.end());
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().replaceProgrammaticImage(request,generation);
            if (result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",result.changed}};
            if(result.changed)reply["commit"]={{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "updateTableCell") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticCellUpdate request;
            try {
                const std::set<std::string> fields{"command","objectId","rowId","columnId","content","generation"};
                if(j.size()!=fields.size())throw std::invalid_argument("cell fields");
                for(const auto& field:j.items())if(!fields.contains(field.key()))throw std::invalid_argument("cell field");
                request.objectId=rawId(j.at("objectId"));request.rowId=rawId(j.at("rowId"));request.columnId=rawId(j.at("columnId"));
                request.content=j.at("content").get<std::string>();request.generation=decimal(j.at("generation"));
            } catch (...) {return error("INVALID_ARGUMENT");}
            const auto result=facade().updateProgrammaticCell(request);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",result.changed}};
            if(result.changed)reply["commit"]={{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "orderObjects") {
            if(!bytes.empty())return error("INVALID_ARGUMENT");
            runtime::ProgrammaticOrderRequest request;
            try {
                const std::set<std::string> fields{"command","objectIds","generation","placement"};
                if(j.size()!=fields.size())throw std::invalid_argument("order fields");
                for(const auto& field:j.items())if(!fields.contains(field.key()))throw std::invalid_argument("order field");
                request.objectIds=parseIds(j.at("objectIds"));request.generation=decimal(j.at("generation"));
                const auto placement=j.at("placement").get<std::string>();
                if(placement!="front"&&placement!="back")throw std::invalid_argument("order placement");
                request.front=placement=="front";
            } catch (...) {return error("INVALID_ARGUMENT");}
            const auto result=facade().orderProgrammaticObjects(request);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",result.changed}};
            if(result.changed)reply["commit"]={{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "styleObjects") {
            if(!bytes.empty())return error("INVALID_ARGUMENT");
            runtime::ProgrammaticAppearanceRequest request;
            try {
                const std::set<std::string> fields{"command","objectIds","generation","patch"};
                if(j.size()!=fields.size())throw std::invalid_argument("style fields");
                for(const auto& field:j.items())if(!fields.contains(field.key()))throw std::invalid_argument("style field");
                request.objectIds=parseIds(j.at("objectIds"));request.generation=decimal(j.at("generation"));request.patch=appearancePatch(j.at("patch"));
            } catch (...) {return error("INVALID_ARGUMENT");}
            const auto result=facade().styleProgrammaticObjects(request);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",result.changed}};
            if(result.changed)reply["commit"]={{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "deleteObjects") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticDeleteRequest request;
            try {
                const std::set<std::string> fields{"command","objectIds","generation"};
                for (const auto& field:j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("delete field");
                const auto& values=j.at("objectIds");
                if (!values.is_array() || values.empty() || values.size()>65535) throw std::invalid_argument("delete ids");
                request.objectIds=parseIds(values);request.generation=decimal(j.at("generation"));
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().deleteProgrammaticObjects(request);
            if (result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            return {{"ok",true},{"changed",result.changed},{"commit",{{"operationId",hexId(result.operationId)},
                {"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}}}};
        }
        if (command == "transformObjects") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticTransformRequest request;
            try {
                const std::set<std::string> fields{"command","objectIds","matrix","generation"};
                for (const auto& field:j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("transform field");
                const auto& idsValue=j.at("objectIds");
                if (!idsValue.is_array() || idsValue.empty() || idsValue.size()>65535) throw std::invalid_argument("transform ids");
                request.objectIds=parseIds(idsValue);
                const auto& matrix=j.at("matrix");
                if (!matrix.is_array() || matrix.size()!=6 || !std::all_of(matrix.begin(),matrix.end(),[](const J& n){return n.is_number();}))
                    throw std::invalid_argument("transform matrix");
                request.matrix=matrix.get<std::array<double,6>>();
                request.generation=decimal(j.at("generation"));
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().transformProgrammaticObjects(request);
            if (result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",result.changed}};
            if (result.changed) reply["commit"]={{"operationId",hexId(result.operationId)},
                {"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "readPlainText") {
            if (!bytes.empty() || j.size()!=2 || !j.contains("objectId")) return error("INVALID_ARGUMENT");
            foundation::ObjectId id;
            try {id=rawId(j.at("objectId"));} catch (...) {return error("INVALID_ARGUMENT");}
            const auto value=facade().readProgrammaticPlainText(id);
            if(value.error!=runtime::ProgrammaticInkError::kNone)
                return error(value.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":value.error==runtime::ProgrammaticInkError::kBusy?"BUSY":value.error==runtime::ProgrammaticInkError::kStale?"STALE":"UNSUPPORTED");
            return {{"ok",true},{"value",{{"id",hexId(value.objectId)},{"kind","text"},{"generation",std::to_string(value.generation)},
                {"fontId",hexId(value.fontId)},{"content",value.content},{"width",value.width},{"transform",value.transform}}}};
        }
        if (command == "createTextObject" || command == "updateTextObject" || command == "updateStickyText" || command == "readTextObject") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticTextRequest create;
            runtime::ProgrammaticTextUpdate update;
            try {
                const std::set<std::string> fields=command=="createTextObject" ?
                    std::set<std::string>{"command","x","y","width","content","objectId","generation","expectedFont"} :
                    (command=="updateTextObject" || command=="updateStickyText") ? std::set<std::string>{"command","objectId","content","generation"} :
                    std::set<std::string>{"command","objectId"};
                for (const auto& field:j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("text field");
                if (command=="createTextObject") {
                    create.x=j.at("x").get<double>();create.y=j.at("y").get<double>();
                    create.width=j.at("width").get<double>();create.content=j.at("content").get<std::string>();
                    if(j.contains("objectId")) create.objectId=rawId(j.at("objectId"));
                    if(j.contains("generation")) create.generation=decimal(j.at("generation"));
                    if(j.contains("expectedFont")) create.expectedFont=rawId(j.at("expectedFont"));
                } else {
                    update.objectId=rawId(j.at("objectId"));
                    if (update.objectId.isZero()) throw std::invalid_argument("text id");
                    if (command=="updateTextObject" || command=="updateStickyText") { update.content=j.at("content").get<std::string>();update.generation=decimal(j.at("generation")); }
                }
            } catch (...) { return error("INVALID_ARGUMENT"); }
            if (command=="readTextObject") {
                const auto value=facade().readProgrammaticText(update.objectId);
                if (!value) return error("STALE");
                return {{"ok",true},{"value",{{"objectId",hexId(update.objectId)},{"content",*value},
                    {"generation",std::to_string(facade().readRuntimeState().control.semanticGeneration)}}}};
            }
            const auto result=command=="createTextObject" ? facade().createProgrammaticText(create) : runtime::ProgrammaticStrokeResult{};
            if (command=="createTextObject") {
                if (result.error!=runtime::ProgrammaticInkError::kNone)
                    return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
                return {{"ok",true},{"objectId",hexId(result.objectId)},{"commit",{{"operationId",hexId(result.operationId)},
                    {"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}}}};
            }
            const auto edited=command=="updateStickyText"?facade().updateProgrammaticStickyText(update):facade().updateProgrammaticText(update);
            if (edited.error!=runtime::ProgrammaticInkError::kNone)
                return error(edited.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":edited.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":edited.error==runtime::ProgrammaticInkError::kBusy?"BUSY":edited.error==runtime::ProgrammaticInkError::kStale?"STALE":"REJECTED");
            J reply={{"ok",true},{"changed",edited.changed}};
            if(command=="updateStickyText")reply["childId"]=edited.objectId.isZero()?J(nullptr):J(hexId(edited.objectId));
            if (edited.changed) reply["commit"]={{"operationId",hexId(edited.operationId)},
                {"runtimeEpoch",std::to_string(edited.runtimeEpoch)},{"ordinal",std::to_string(edited.ordinal)}};
            return reply;
        }
        if (command == "readShape") {
            if (!bytes.empty() || j.size()!=2 || !j.contains("objectId")) return error("INVALID_ARGUMENT");
            foundation::ObjectId id;
            try { id=rawId(j.at("objectId")); } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().readProgrammaticShape(id);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"UNSUPPORTED");
            static const std::array<const char*,6> names{"","rectangle","ellipse","triangle","diamond","parallelogram"};
            const auto& a=result.appearance;
            return {{"ok",true},{"value",{{"id",hexId(result.objectId)},{"kind","shape"},{"generation",std::to_string(result.generation)},
                {"transform",result.transform},{"shape",names.at(result.kind)},{"width",result.width},{"height",result.height},
                {"style",{{"fill",{a.fill.r,a.fill.g,a.fill.b,a.fill.a}},{"stroke",{a.stroke.r,a.stroke.g,a.stroke.b,a.stroke.a}},
                    {"fillEnabled",a.fillEnabled},{"strokeEnabled",a.strokeEnabled},{"strokeWidth",a.strokeWidth},{"opacity",a.opacity}}}}}};
        }
        if (command == "insertSceneShapesAtomic") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            std::vector<runtime::ProgrammaticShapeRequest> requests;
            std::uint64_t generation;
            try {
                if (j.size()!=3 || !j.contains("basis") || !j.contains("objects")) throw std::invalid_argument("fields");
                const auto& basis=j.at("basis");
                if (!basis.is_object() || basis.size()!=3 || rawId(basis.at("documentId"))!=*owner->documentId()) return error("STALE");
                const auto& t=basis.at("target");
                if (!t.is_object() || t.size()!=4 || t!=jsonTarget(target())) return error("STALE");
                generation=decimal(basis.at("generation"));
                if (generation!=facade().readCanvasControlSnapshot(target()).semanticGeneration) return error("STALE");
                const auto& objects=j.at("objects");
                if (!objects.is_array() || objects.size()>4096) throw std::invalid_argument("objects");
                requests.reserve(objects.size());
                for (const auto& o:objects) {
                    if (!o.is_object() || o.size()!=7 || o.at("kind")!="shape") throw std::invalid_argument("shape");
                    runtime::ProgrammaticShapeRequest r;
                    r.objectId=rawId(o.at("id"));
                    const auto shape=o.at("shape").get<std::string>();
                    if(shape=="rectangle")r.kind=1;else if(shape=="ellipse")r.kind=2;else if(shape=="triangle")r.kind=3;
                    else if(shape=="diamond")r.kind=4;else if(shape=="parallelogram")r.kind=5;else throw std::invalid_argument("kind");
                    const auto& transform=o.at("transform");
                    if(!transform.is_array() || transform.size()!=6 || transform.at(0)!=1 || transform.at(1)!=0 || transform.at(2)!=0 || transform.at(3)!=1) throw std::invalid_argument("transform");
                    r.x=transform.at(4).get<double>();r.y=transform.at(5).get<double>();
                    r.width=o.at("width").get<double>();r.height=o.at("height").get<double>();
                    const auto& style=o.at("style");
                    if(!style.is_object() || style.size()!=6)throw std::invalid_argument("style");
                    const auto rgba=[](const J& v){if(!v.is_array() || v.size()!=4)throw std::invalid_argument("color");const auto c=v.get<std::array<float,4>>();return runtime::RgbaColor{c[0],c[1],c[2],c[3]};};
                    r.appearance.fill=rgba(style.at("fill"));r.appearance.stroke=rgba(style.at("stroke"));
                    r.appearance.fillEnabled=style.at("fillEnabled").get<bool>();r.appearance.strokeEnabled=style.at("strokeEnabled").get<bool>();
                    r.appearance.strokeWidth=style.at("strokeWidth").get<float>();r.appearance.opacity=style.at("opacity").get<float>();
                    requests.push_back(std::move(r));
                }
            } catch (...) { return error("INVALID_ARGUMENT"); }
            if (requests.empty()) return {{"ok",true},{"generation",std::to_string(generation)},{"changed",false}};
            const auto result=facade().insertProgrammaticShapesAtomic(requests,generation);
            if (result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kStale?"STALE":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":"REJECTED");
            return {{"ok",true},{"changed",true},{"generation",std::to_string(facade().readCanvasControlSnapshot(target()).semanticGeneration)},
                    {"commit",{{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}}}};
        }
        if (command == "createShape") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticShapeRequest request;
            try {
                const std::set<std::string> fields{"command", "kind", "bounds", "style", "objectId", "generation"};
                for (const auto& field : j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("shape field");
                if (j.contains("objectId")) request.objectId=rawId(j.at("objectId"));
                if (j.contains("generation")) request.generation=decimal(j.at("generation"));
                const auto kind=j.at("kind").get<std::string>();
                if (kind=="rectangle") request.kind=1; else if (kind=="ellipse") request.kind=2;
                else if (kind=="triangle") request.kind=3; else if (kind=="diamond") request.kind=4;
                else if (kind=="parallelogram") request.kind=5; else throw std::invalid_argument("shape kind");
                const auto& bounds=j.at("bounds");
                if (!bounds.is_object() || bounds.size()!=4 || !bounds.contains("x") || !bounds.contains("y") ||
                    !bounds.contains("width") || !bounds.contains("height")) throw std::invalid_argument("shape bounds");
                request.x=bounds.at("x").get<double>();request.y=bounds.at("y").get<double>();
                request.width=bounds.at("width").get<double>();request.height=bounds.at("height").get<double>();
                if (j.contains("style")) {
                    const auto& style=j.at("style");
                    const std::set<std::string> allowed{"fill", "stroke", "fillEnabled", "strokeEnabled", "strokeWidth", "opacity"};
                    if (!style.is_object()) throw std::invalid_argument("shape style");
                    for (const auto& field : style.items()) if (!allowed.contains(field.key())) throw std::invalid_argument("shape style field");
                    const auto rgba=[](const J& v){
                        if (!v.is_array() || v.size()!=4 || !std::all_of(v.begin(),v.end(),[](const J& n){return n.is_number();}))
                            throw std::invalid_argument("shape color");
                        const auto c=v.get<std::array<float,4>>();return runtime::RgbaColor{c[0],c[1],c[2],c[3]};
                    };
                    if (style.contains("fill")) request.appearance.fill=rgba(style.at("fill"));
                    if (style.contains("stroke")) request.appearance.stroke=rgba(style.at("stroke"));
                    if (style.contains("fillEnabled")) request.appearance.fillEnabled=style.at("fillEnabled").get<bool>();
                    if (style.contains("strokeEnabled")) request.appearance.strokeEnabled=style.at("strokeEnabled").get<bool>();
                    if (style.contains("strokeWidth")) request.appearance.strokeWidth=style.at("strokeWidth").get<float>();
                    if (style.contains("opacity")) request.appearance.opacity=style.at("opacity").get<float>();
                }
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().createProgrammaticShape(request);
            if (result.error != runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid ? "INVALID_ARGUMENT" :
                             result.error==runtime::ProgrammaticInkError::kPermission ? "PERMISSION_DENIED" :
                             result.error==runtime::ProgrammaticInkError::kBusy ? "BUSY" :
                             result.error==runtime::ProgrammaticInkError::kStale ? "STALE" : "REJECTED");
            return {{"ok",true},{"objectId",hexId(result.objectId)},
                    {"commit",{{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},
                               {"ordinal",std::to_string(result.ordinal)}}}};
        }
        if (command == "erasePath") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticEraseRequest request;
            try {
                const std::set<std::string> fields{"command", "points", "diameter"};
                for (const auto& field : j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("erase field");
                request.diameter=j.at("diameter").get<double>();
                const auto& points=j.at("points");
                if (!points.is_array() || points.empty() || points.size()>8192) throw std::invalid_argument("erase points");
                for (const auto& value : points) {
                    if (!value.is_array() || value.size()!=2) throw std::invalid_argument("erase point");
                    request.points.push_back({value.at(0).get<double>(),value.at(1).get<double>()});
                }
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().applyProgrammaticErase(request);
            if (result.error != runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid ? "INVALID_ARGUMENT" :
                             result.error==runtime::ProgrammaticInkError::kPermission ? "PERMISSION_DENIED" :
                             result.error==runtime::ProgrammaticInkError::kBusy ? "BUSY" : "REJECTED");
            J reply={{"ok",true},{"changed",!result.affected.empty()},{"affectedObjectIds",ids(result.affected)}};
            if (!result.affected.empty()) reply["commit"]={{"operationId",hexId(result.operationId)},
                {"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}};
            return reply;
        }
        if (command == "insertRoundStroke") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticRoundStrokeInsert request;
            try {
                const std::set<std::string> fields{"command","objectId","generation","transform","brush","seed","knots"};
                if(j.size()!=fields.size()) throw std::invalid_argument("stroke fields");
                for(const auto& field:j.items()) if(!fields.contains(field.key())) throw std::invalid_argument("stroke field");
                request.objectId=rawId(j.at("objectId")); request.generation=decimal(j.at("generation"));
                request.seed=decimal(j.at("seed"));
                const auto& matrix=j.at("transform");
                if(!matrix.is_array() || matrix.size()!=6 || !std::all_of(matrix.begin(),matrix.end(),[](const J& x){return x.is_number();})) throw std::invalid_argument("stroke matrix");
                request.transform=matrix.get<std::array<double,6>>();
                const auto& brush=j.at("brush");
                const std::set<std::string> brushFields{"size","color","opacity","roundMode","pressureSource"};
                if(!brush.is_object() || brush.size()!=brushFields.size()) throw std::invalid_argument("stroke brush");
                for(const auto& field:brush.items()) if(!brushFields.contains(field.key())) throw std::invalid_argument("stroke brush field");
                request.brush.size=brush.at("size").get<double>(); request.brush.opacity=brush.at("opacity").get<double>();
                if(!brush.at("color").is_array() || brush.at("color").size()!=4 || !std::all_of(brush.at("color").begin(),brush.at("color").end(),[](const J& x){return x.is_number();})) throw std::invalid_argument("stroke color");
                request.brush.color=brush.at("color").get<std::array<double,4>>();
                request.brush.roundMode=static_cast<foundation::InkRoundMode>(unsignedValue(brush.at("roundMode"),2));
                request.brush.pressureSource=static_cast<foundation::InkPressureSource>(unsignedValue(brush.at("pressureSource"),2));
                const auto& knots=j.at("knots"); if(!knots.is_array() || knots.empty() || knots.size()>262144) throw std::invalid_argument("stroke knots");
                request.knots.reserve(knots.size());
                for(const auto& knot:knots) {
                    if(!knot.is_array() || knot.size()!=3 || !knot[0].is_number() || !knot[1].is_number()) throw std::invalid_argument("stroke knot");
                    request.knots.push_back({knot[0].get<double>(),knot[1].get<double>(),static_cast<std::uint16_t>(unsignedValue(knot[2],65535))});
                }
            } catch (...) {return error("INVALID_ARGUMENT");}
            const auto result=facade().insertProgrammaticRoundStroke(request);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":result.error==runtime::ProgrammaticInkError::kPermission?"PERMISSION_DENIED":"REJECTED");
            return {{"ok",true},{"objectId",hexId(result.objectId)},{"commit",{{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},{"ordinal",std::to_string(result.ordinal)}}}};
        }
        if (command == "readRoundStroke") {
            if (!bytes.empty() || j.size()!=2 || !j.contains("objectId")) return error("INVALID_ARGUMENT");
            foundation::ObjectId id;
            try { id=rawId(j.at("objectId")); } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result=facade().readProgrammaticRoundStroke(id);
            if(result.error!=runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ProgrammaticInkError::kBusy?"BUSY":result.error==runtime::ProgrammaticInkError::kStale?"STALE":"UNSUPPORTED");
            J knots=J::array(); for(const auto& knot:result.knots) knots.push_back({knot.x,knot.y,knot.pressure});
            const auto& brush=result.brush;
            return {{"ok",true},{"value",{{"id",hexId(result.objectId)},{"kind","roundStroke"},
                {"generation",std::to_string(result.generation)},{"transform",result.transform},
                {"brush",{{"size",brush.size},{"color",brush.color},{"opacity",brush.opacity},
                    {"roundMode",static_cast<unsigned>(brush.roundMode)},{"pressureSource",static_cast<unsigned>(brush.pressureSource)}}},
                {"seed",std::to_string(result.seed)},{"knots",std::move(knots)}}}};
        }
        if (command == "submitStroke") {
            if (!bytes.empty()) return error("INVALID_ARGUMENT");
            runtime::ProgrammaticStrokeRequest request;
            try {
            const std::set<std::string> fields{"command", "brush", "samples", "objectId", "generation"};
            for (const auto& field : j.items()) if (!fields.contains(field.key())) throw std::invalid_argument("stroke field");
            if (j.contains("objectId")) request.objectId=rawId(j.at("objectId"));
            if (j.contains("generation")) request.generation=decimal(j.at("generation"));
            const auto& brush = j.at("brush");
            const std::set<std::string> brushFields{"size", "color", "opacity", "roundMode", "pressureSource"};
            if (!brush.is_object()) throw std::invalid_argument("brush");
            for (const auto& field : brush.items()) if (!brushFields.contains(field.key())) throw std::invalid_argument("brush field");
            request.brush.size = brush.at("size").get<double>();
            if (!brush.at("color").is_array() || brush.at("color").size()!=4 ||
                !std::all_of(brush.at("color").begin(),brush.at("color").end(),[](const J& v){return v.is_number();}))
                throw std::invalid_argument("brush color");
            request.brush.color = brush.at("color").get<std::array<double,4>>();
            request.brush.opacity = brush.value("opacity", 1.0);
            if (brush.contains("roundMode")) request.brush.roundMode = static_cast<foundation::InkRoundMode>(unsignedValue(brush.at("roundMode"), 2));
            if (brush.contains("pressureSource")) request.brush.pressureSource = static_cast<foundation::InkPressureSource>(unsignedValue(brush.at("pressureSource"), 2));
            const auto& input = j.at("samples");
            if (!input.is_array() || input.empty() || input.size() > 262144) throw std::invalid_argument("stroke samples");
            request.samples.reserve(input.size());
            for (const auto& sample : input) {
                const std::set<std::string> sampleFields{"x", "y", "tMs", "pressure"};
                if (!sample.is_object()) throw std::invalid_argument("stroke sample");
                for (const auto& field : sample.items()) if (!sampleFields.contains(field.key())) throw std::invalid_argument("stroke sample field");
                const auto& time = sample.at("tMs");
                if (!time.is_number_integer() || (time.is_number_unsigned() ? time.get<std::uint64_t>() > 18446744073709ULL :
                    time.get<std::int64_t>() < 0 || time.get<std::int64_t>() > 18446744073709LL)) throw std::invalid_argument("stroke time");
                runtime::ProgrammaticInkSample point;
                point.x=sample.at("x").get<double>(); point.y=sample.at("y").get<double>();
                point.timestampNs=time.get<std::uint64_t>() * 1000000ULL;
                if (sample.contains("pressure")) point.pressure=sample.at("pressure").get<double>();
                request.samples.push_back(point);
            }
            } catch (...) { return error("INVALID_ARGUMENT"); }
            const auto result = facade().submitProgrammaticStroke(request);
            if (result.error != runtime::ProgrammaticInkError::kNone)
                return error(result.error==runtime::ProgrammaticInkError::kInvalid ? "INVALID_ARGUMENT" :
                             result.error==runtime::ProgrammaticInkError::kPermission ? "PERMISSION_DENIED" :
                             result.error==runtime::ProgrammaticInkError::kBusy ? "BUSY" :
                             result.error==runtime::ProgrammaticInkError::kStale ? "STALE" : "REJECTED");
            return {{"ok",true},{"objectId",hexId(result.objectId)},
                    {"commit",{{"operationId",hexId(result.operationId)},{"runtimeEpoch",std::to_string(result.runtimeEpoch)},
                               {"ordinal",std::to_string(result.ordinal)}}}};
        }
        if(command=="vectorPath") {
            const auto action=j.at("action").get<std::string>();const std::set<std::string> allowed=action=="create"?std::set<std::string>{"command","action","objectId","commands","fillRule","x","y"}:std::set<std::string>{"command","action","objectId"};
            if(action!="create"&&action!="read")throw std::invalid_argument("path action");for(const auto& e:j.items())if(!allowed.contains(e.key()))throw std::invalid_argument("path field");
            if(action=="create") {
                runtime::VectorPathCreateRequest request;request.objectId=j.contains("objectId")?rawId(j.at("objectId")):foundation::ObjectId{};if(j.contains("objectId")&&request.objectId.isZero())throw std::invalid_argument("zero object id");request.transform.tx=j.value("x",0.);request.transform.ty=j.value("y",0.);
                const auto rule=j.value("fillRule",std::string("nonzero"));if(rule!="nonzero"&&rule!="evenodd")throw std::invalid_argument("fill rule");request.geometry.fill_rule=rule=="evenodd"?semantic::FillRule::kEvenOdd:semantic::FillRule::kNonZero;
                const auto point=[](const J& value){if(!value.is_array()||value.size()!=2)throw std::invalid_argument("path point tuple");const auto p=value.get<std::array<double,2>>();if(!std::isfinite(p[0])||!std::isfinite(p[1]))throw std::invalid_argument("path point");return semantic::Vec2{p[0],p[1]};};
                const auto& commands=j.at("commands");if(!commands.is_array()||commands.empty()||commands.size()>4096)throw std::invalid_argument("path commands");
                for(const auto& c:commands){if(!c.is_object())throw std::invalid_argument("path command");const auto op=c.at("op").get<std::string>();const std::set<std::string> fields=op=="close"?std::set<std::string>{"op"}:op=="quad"?std::set<std::string>{"op","control","point"}:op=="cubic"?std::set<std::string>{"op","control1","control2","point"}:std::set<std::string>{"op","point"};for(const auto& e:c.items())if(!fields.contains(e.key()))throw std::invalid_argument("path command field");
                    if(op=="move")request.geometry.commands.push_back(semantic::MoveTo{point(c.at("point"))});else if(op=="line")request.geometry.commands.push_back(semantic::LineTo{point(c.at("point"))});else if(op=="quad")request.geometry.commands.push_back(semantic::QuadTo{point(c.at("control")),point(c.at("point"))});else if(op=="cubic")request.geometry.commands.push_back(semantic::CubicTo{point(c.at("control1")),point(c.at("control2")),point(c.at("point"))});else if(op=="close")request.geometry.commands.push_back(semantic::ClosePath{});else throw std::invalid_argument("path op");}
                const auto result=facade().createVectorPath(request);if(!result.applied)return error(result.error==runtime::VectorPathError::kBusy?"BUSY":result.error==runtime::VectorPathError::kInvalid?"INVALID_ARGUMENT":"REJECTED");return {{"ok",true},{"objectId",hexId(result.objectId)},{"generation",std::to_string(result.generation)}};
            }
            const auto result=facade().readVectorPath(j.contains("objectId")?rawId(j.at("objectId")):foundation::ObjectId{});J commands=J::array();
            const auto p=[](semantic::Vec2 v){return J::array({v.x,v.y});};for(const auto& pathCommand:result.geometry.commands)commands.push_back(std::visit([&](const auto& c)->J{using T=std::decay_t<decltype(c)>;if constexpr(std::is_same_v<T,semantic::MoveTo>)return {{"op","move"},{"point",p(c.point)}};else if constexpr(std::is_same_v<T,semantic::LineTo>)return {{"op","line"},{"point",p(c.end)}};else if constexpr(std::is_same_v<T,semantic::QuadTo>)return {{"op","quad"},{"control",p(c.control)},{"point",p(c.end)}};else if constexpr(std::is_same_v<T,semantic::CubicTo>)return {{"op","cubic"},{"control1",p(c.control1)},{"control2",p(c.control2)},{"point",p(c.end)}};else return {{"op","close"}};},pathCommand));
            return {{"ok",true},{"value",{{"available",result.available},{"objectId",hexId(result.objectId)},{"fillRule",result.geometry.fill_rule==semantic::FillRule::kEvenOdd?"evenodd":"nonzero"},{"commands",commands},{"transform",{result.transform.a,result.transform.b,result.transform.c,result.transform.d,result.transform.tx,result.transform.ty}},{"appearance",appearanceValues(result.appearance)},{"generation",std::to_string(result.generation)}}}};
        }
        if(command=="clipboard") {
            const auto action=j.at("action").get<std::string>();
            const std::map<std::string,runtime::ClipboardAction> actions{{"copy",runtime::ClipboardAction::kCopy},{"cut",runtime::ClipboardAction::kCut},{"duplicate",runtime::ClipboardAction::kDuplicate},{"paste",runtime::ClipboardAction::kPaste}};
            if(!actions.contains(action))throw std::invalid_argument("clipboard action");
            const std::set<std::string> fields=action=="copy"?std::set<std::string>{"command","action"}:action=="cut"?std::set<std::string>{"command","action","stamp"}:std::set<std::string>{"command","action","offset","stamp"};
            for(const auto& f:j.items())if(!fields.contains(f.key()))throw std::invalid_argument("clipboard field");
            runtime::ClipboardRequest request;request.action=actions.at(action);
            if(action!="copy")request.stamp=parseStamp(j.at("stamp"));
            if(action=="paste")request.bytes=bytes;
            else if(!bytes.empty())throw std::invalid_argument("clipboard bytes");
            if(j.contains("offset")){const auto& v=j.at("offset");if(!v.is_array()||v.size()!=2||!v[0].is_number()||!v[1].is_number())throw std::invalid_argument("clipboard offset");request.offsetX=v[0].get<double>();request.offsetY=v[1].get<double>();}
            const auto result=facade().clipboardCommand(request);
            if(!result.applied)return error(result.error==runtime::ClipboardError::kStale?"STALE_CLIPBOARD":result.error==runtime::ClipboardError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::ClipboardError::kUnsupported?"UNSUPPORTED_CLIPBOARD":result.error==runtime::ClipboardError::kResourceUnavailable?"CLIPBOARD_RESOURCE_UNAVAILABLE":result.error==runtime::ClipboardError::kLocked?"LOCKED":"BUSY");
            outputBytes=result.bytes;
            return {{"ok",true},{"applied",true},{"changed",result.changed},{"generation",std::to_string(result.generation)},{"value",{{"version",1},{"stamp",stampJson(result.stamp)},{"roots",ids(result.roots)},{"objectCount",result.objectCount}}}};
        }
        if(command=="appearance") {
            const auto action=j.at("action").get<std::string>();
            const std::map<std::string,std::set<std::string>> fields{{"read",{}},{"readDefaults",{}},{"patch",{"patch","stamp","eligible"}},{"defaults",{"patch"}},{"begin",{"stamp","eligible"}},{"preview",{"token","patch"}},{"commit",{"token"}},{"cancel",{"token"}}};
            const auto accepted=fields.find(action);if(accepted==fields.end())throw std::invalid_argument("appearance action");
            for(const auto& f:j.items())if(f.key()!="command"&&f.key()!="action"&&!accepted->second.contains(f.key()))throw std::invalid_argument("appearance command");
            if(action=="read"||action=="readDefaults"){
                const auto s=facade().readAppearance(action=="readDefaults");J objects=J::array();for(const auto& o:s.objects)objects.push_back({{"objectId",hexId(o.object)},{"values",appearanceValues(o.values)}});
                return {{"ok",true},{"value",{{"available",s.available},{"writable",s.writable},{"stamp",stampJson(s.stamp)},{"eligible",ids(s.eligible)},{"excluded",ids(s.excluded)},{"fillEligible",ids(s.fillEligible)},{"fillExcluded",ids(s.fillExcluded)},{"strokeEligible",ids(s.strokeEligible)},{"strokeExcluded",ids(s.strokeExcluded)},{"radiusEligible",ids(s.radiusEligible)},{"radiusExcluded",ids(s.radiusExcluded)},{"values",appearanceValues(s.values)},{"mixed",s.mixed},{"objects",objects}}}};
            }
            const std::map<std::string,runtime::AppearanceAction> actions{{"patch",runtime::AppearanceAction::kPatch},{"defaults",runtime::AppearanceAction::kDefaults},{"begin",runtime::AppearanceAction::kBegin},{"preview",runtime::AppearanceAction::kPreview},{"commit",runtime::AppearanceAction::kCommit},{"cancel",runtime::AppearanceAction::kCancel}};
            const auto a=actions.find(action);if(a==actions.end())throw std::invalid_argument("appearance action");runtime::AppearanceRequest r;r.action=a->second;
            if(j.contains("patch"))r.patch=appearancePatch(j.at("patch"));
            if(action=="patch"||action=="begin"){r.stamp=parseStamp(j.at("stamp"));if(!j.at("eligible").is_array()||j.at("eligible").size()>65535)throw std::invalid_argument("appearance roots");for(const auto& id:j.at("eligible"))r.eligible.push_back(rawId(id));}
            if(action=="preview"||action=="commit"||action=="cancel"){try{const auto& t=j.at("token");if(!t.is_object()||t.size()!=2)throw std::invalid_argument("appearance token");r.token={parseStamp(t.at("stamp")),decimal(t.at("serial"))};}catch(...){runtime::AppearanceRequest cancel;cancel.action=runtime::AppearanceAction::kCancel;(void)facade().appearanceCommand(cancel);throw;}}
            const auto result=facade().appearanceCommand(r);
            if(!result.applied)return error(result.error==runtime::AppearanceError::kStale?"STALE_APPEARANCE":result.error==runtime::AppearanceError::kInvalid?"INVALID_ARGUMENT":result.error==runtime::AppearanceError::kBusy?"BUSY":"REJECTED");
            return {{"ok",true},{"applied",true},{"changed",result.changed},{"generation",std::to_string(result.generation)},{"token",{{"stamp",stampJson(result.token.stamp)},{"serial",std::to_string(result.token.serial)}}}};
        }
        if(command=="table"){
            const auto action=j.at("action").get<std::string>();
            const std::map<std::string,runtime::TableAction> actions{{"create",runtime::TableAction::kCreate},{"select",runtime::TableAction::kSelect},{"insertRow",runtime::TableAction::kInsertRow},{"insertColumn",runtime::TableAction::kInsertColumn},{"removeRow",runtime::TableAction::kRemoveRow},{"removeColumn",runtime::TableAction::kRemoveColumn},{"rowHeight",runtime::TableAction::kRowHeight},{"columnWidth",runtime::TableAction::kColumnWidth},{"cellStyle",runtime::TableAction::kCellStyle},{"gridStyle",runtime::TableAction::kGridStyle},{"next",runtime::TableAction::kNextCell},{"previous",runtime::TableAction::kPreviousCell},{"fill",runtime::TableAction::kFill},{"clearContent",runtime::TableAction::kClearContent}};
            const auto id=j.contains("objectId")?rawId(j.at("objectId")):foundation::ObjectId{};
            if(j.contains("objectId")&&(id.isZero()||action=="create"))throw std::invalid_argument("table object identity");
            if(action!="create"&&action!="read"&&action!="next"&&action!="previous"&&!j.contains("objectId"))throw std::invalid_argument("table object identity");
            if(action=="read"){
                if(j.size()>(j.contains("objectId")?3U:2U))throw std::invalid_argument("table read field");
                const auto s=facade().readTable(id);if(!s.available)return {{"ok",true},{"value",{{"available",false}}}};
                J rows=J::array(),columns=J::array(),cells=J::array();
                for(const auto& a:s.content.rows)rows.push_back({{"id",hexId(a.id)},{"size",a.size}});
                for(const auto& a:s.content.columns)columns.push_back({{"id",hexId(a.id)},{"size",a.size}});
                for(const auto& cell:s.content.cells){std::string text;J format=J::object();bool mixed=false;std::optional<semantic::TextStyle> first;
                    bool firstParagraph=true;for(const auto& p:cell.text.document.paragraphs){if(!firstParagraph)text+="\n";firstParagraph=false;for(const auto& run:p.runs){text+=run.text;if(first&&*first!=run.style)mixed=true;if(!first){first=run.style;runtime::TextFormatPatch patch;patch.color=std::array<float,4>{run.style.color.r,run.style.color.g,run.style.color.b,run.style.color.a};patch.fontSize=run.style.font_size;if(run.style.font_resource_id)patch.font=run.style.font_resource_id->value;patch.bold=run.style.weight>=600;patch.alignment=static_cast<unsigned>(p.style.alignment);format=jsonFormat(patch);}}}
                    cells.push_back({{"text",text},{"fill",{cell.fill.r,cell.fill.g,cell.fill.b,cell.fill.a}},{"format",format},{"mixedFormat",mixed}});}
                return {{"ok",true},{"value",{{"available",true},{"editable",s.editable},{"objectId",hexId(s.object)},{"rowId",hexId(s.row)},{"columnId",hexId(s.column)},{"rows",rows},{"columns",columns},{"cells",cells},{"grid",{{"version",s.content.grid.version},{"color",{s.content.grid.color.r,s.content.grid.color.g,s.content.grid.color.b,s.content.grid.color.a}},{"width",s.content.grid.width}}},{"generation",std::to_string(s.generation)}}}};
            }
            const auto it=actions.find(action);if(it==actions.end())throw std::invalid_argument("table action");
            if (action == "fill" || action == "clearContent") {
                const bool fill = action == "fill";
                if (!j.contains("generation") || j.size() != (fill ? 5U : 4U) ||
                    (fill && !j.contains("fill"))) throw std::invalid_argument("table bulk edit fields");
            }
            const std::set<std::string> allowed{"command","action","objectId","rowId","columnId","generation","rows","columns","index","x","y","size","fill","format","color","width"};for(const auto& field:j.items())if(!allowed.contains(field.key()))throw std::invalid_argument("table field");
            const auto number=[](const J& v){if(!v.is_number())throw std::invalid_argument("table number");const auto n=v.get<double>();if(!std::isfinite(n))throw std::invalid_argument("table number");return n;};
            runtime::TableRequest r;r.action=it->second;r.object=id;r.generation=decimal(j.at("generation"));
            if(j.contains("rowId"))r.row=rawId(j.at("rowId"));if(j.contains("columnId"))r.column=rawId(j.at("columnId"));
            if(j.contains("rows"))r.rows=unsignedValue(j.at("rows"),64);if(j.contains("columns"))r.columns=unsignedValue(j.at("columns"),64);if(j.contains("index"))r.index=unsignedValue(j.at("index"),64);
            if(j.contains("x"))r.x=number(j.at("x"));if(j.contains("y"))r.y=number(j.at("y"));if(j.contains("size"))r.size=number(j.at("size"));
            const auto color=[](const J& v){if(!v.is_array()||v.size()!=4||!std::all_of(v.begin(),v.end(),[](const auto& n){return n.is_number();}))throw std::invalid_argument("table color");const auto c=v.get<std::array<float,4>>();for(auto n:c)if(!std::isfinite(n)||n<0||n>1)throw std::invalid_argument("table color");return c;};
            if(j.contains("fill"))r.fill=color(j.at("fill"));if(j.contains("color"))r.gridColor=color(j.at("color"));if(j.contains("width"))r.gridWidth=number(j.at("width"));if(j.contains("format"))r.format=parseFormat(j.at("format"));
            const auto result=facade().tableCommand(r);if(result.pending)return {{"ok",true},{"pendingToken",pendingTicket(result.pendingSerial)},{"objectId",hexId(result.object)}};return {{"ok",result.applied},{"code","TABLE_REJECTED"},{"objectId",hexId(result.object)},{"generation",std::to_string(result.generation)}};
        }
        if (command == "sticky") {
            if (j.at("action") == "read") {
                const auto s = facade().readSelectedSticky();
                return {{"ok", true},
                        {"value",
                         {{"available", s.available},
                          {"objectId", hexId(s.objectId)},
                          {"width", s.content.width},
                          {"height", s.content.height}}}};
            }
            runtime::StickyCreateRequest r;
            r.objectId = j.contains("objectId") ? rawId(j.at("objectId")) : foundation::ObjectId{};
            if(j.contains("objectId") && r.objectId.isZero())throw std::invalid_argument("zero object id");
            r.content = {j.at("size"), j.at("size")};
            r.transform.tx = j.value("x", 0.0);
            r.transform.ty = j.value("y", 0.0);
            r.preserveSelection = j.value("preserveSelection",false);
            const auto result = facade().createSticky(r);
            if(result.state==runtime::ConnectorCommandState::kPending)return {{"ok",true},{"pendingToken",pendingTicket(result.pendingSerial)},{"objectId",hexId(result.objectId)}};
            return {{"ok", result.state == runtime::ConnectorCommandState::kApplied},
                    {"code", "STICKY_REJECTED"},
                    {"objectId", hexId(result.objectId)}};
        }
        if (command == "multi") {
            auto& f = facade();
            const auto action = j.at("action").get<std::string>();
            if (action == "permission")
                return {{"ok",
                         f.setMultiSelectionPermission(
                             static_cast<runtime::MultiSelectionPermissionMode>(
                                 unsignedValue(j.at("mode"), 2)))},
                        {"code", "PERMISSION_REJECTED"}};
            const auto projection = f.readMultiSelection();
            if (action == "read") {
                J properties = J::object();
                for (const auto& [field, p] : projection.properties) {
                    J excluded = J::array();
                    for (const auto& e : p.excluded)
                        excluded.push_back({{"objectId", hexId(e.object)}, {"reason", e.reason}});
                    properties[std::to_string(field)] = {
                        {"total", p.total},
                        {"eligible", ids(p.eligible)},
                        {"excluded", excluded},
                        {"mixed", p.mixed},
                        {"partial", p.partial},
                        {"available", p.editAvailable},
                        {"availability", p.availability},
                        {"strokeWidthAvailable", p.strokeWidthAvailable},
                        {"uniformValue",
                         p.uniformValue ? propertyJson(*p.uniformValue) : J(nullptr)}};
                }
                return {{"ok", true},
                        {"value",
                         {{"available", projection.available},
                          {"stamp", stampJson(projection.stamp)},
                          {"roots", ids(projection.roots)},
                          {"properties", properties}}}};
            }
            const auto stamp = parseStamp(j.at("stamp"));
            const auto eligible = parseIds(j.at("eligible"));
            if (action == "values") {
                const auto values = f.readMultiSelectionPropertyValues(
                    unsignedValue(j.at("field"), 0xFFFFFFFFU), stamp, eligible);
                if (!values)
                    return error("STALE_OR_UNAVAILABLE");
                J out = J::array();
                for (const auto& v : *values)
                    out.push_back(
                        {{"objectId", hexId(v.object)}, {"value", propertyJson(v.value)}});
                return {{"ok", true}, {"value", out}};
            }
            const auto id = ++sequence;
            const auto queued =
                action == "width"
                    ? f.submitMultiSelectionStrokeWidth(j.at("width"), stamp, eligible, 0x4A53, id)
                    : f.submitMultiSelectionProperty(unsignedValue(j.at("field"), 0xFFFFFFFFU),
                                                     parseProperty(j.at("value")),
                                                     stamp,
                                                     eligible,
                                                     0x4A53,
                                                     id);
            if (!queued.queued)
                return {{"ok", false},
                        {"code", "MULTI_ADMISSION_REJECTED"},
                        {"state", queued.state},
                        {"error", queued.error}};
            if (!owner->ownerPump())
                return error("PUMP_REJECTED");
            const auto result = f.multiSelectionReceipt(0x4A53, id);
            if (!result)
                return error("RECEIPT_MISSING");
            return {{"ok", result->applied},
                    {"code", "MULTI_REJECTED"},
                    {"state", result->state},
                    {"error", result->error},
                    {"changed", ids(result->changed)},
                    {"unchanged", ids(result->unchanged)}};
        }
        if (command == "resource") {
            const auto action = j.at("action").get<std::string>();
            if (action == "list") {
                const auto snapshot = owner->resourceSnapshot();
                if (!snapshot)
                    return error("RESOURCE_SNAPSHOT_UNAVAILABLE");
                J entries = J::array();
                for (const auto& e : snapshot->manifest.entries) {
                    const auto token = owner->resourceToken(e.resource_id.value);
                    entries.push_back({{"resourceId", hexId(e.resource_id.value)},
                                       {"kind", e.resource_kind},
                                       {"revision", std::to_string(e.resource_revision)},
                                       {"sha256", e.content_hash},
                                       {"byteLength", std::to_string(e.byte_length)},
                                       {"decodeVersion", e.decode_version},
                                       {"layoutVersion", e.layout_version},
                                       {"metadata", e.metadata},
                                       {"token", token ? tokenJson(*token) : J(nullptr)}});
                }
                return {{"ok", true},
                        {"value",
                         {{"revision", std::to_string(snapshot->manifest.manifest_revision)},
                          {"binding", std::to_string(snapshot->documentBinding)},
                          {"entries", entries}}}};
            }
            if (action == "bytes") {
                const auto resource = owner->readResourceBytes(parseResourceToken(j.at("token")));
                if (!resource)
                    return error("RESOURCE_BYTES_UNAVAILABLE");
                outputBytes = *resource;
                return {{"ok", true}};
            }
            if (action == "token") {
                const auto t = owner->resourceToken(rawId(j.at("objectId")));
                return {{"ok", true}, {"value", t ? tokenJson(*t) : J(nullptr)}};
            }
            if (action == "publish") {
                auto token = parseResourceToken(j.at("token"));
                if (!owner->publishResourceBytes(token, bytes) || !owner->ownerPump())
                    return error("RESOURCE_REJECTED");
                const auto r = owner->resourceReceipt(token.resourceId);
                if (!r || r->token != token)
                    return error("RESOURCE_RECEIPT_MISSING");
                return {{"ok",
                         r->state == runtime::ResourceBindingState::kBytesValidated ||
                             r->state == runtime::ResourceBindingState::kDecodeReady ||
                             r->state == runtime::ResourceBindingState::kLayoutReady},
                        {"code", "RESOURCE_REJECTED"},
                        {"state", r->state}};
            }
            if (action == "receipt") {
                const auto r = owner->resourceReceipt(rawId(j.at("objectId")));
                return {{"ok", true},
                        {"value",
                         r ? J{{"token", tokenJson(r->token)},
                               {"state", r->state},
                               {"byteLength", r->byteLength},
                               {"changed", r->changed}}
                           : J(nullptr)}};
            }
            return error("UNSUPPORTED");
        }
        if (command == "pointer") {
            G5_SCOPE(g5Dispatch,g5::Tag::input,g5::Purpose::input);
            input::PlatformPointerSample p;
            p.source = j.at("source");
            p.pointer = j.at("pointer");
#if defined(__EMSCRIPTEN__)
            // Private Web transport. Each little-endian record contains a DOM
            // nanosecond timestamp (f64), five f32 values and four flag bits.
            // Validate the entire contiguous Move before touching ingress.
            if (j.contains("moveCount")) {
                constexpr std::size_t stride = 32;
                const auto count = unsignedValue(j.at("moveCount"), 64);
                if (count == 0 || bytes.size() != count * stride || j.at("phase") != 1 ||
                    p.source < 1 || p.source > 3 || !p.pointer ||
                    sequence > std::numeric_limits<std::uint64_t>::max() - count)
                    return error("INVALID_INPUT");
                const auto id = std::pair{p.source, p.pointer};
                const auto contact = contacts.find(id);
                if (contact == contacts.end()) return error("INPUT_REJECTED");
                auto previous = contactTimes.at(id);
                input::PlatformPointerBatch batch;
                batch.samples.reserve(count);
                p.capabilities.tool = p.source == 3 ? input::PointerTool::kFinger
                                      : p.source == 2 ? input::PointerTool::kPen
                                                      : input::PointerTool::kUnknown;
                p.phase = input::PointerPhase::kMove;
                for (std::size_t i = 0; i < count; ++i) {
                    const auto* row = bytes.data() + i * stride;
                    double timestamp;
                    std::uint32_t flags;
                    std::memcpy(&timestamp, row, 8);
                    std::memcpy(&p.x, row + 8, 4);
                    std::memcpy(&p.y, row + 12, 4);
                    std::memcpy(&p.pressure, row + 16, 4);
                    std::memcpy(&p.contact.width, row + 20, 4);
                    std::memcpy(&p.contact.height, row + 24, 4);
                    std::memcpy(&flags, row + 28, 4);
                    if (!(timestamp > 0 && timestamp < 0x1p64) || std::trunc(timestamp) != timestamp ||
                        !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.pressure) ||
                        !std::isfinite(p.contact.width) || !std::isfinite(p.contact.height) || flags > 15)
                        return error("INVALID_INPUT");
                    p.timestampNs = static_cast<std::uint64_t>(timestamp);
                    if (p.timestampNs <= previous) return error("INVALID_INPUT");
                    previous = p.timestampNs;
                    p.sequence = sequence + i + 1;
                    p.capabilities.pressure = (flags & 1) != 0;
                    p.contact.available = p.capabilities.contactGeometry = (flags & 2) != 0;
                    p.capabilities.coalescedHistory = (flags & 4) != 0;
                    p.provenance = p.capabilities.coalescedHistory ? input::SampleProvenance::kCoalescedHistory
                                                                  : input::SampleProvenance::kConfirmedCurrent;
                    p.modifiers = (flags & 8) ? input::PointerModifiers::kShift : input::PointerModifiers::kNone;
                    batch.samples.push_back(p);
                }
                sequence += count;
                const bool ok = owner->submitContact(contact->second, batch);
                if (ok) contactTimes.at(id) = previous;
                G5_OBSERVE(g5::Kind::Terminal,g5::Tag::input_result,true,ok,1,p.source,p.pointer,p.sequence);
                return {{"ok", ok}, {"code", "INPUT_REJECTED"}};
            }
#endif
            p.sequence = ++sequence;
            p.timestampNs = j.at("timestampNs");
            p.x = j.at("x");
            p.y = j.at("y");
            const auto phase = unsignedValue(j.at("phase"), 3);
            if (p.source < 1 || p.source > 3 || phase > 3)
                return error("INVALID_INPUT");
            p.phase = phase == 0   ? input::PointerPhase::kDown
                      : phase == 1 ? input::PointerPhase::kMove
                      : phase == 2 ? input::PointerPhase::kUp
                                   : input::PointerPhase::kCancel;
            p.pressure = j.value("pressure", 0.0F);
            p.capabilities.pressure = j.value("pressureAvailable", false);
            p.capabilities.tool = p.source == 3   ? input::PointerTool::kFinger
                                  : p.source == 2 ? input::PointerTool::kPen
                                                  : input::PointerTool::kUnknown;
            p.contact = {j.value("width", 0.0F),
                         j.value("height", 0.0F),
                         0,
                         j.value("geometryAvailable", false)};
            p.capabilities.contactGeometry = p.contact.available;
            p.capabilities.coalescedHistory = j.value("historical", false);
            p.provenance = p.capabilities.coalescedHistory
                               ? input::SampleProvenance::kCoalescedHistory
                               : input::SampleProvenance::kConfirmedCurrent;
            p.modifiers = j.value("shift", false) ? input::PointerModifiers::kShift
                                                  : input::PointerModifiers::kNone;
            input::PlatformPointerBatch batch;
            batch.samples = {p};
            const auto id = std::pair{p.source, p.pointer};
            bool ok = false;
            if (phase == 0) {
                if (contacts.contains(id))
                    return error("DUPLICATE_CONTACT");
                if (auto key = owner->beginContact(batch)) {
                    contacts[id] = *key;
                    contactTimes[id] = p.timestampNs;
                    ok = true;
                }
            } else if (auto it = contacts.find(id); it != contacts.end()) {
                // A late terminal from an older contact must not close a
                // reused native pointer. The DOM collector enforces this too.
                if (phase >= 2 && p.timestampNs < contactTimes.at(id))
                    return error("INPUT_REJECTED");
                ok = owner->submitContact(it->second, batch);
                if (ok)
                    contactTimes[id] = p.timestampNs;
                if (phase >= 2) {
                    // Tool/commit rejection is distinct from pointer lifetime.
                    // Ingress may already have retired Up. If it has not,
                    // cancel this exact generation without accepting the edit.
                    if (!ok && sequence < std::numeric_limits<std::uint64_t>::max()) {
                        const auto last = std::max(contactTimes.at(id), p.timestampNs);
                        const auto time = last == std::numeric_limits<std::uint64_t>::max() ? last : last + 1;
                        (void)owner->cancelContact(it->second, ++sequence, time);
                    }
                    contacts.erase(it);
                    contactTimes.erase(id);
                }
            }
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            if(!ok)std::fprintf(stderr,"AXIOM_INPUT_REJECT phase=%u source=%llu pointer=%llu sequence=%llu\n",phase,
                static_cast<unsigned long long>(p.source),static_cast<unsigned long long>(p.pointer),static_cast<unsigned long long>(p.sequence));
#endif
            G5_OBSERVE(g5::Kind::Terminal,g5::Tag::input_result,true,ok,phase,p.source,p.pointer,p.sequence);
#if defined(__EMSCRIPTEN__)
            if (ok && phase == 0) {
                const auto tool = facade().readCanvasControlSnapshot(target()).tool;
                return {{"ok", true}, {"batchMoves", tool == runtime::CanvasToolKind::kInk ||
                                                     tool == runtime::CanvasToolKind::kEraser}};
            }
#endif
            return {{"ok", ok}, {"code", "INPUT_REJECTED"}};
        }
        if (command == "hover") {
            const float x = j.at("x"), y = j.at("y");
            const bool changed = owner->hoverSelectionAtViewPoint(x,y);
            return {{"ok", true}, {"changed", changed},
                    {"cursor", runtime::RuntimePlatformAccess::selectionCursor(*owner,x,y)}};
        }
        if (command == "control") {
            auto r = request();
            auto& p = r.payload;
            const auto kind = j.at("kind").get<std::string>();
            if (j.contains("expectedGeneration")) {
                const auto s = facade().readCanvasControlSnapshot(r.target);
                if (s.semanticGeneration != decimal(j.at("expectedGeneration")) ||
                    s.selectionRevision != decimal(j.at("expectedSelectionRevision")))
                    return error("STALE_TARGET");
            }
            if (kind == "tool") {
                p.kind = K::kSelectTool;
                p.tool = static_cast<runtime::CanvasToolKind>(unsignedValue(j.at("value"), 4));
            } else if (kind == "preset") {
                p.kind = K::kSelectPreset;
                p.preset = {j.at("profileId"), unsignedValue(j.at("revision"), 0xffffffffU)};
            } else if (kind == "shape") {
                p.kind = K::kSelectCreationPreset;
                p.creationPreset =
                    static_cast<runtime::CanvasCreationPreset>(unsignedValue(j.at("value"), kMaxCreationPreset));
            } else if (kind == "background") {
                p.kind = K::kDocumentBackground;
                p.background = parseDocumentBackground(j.at("value"));
            } else if (kind == "selectionMode") {
                p.kind = K::kSelectionAcquisitionMode;
                p.selectionAcquisitionMode =
                    static_cast<runtime::CanvasSelectionMode>(unsignedValue(j.at("value"), 2));
            } else if(kind=="inkBrush"){
                p.kind=K::kInkBrushConfig;
                const auto& v=j.at("value");auto& c=p.brushConfig;
                // Public UI parameters do not replace the selected preset's
                // immutable evaluator/resource binding with revision 1.
                if(const auto selected=facade().readCanvasControlSnapshot(r.target).brushConfig)c=*selected;
                if(!v.is_object())throw std::invalid_argument("brush config");
                const std::array<const char*,26> allowed{"version","family","roundMode","pressureSource","size","opacity","color","markerAngle","markerFlatness","density","textureScale","deposition","wetEdge","laserFadeMs","laserTailLength","thinning","minWidthRatio","maxWidthRatio","streamline","smoothing","easing","pressureModel","startTaper","endTaper","startCap","endCap"};
                for(const auto& [key,value]:v.items()){(void)value;if(std::find(allowed.begin(),allowed.end(),key)==allowed.end())throw std::invalid_argument("unknown brush parameter");}
                const auto requested=v.contains("version")?unsignedValue(v.at("version"),3):c.version;
                if(!requested)throw std::invalid_argument("brush version");
                const bool widthLimits=c.version==3||requested==3;
                if(v.contains("minWidthRatio")&&!v.at("minWidthRatio").is_number())throw std::invalid_argument("minimum width ratio");
                if(v.contains("maxWidthRatio")&&!v.at("maxWidthRatio").is_number())throw std::invalid_argument("maximum width ratio");
                c.minWidthRatio=v.value("minWidthRatio",c.minWidthRatio);
                c.maxWidthRatio=v.value("maxWidthRatio",c.maxWidthRatio);
                bool tune=c.version>=2||requested>=2;
                const J currentTuning={{"thinning",c.thinning},{"streamline",c.streamline},{"smoothing",c.smoothing},
                    {"easing",static_cast<unsigned>(c.easing)},{"pressureModel",static_cast<unsigned>(c.pressureModel)},
                    {"startTaper",c.startTaper},{"endTaper",c.endTaper},{"startCap",c.startCap},{"endCap",c.endCap}};
                for(const auto& [key,value]:currentTuning.items())if(v.contains(key)&&v.at(key)!=value)tune=true;
                const bool fountainJoin=foundation::usesContinuousFountainJoin(c);
                c.family=static_cast<foundation::InkFamily>(unsignedValue(v.at("family"),6));
                if(c.family==foundation::InkFamily::kMarker&&fountainJoin)
                    c.signalVersion=3;
                if(v.contains("roundMode"))c.roundMode=static_cast<foundation::InkRoundMode>(unsignedValue(v.at("roundMode"),2));
                if(v.contains("pressureSource"))c.pressureSource=static_cast<foundation::InkPressureSource>(unsignedValue(v.at("pressureSource"),2));
                c.size=v.value("size",16.);c.opacity=v.value("opacity",1.);
                if(v.contains("color"))c.color=v.at("color").get<std::array<double,4>>();
                c.markerAngle=v.value("markerAngle",c.markerAngle);c.markerFlatness=v.value("markerFlatness",c.markerFlatness);
                c.density=v.value("density",c.density);c.textureScale=v.value("textureScale",c.textureScale);
                c.deposition=v.value("deposition",c.deposition);c.wetEdge=v.value("wetEdge",c.wetEdge);
                if(v.contains("laserFadeMs"))c.laserFadeMs=unsignedValue(v.at("laserFadeMs"),10000);
                c.laserTailLength=v.value("laserTailLength",c.laserTailLength);
                if(tune&&(c.family==foundation::InkFamily::kRound||c.family==foundation::InkFamily::kMarker||c.algorithmVersion==5||c.algorithmVersion==6)){
                    c.version=widthLimits?3:2;if(c.algorithmVersion<3){c.algorithmVersion=4;c.signalVersion=3;}
                    c.thinning=v.value("thinning",c.thinning);c.streamline=v.value("streamline",c.streamline);c.smoothing=v.value("smoothing",c.smoothing);
                    if(v.contains("easing"))c.easing=static_cast<foundation::InkEasing>(unsignedValue(v.at("easing"),4));
                    if(v.contains("pressureModel"))c.pressureModel=static_cast<foundation::InkPressureModel>(unsignedValue(v.at("pressureModel"),2));
                    c.startTaper=v.value("startTaper",c.startTaper);c.endTaper=v.value("endTaper",c.endTaper);
                    c.startCap=v.value("startCap",c.startCap);c.endCap=v.value("endCap",c.endCap);
                }
                if(tune&&c.family!=foundation::InkFamily::kRound&&c.family!=foundation::InkFamily::kMarker&&c.algorithmVersion!=5&&c.algorithmVersion!=6)
                    throw std::invalid_argument("tuning unsupported for this brush revision");
                if(!foundation::validInkBrushConfig(c))throw std::invalid_argument("invalid brush config");
            } else if (kind == "ink") {
                p.kind = K::kInkOptions;
                if (j.contains("size"))
                    p.ink.size = runtime::OptionPatch<float>::set(j.at("size"));
                if (j.contains("opacity"))
                    p.ink.opacity = runtime::OptionPatch<float>::set(j.at("opacity"));
                if (j.contains("color")) {
                    auto c = j.at("color").get<std::array<float, 4>>();
                    p.ink.color =
                        runtime::OptionPatch<runtime::RgbaColor>::set({c[0], c[1], c[2], c[3]});
                }
            } else if (kind == "eraser") {
                p.kind = K::kEraserOptions;
                p.eraser.mode =
                    runtime::OptionPatch<std::uint32_t>::set(unsignedValue(j.at("mode"), 2));
                if (j.contains("diameter"))
                    p.eraser.diameterLogicalPx = runtime::OptionPatch<float>::set(j.at("diameter"));
            } else if (kind == "undo")
                p.kind = K::kUndo;
            else if (kind == "redo")
                p.kind = K::kRedo;
            else if (kind == "clearInk") {
                if (!contacts.empty() || adapter->activeContacts() != 0) return error("BUSY");
                p.kind = K::kClearInk;
            }
            else if (kind == "clearCanvas" && adapter->annotationOverlay())
                p.kind = K::kClearCanvas;
            else if (kind == "panConstraint") {
                p.kind = K::kPanConstraint;
                if (!j.contains("horizontal") || !j.at("horizontal").is_boolean() ||
                    !j.contains("vertical") || !j.at("vertical").is_boolean())
                    return error("INVALID_ARGUMENT");
                p.horizontal = j.at("horizontal");
                p.vertical = j.at("vertical");
            } else if (kind == "canvasBounds") {
                p.kind = K::kCanvasBounds;
                unsigned index = 0;
                for (const auto* key : {"x", "y", "width", "height"}) {
                    if (j.contains(key)) {
                        if (!j.at(key).is_number()) return error("INVALID_ARGUMENT");
                        const float value = j.at(key).get<float>();
                        if (!std::isfinite(value) || (index >= 2 && value <= 0))
                            return error("INVALID_ARGUMENT");
                        p.worldRect[index] = value;
                    }
                    ++index;
                }
            } else if (kind == "pan") {
                p.kind = K::kPanBy;
                p.x = j.at("x");
                p.y = j.at("y");
            } else if (kind == "zoom") {
                p.kind = K::kZoomAt;
                p.x = j.at("x");
                p.y = j.at("y");
                p.hasAnchor = true;
                // Keep positive JSON scales representable until the viewport owner clamps the zoom.
                const double scale = j.at("scale").get<double>();
                p.scale = scale > 0 ? static_cast<float>(std::clamp(scale,
                    double(std::numeric_limits<float>::min()), double(std::numeric_limits<float>::max()))) : 0.0F;
            } else if (kind == "fit") {
                p.kind = K::kFit;
                p.fitTarget = static_cast<runtime::CanvasFitTarget>(
                    unsignedValue(j.value("target", J(0)), 2));
                if (j.contains("objectId"))
                    p.objectId = rawId(j.at("objectId"));
            } else if (kind == "size") {
                p.kind = K::kSelectedSize;
                p.width = j.at("width");
                p.height = j.at("height");
            } else if (kind == "transform") {
                p.kind = K::kSelectedTransform;
                p.transform = j.at("matrix").get<std::array<double, 6>>();
            } else if (kind == "delete")
                p.kind = K::kDeleteSelected;
            else if (kind == "lock") {
                p.kind = K::kSelectedLock;
                p.flag = j.at("value");
            } else if (kind == "visible") {
                p.kind = K::kSelectedVisible;
                p.flag = j.at("value");
            } else if (kind == "unlock")
                p.kind = K::kUnlockSelected;
            else if (kind == "order") {
                p.kind = K::kSelectedOrder;
                p.flag = j.at("front");
            } else if (kind == "appearance") {
                const bool selected = j.value("selected", true);
                p.kind = selected ? K::kSelectedAppearance : K::kFutureAppearance;
                const auto s = facade().readCanvasControlSnapshot(r.target);
                p.appearance = selected ? s.selectedAppearance : s.futureAppearance;
                if (j.contains("fill")) {
                    auto c = j.at("fill").get<std::array<float, 4>>();
                    p.appearance.fill = {c[0], c[1], c[2], c[3]};
                }
                if (j.contains("stroke")) {
                    auto c = j.at("stroke").get<std::array<float, 4>>();
                    p.appearance.stroke = {c[0], c[1], c[2], c[3]};
                }
                if (j.contains("fillEnabled"))
                    p.appearance.fillEnabled = j.at("fillEnabled");
                if (j.contains("strokeEnabled"))
                    p.appearance.strokeEnabled = j.at("strokeEnabled");
                if (j.contains("strokeWidth"))
                    p.appearance.strokeWidth = j.at("strokeWidth");
                if (j.contains("opacity"))
                    p.appearance.opacity = j.at("opacity");
            } else
                return error("UNSUPPORTED");
            if (adapter->annotationOverlay() &&
                (p.kind == K::kPanConstraint || p.kind == K::kCanvasBounds ||
                 p.kind == K::kPanBy || p.kind == K::kZoomAt || p.kind == K::kFit ||
                 (p.kind == K::kSelectTool && p.tool == runtime::CanvasToolKind::kPan)))
                return error("UNSUPPORTED");
            return receipt(r);
        }
        if (command == "section") {
            auto r = request();
            r.payload.kind = K::kSection;
            auto& p = r.payload.section;
            p.action = static_cast<runtime::SectionAction>(
                unsignedValue(j.at("action"), static_cast<unsigned>(runtime::SectionAction::kSetTitleEditor)));
            if (p.action == runtime::SectionAction::kSetTitleEditor) {
                const auto mode = j.at("mode").get<std::string>();
                if (mode == "inline") p.titleEditorMode = runtime::SectionTitleEditorMode::kInline;
                else if (mode == "panel") p.titleEditorMode = runtime::SectionTitleEditorMode::kPanel;
                else if (mode != "closed") return error("INVALID_VALUE");
            }
            if (j.contains("objectId"))
                p.objectId = rawId(j.at("objectId"));
            if (j.contains("objects"))
                for (const auto& id : j.at("objects"))
                    p.objects.push_back(rawId(id));
            if (j.contains("title"))
                p.content.title = j.at("title");
            if (j.contains("boundary")) {
                auto b = j.at("boundary").get<std::array<double, 4>>();
                p.content.boundary = {b[0], b[1], b[2], b[3]};
            }
            if (j.contains("parentId") && !j.at("parentId").is_null())
                p.parentId = rawId(j.at("parentId"));
            if (j.contains("generation"))
                p.expectedSemanticGeneration = decimal(j.at("generation"));
            if (j.contains("selectionRevision"))
                p.selectionRevision = decimal(j.at("selectionRevision"));
            return receipt(r);
        }
        if (command == "image") {
            runtime::ImageCommandReceipt result;
            const auto action = j.at("action").get<std::string>();
            auto& f = facade();
            if (action == "read") {
                const auto s = f.readSelectedImage();
                return {{"ok", true},
                        {"value",
                         {{"available", s.available},
                          {"editable", s.editable},
                          {"objectId", hexId(s.objectId)},
                          {"content", imageContent(s.content)}}}};
            }
            if (action == "readCrop") {
                const auto s = f.readImageCrop();
                return {{"ok", true},
                        {"value",
                         {{"active", s.active},
                          {"token", std::to_string(s.cropToken)},
                          {"objectId", hexId(s.objectId)},
                          {"scale", s.contentScale},
                          {"content", imageContent(s.content)}}}};
            }
            if (action == "import") {
                runtime::ImageImportRequest r;
                r.bytes = bytes;
                r.mimeType = j.at("mime");
                r.centerInViewport = true;
                result = f.importImage(r);
            } else if (action == "replace") {
                const auto s = f.readSelectedImage();
                if (j.contains("target")) {
                    const auto& target = j.at("target");
                    if (!target.is_object() || target.size() != 3 || !target.contains("objectId") ||
                        !target.contains("generation") || !target.contains("selectionRevision"))
                        throw std::invalid_argument("image replacement target");
                    const auto id = rawId(target.at("objectId"));
                    if (id.isZero()) throw std::invalid_argument("image replacement identity");
                    const auto generation = decimal(target.at("generation"));
                    const auto selectionRevision = decimal(target.at("selectionRevision"));
                    const auto selection = f.readSelectionSummary();
                    if (!s.available || id != s.objectId || generation != selection.semanticGeneration ||
                        selectionRevision != selection.selectionRevision) return error("STALE_SELECTION");
                }
                runtime::ImageReplaceRequest r;
                r.objectId = s.objectId;
                r.content = s.content;
                r.bytes = bytes;
                r.mimeType = j.at("mime");
                result = f.replaceImage(r);
            } else if (action == "resize") {
                result = f.resizeImage({rawId(j.at("objectId")),
                                        j.at("width"),
                                        j.at("height"),
                                        j.value("freeStretch", false)
                                            ? runtime::ImageResizePolicy::kFreeStretch
                                            : runtime::ImageResizePolicy::kPreserveAspect});
            } else if (action == "crop") {
                result = f.beginImageCrop({rawId(j.at("objectId"))});
            } else if (action == "done")
                result = f.commitImageCrop(decimal(j.at("token")));
            else if (action == "cancel")
                result = f.cancelImageCrop(decimal(j.at("token")));
            else if (action == "update") {
                runtime::ImageCropUpdateRequest r;
                r.cropToken = decimal(j.at("token"));
                auto b = j.at("sourceRect").get<std::array<double, 4>>();
                r.sourceRect = {b[0], b[1], b[2], b[3]};
                r.width = j.at("width");
                r.height = j.at("height");
                if (j.contains("scale"))
                    r.contentScale = j.at("scale");
                result = f.updateImageCrop(r);
            } else
                return error("UNSUPPORTED");
            if(result.state==runtime::ImageCommandState::kPending)return {{"ok",true},{"pendingToken",pendingTicket(result.pendingSerial)},{"objectId",hexId(result.objectId)}};
            return {{"ok", result.state == runtime::ImageCommandState::kApplied},
                    {"code", "IMAGE_REJECTED"},
                    {"reason", result.reason},
                    {"objectId", hexId(result.objectId)},
                    {"cropToken", std::to_string(result.cropToken)}};
        }
        if(command=="pendingReceipt"){
            const auto serial=decimal(j.at("serial"));
            const auto value=runtime::RuntimePlatformAccess::pendingLocalValue(*owner);
            if(decimal(j.at("runtimeInstance"))!=value.owner[0] || decimal(j.at("lifetimeGeneration"))!=value.owner[1])return error("STALE_PENDING_RECEIPT");
            if(j.contains("control")){const auto& key=j.at("control");const auto receipt=facade().canvasControlReceipt({decimal(key.at("clientId")),decimal(key.at("requestId"))});if(!receipt)return error("CONTROL_RECEIPT_EXPIRED");if(receipt->pendingSerial!=serial&&receipt->state==runtime::CanvasControlReceiptState::kQueued)return error("FOREIGN_CONTROL_RECEIPT");if(receipt->state==runtime::CanvasControlReceiptState::kQueued)return {{"ok",true},{"done",false}};return {{"ok",receipt->state==runtime::CanvasControlReceiptState::kApplied},{"done",true},{"code","CONTROL_FAILED"},{"state",receipt->state},{"revision",std::to_string(receipt->appliedRevision)}};}
            if(const auto terminal=runtime::RuntimePlatformAccess::cpuPendingTerminal(*owner,serial)){const bool applied=terminal->status=="Committed"||terminal->status=="NoOp";return {{"ok",applied},{"done",true},{"code",terminal->status},{"generation",std::to_string(terminal->generation)}};}
            for(const auto& intent:value.intents)if(intent.token[2]==serial)return {{"ok",true},{"done",false}};
            return error("PENDING_RECEIPT_EXPIRED");
        }
        if(command=="cpuPending"){
            if(!owner)return error("NOT_OPEN");
            const auto action=j.value("action",std::string{"facts"});
#if defined(__EMSCRIPTEN__)
            if (action == "eraseTurn") {
                const auto current = runtime::RuntimePlatformAccess::cpuPendingStatus(*owner);
                if (lost || !runnableErase(current) || current.head != decimal(j.at("serial")))
                    return {{"ok",true}};
                if (!runtime::RuntimePlatformAccess::servicePendingOwner(*owner))
                    return error("PENDING_OWNER_REJECTED");
                const auto next = runtime::RuntimePlatformAccess::cpuPendingStatus(*owner);
                return {{"ok",true},{"workerPoll",next.requestReady || next.suspended || next.failed != current.failed}};
            }
#endif
            if(action=="suspend"){runtime::RuntimePlatformAccess::suspendCpuPendingExecutor(*owner);return {{"ok",true}};}
            if(action=="unavailable"){runtime::RuntimePlatformAccess::failCpuPendingExecutor(*owner);return {{"ok",true}};}
            if(action=="bind")return {{"ok",runtime::RuntimePlatformAccess::bindCpuPendingExecutor(*owner,decimal(j.at("executor")))},{"code","CPU_PENDING_BIND_REJECTED"}};
            if(action=="take"){
                outputBytes=runtime::RuntimePlatformAccess::takeCpuPendingRequest(*owner);
                return {{"ok",true},{"bytes",outputBytes.size()}};
            }
            if(action=="complete"){
                if(!j.at("token").is_array()||j.at("token").size()!=8)return error("CPU_PENDING_TOKEN_INVALID");
                std::array<std::uint64_t,8> token{};for(unsigned i=0;i<8;++i)token[i]=decimal(j.at("token")[i]);
                std::uint32_t continuationUs=0;
#if defined(__EMSCRIPTEN__)
                if(j.contains("continuationUs")&&contacts.empty()&&adapter->activeContacts()==0)
                    continuationUs=static_cast<std::uint32_t>(unsignedValue(j.at("continuationUs"),2000));
#endif
                return {{"ok",runtime::RuntimePlatformAccess::queueCpuPendingCompletion(
                    *owner,token,bytes,j.value("success",false),continuationUs)},{"code","CPU_PENDING_STALE_COMPLETION"}};
            }
            if(action=="status"||action=="closePreflight"){
                const auto value=runtime::RuntimePlatformAccess::cpuPendingStatus(*owner);
                if(action=="closePreflight")return {{"ok",value.reserved==0&&!value.suspended&&contacts.empty()&&adapter->activeContacts()==0},{"code","BUSY"}};
                J token=J::array();for(auto word:value.token)token.push_back(std::to_string(word));
                return {{"ok",true},{"capability",value.capability},{"enabled",value.enabled},{"suspended",value.suspended},{"requestReady",value.requestReady},{"pending",value.pending},{"reserved",value.reserved},{"head",std::to_string(value.head)},{"failed",std::to_string(value.failed)},{"state",value.state},{"error",value.error},{"token",std::move(token)}};
            }
            const auto f=runtime::RuntimePlatformAccess::cpuPendingFacts(*owner);
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            if(action=="clock")return {{"ok",true},{"nowNs",std::to_string(canvas::foundation::internal::frame_timing::now())}};
#endif
            J terminals=J::array();for(const auto& t:f.terminals){
                AXIOM_WORKER_STATUS_ADD(jsonTerminalRows,1);
                J token=J::array();for(const auto w:t.token)token.push_back(std::to_string(w));
                terminals.push_back({{"serial",std::to_string(t.serial)},{"session",std::to_string(t.session)},{"jobs",std::to_string(t.jobs)},{"operationOrdinal",std::to_string(t.operationOrdinal)},{"token",token},{"status",t.status}});
            }
            J jobs=J::array();for(const auto& job:f.jobLedger){AXIOM_WORKER_STATUS_ADD(jsonJobRows,1);J token=J::array();for(const auto w:job.token)token.push_back(std::to_string(w));jobs.push_back({{"token",token},{"historical",job.historical},{"inputBytes",job.inputBytes},{"outputBytes",job.outputBytes},{"issuedNs",std::to_string(job.issuedNs)},{"returnedNs",std::to_string(job.returnedNs)},{"importNs",std::to_string(job.importNs)},{"status",job.status}});}
            return {{"ok",true},{"capability",f.capability},{"enabled",f.enabled},{"requestReady",f.requestReady},{"suspended",f.suspended},{"historyJob",f.historyJob},{"newQueryUnions",std::to_string(f.newQueryUnions)},{"historyUnions",std::to_string(f.historyUnions)},{"retainedPathBytes",std::to_string(f.retainedPathBytes)},{"finishedImports",std::to_string(f.finishedImports)},{"finishedHits",std::to_string(f.finishedHits)},
                {"token",J::array({std::to_string(f.token[0]),std::to_string(f.token[1]),std::to_string(f.token[2]),std::to_string(f.token[3]),std::to_string(f.token[4]),std::to_string(f.token[5]),std::to_string(f.token[6]),std::to_string(f.token[7])})},
                {"targetPrepareNs",std::to_string(f.targetPrepareNs)},{"sceneStampPrepareNs",std::to_string(f.sceneStampPrepareNs)},{"historyPrepareNs",std::to_string(f.historyPrepareNs)},{"publicationPrepareNs",std::to_string(f.publicationPrepareNs)},{"publishNs",std::to_string(f.publishNs)},{"maximumCommitStageNs",std::to_string(f.maximumCommitStageNs)},{"allUnionSteps",std::to_string(f.allUnionSteps)},{"preparedBeforeUp",std::to_string(f.preparedBeforeUp)},{"suffixAfterUp",std::to_string(f.suffixAfterUp)},{"checkpointBytes",std::to_string(f.checkpointBytes)},{"pending",f.pending},{"reserved",f.reserved},{"head",std::to_string(f.head)},{"job",std::to_string(f.job)},
                {"admitted",std::to_string(f.admitted)},{"committed",std::to_string(f.committed)},
                {"jobs",std::to_string(f.jobs)},{"geometryReuse",std::to_string(f.geometryReuse)},{"exactCalls",std::to_string(f.exactCalls)},
                {"pthreadExactCandidates",std::to_string(f.pthreadExactCandidates)},{"pthreadExactHits",std::to_string(f.pthreadExactHits)},
                {"prepareNs",std::to_string(f.prepareNs)},{"importNs",std::to_string(f.importNs)},{"exactNs",std::to_string(f.exactNs)},{"commitNs",std::to_string(f.commitNs)},{"workerWaitNs",std::to_string(f.workerWaitNs)},{"opportunities",std::to_string(f.opportunities)},{"maxOwnerNs",std::to_string(f.maxOwnerNs)},{"maxExactNs",std::to_string(f.maxExactNs)},
                {"noops",std::to_string(f.noops)},{"failed",std::to_string(f.failed)},{"error",f.error},{"state",f.state},{"terminals",terminals},{"jobLedger",jobs}};
        }
        if(command=="cpuWorkerGrant"){
            if(!owner)return error("NOT_OPEN");
            if(j.at("action")=="basis"){
                const auto basis=runtime::RuntimePlatformAccess::cpuWorkerBasis(*owner);
                return {{"ok",true},{"words",J::array({std::to_string(basis[0]),std::to_string(basis[1]),std::to_string(basis[2]),std::to_string(basis[3])})}};
            }
            const auto executor=decimal(j.at("executor"));
            if(j.at("action")=="reserve"){
                const auto grantBytes=j.at("bytes").get<std::size_t>();
                const auto token=runtime::RuntimePlatformAccess::reserveCpuWorkerGrant(*owner,executor,grantBytes);
                return {{"ok",token!=0},{"code","CPU_QUOTA_DENIED"},{"token",std::to_string(token)},{"bytes",runtime::RuntimePlatformAccess::cpuWorkerGrantBytes(*owner)}};
            }
            if(j.at("action")=="release"){
                const auto token=decimal(j.at("token"));
                return {{"ok",runtime::RuntimePlatformAccess::releaseCpuWorkerGrant(*owner,executor,token)},{"code","STALE_CPU_GRANT"},{"bytes",runtime::RuntimePlatformAccess::cpuWorkerGrantBytes(*owner)}};
            }
            if(j.at("action")=="observe")return {{"ok",true},{"bytes",runtime::RuntimePlatformAccess::cpuWorkerGrantBytes(*owner)}};
            return error("INVALID_CPU_GRANT_ACTION");
        }
        if (command == "snapshot") {
            runtime::DocumentSnapshotRequest r;
            r.expectedSemanticGeneration = decimal(j.at("generation"));
            r.documentRevision = decimal(j.at("documentRevision"));
            r.recoveryFrontier = byteArray(j.at("recoveryFrontier"));
            auto saved = owner->captureDocumentSnapshot(r);
            outputBytes = std::move(saved.bytes);
            J result = {{"ok", saved.status == runtime::DocumentSnapshotStatus::kCaptured},
                        {"code", "SNAPSHOT_REJECTED"},
                        {"status", saved.status},
                        {"generation", std::to_string(saved.semanticGeneration)}};
            if (saved.status == runtime::DocumentSnapshotStatus::kCaptured) {
                const auto fence=owner->canonicalCommitFence();
                if (!fence) return error("SNAPSHOT_FENCE_UNAVAILABLE");
                result["throughCommit"] = {{"runtimeEpoch", std::to_string(fence->runtime_epoch.value())},
                                           {"ordinal", std::to_string(fence->ordinal.value())}};
                auto decoded = semantic::SnapshotCodec::decode(outputBytes, semantic::SnapshotCapability::kCurrent);
                if (!decoded.ok())
                    return error("SNAPSHOT_DECODE_FAILED");
                result["checkpointDigest"] = decoded.snapshot->checkpoint_digest;
            }
            return result;
        }
        if (command == "remoteBatch" || command == "replayBatch") {
            initialBackgroundAllowed=false;
            const auto& packets = j.at("packets");
            if (!packets.is_array() || packets.size() > 256)
                return error("INVALID_BATCH");
            J results = J::array();
            for (const auto& p : packets) {
                try {
                    auto input = byteArray(p.at("bytes"));
                    const auto lane=command=="replayBatch"?"replay":"remote";
                    J request = {{"command", lane}, {"packetId", p.at("operationId")}};
                    results.push_back(dispatch(lane, request, std::move(input)));
                } catch (...) {
                    results.push_back(error("INVALID_PACKET"));
                }
            }
            return {{"ok", true}, {"value", results}};
        }
        if (command == "remote" || command == "replay") {
            initialBackgroundAllowed=false;
            if (dataPort.closing)
                return error("DOCUMENT_CLOSING");
            const auto op = semantic::SemanticCodec::decodeProtobufOperation(bytes);
            if (!op.ok())
                return error("INVALID_OPERATION");
            if (j.contains("packetId") && rawId(j.at("packetId")) != op.operation.id.value())
                return error("OPERATION_ID_MISMATCH");
            auto result = command=="replay" ? owner->applyReplayOperation(op.operation)
                                           : owner->applyRemoteOperation(op.operation);
            J reply = {{"ok",
                     result.disposition == semantic::ApplyDisposition::kApplied ||
                         result.disposition == semantic::ApplyDisposition::kAlreadyApplied},
                    {"code", "REMOTE_REJECTED"},
                    {"disposition", result.disposition},
                       {"operationId", hexId(op.operation.id.value())}};
            if (result.commit_record)
                reply["commit"] = {
                    {"runtimeEpoch",
                     std::to_string(result.commit_record->commit_stamp.runtime_epoch.value())},
                    {"ordinal",
                     std::to_string(result.commit_record->commit_stamp.ordinal.value())}};
            if (result.commit_record) reply["source"]=result.commit_record->source;
            return reply;
        }
        return error("UNSUPPORTED");
    }
};
Session::Session(std::unique_ptr<SessionPlatform> p, SessionCallbacks c)
    : impl_(std::make_unique<Impl>()) {
    impl_->adapter = std::move(p);
    impl_->callbacks = c;
}
Session::~Session() {
    if (activeText == &impl_->textInstance)
        activeText = nullptr;
}
void Session::activateTextAccess() noexcept {
    activeText = &impl_->textInstance;
}
void Session::clearCallbacks() noexcept {
    impl_->callbacks = {};
}
runtime::RuntimeComposition* Session::composition() noexcept {
    return impl_->owner.get();
}
SessionPlatform& Session::platform() noexcept {
    return *impl_->adapter;
}
std::span<const std::uint8_t> Session::bytes() const noexcept {
    return impl_->outputBytes;
}
std::string Session::call(std::string_view input, std::span<const std::uint8_t> data) {
    auto* previous = activeText;
    activeText = &impl_->textInstance;
    struct Restore {
        TextInstance* previous;
        ~Restore() {
            activeText = previous;
        }
    } restore{previous};
    try {
        if (std::this_thread::get_id() != impl_->thread)
            return Impl::error("WRONG_THREAD").dump();
        if (input.empty() || input.size() > 1048576 || data.size() > 134217728)
            throw std::invalid_argument("request length");
        auto j = Json::parse(input);
        validateTransportEnums(j);
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
        if (j.value("command", std::string{}) == "legacyImport" && data.size() > 134217728)
            return Impl::error("INVALID_INPUT_SIZE").dump();
#endif
        std::vector<std::uint8_t> bytes(data.begin(), data.end());
        impl_->outputBytes.clear();
        return impl_->dispatch(j.at("command"), j, std::move(bytes)).dump();
    } catch (const std::exception& e) {
        return Json{{"ok", false}, {"code", "INVALID_REQUEST"}, {"message", e.what()}}.dump();
    } catch (...) {
        return "{\"ok\":false,\"code\":\"INTERNAL_FAILURE\"}";
    }
}
std::string Session::importLegacyAction(std::string_view action, std::span<const std::uint8_t> data,
                                        std::string_view font, std::string_view temporaryRoot) {
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
    if (std::this_thread::get_id() != impl_->thread) return Impl::error("WRONG_THREAD").dump();
    if (impl_->nearHubApiAccess || action.empty() || action.size() > 32 || font.size() > 32 ||
        temporaryRoot.size() > 4096)
        return Impl::error("INVALID_ARGUMENT").dump();
    struct Access final {
        bool& value;
        explicit Access(bool& flag) : value(flag) { value = true; }
        ~Access() { value = false; }
    } access(impl_->nearHubApiAccess);
    Json request{{"command", "legacyImport"}, {"action", action}};
    if (!font.empty()) request["font"] = font;
    if (!temporaryRoot.empty()) request["temporaryRoot"] = temporaryRoot;
    auto result = call(request.dump(), data);
    impl_->textInstance.importBlocked = impl_->nearHubImport.has_value();
    return result;
#else
    (void)action; (void)data; (void)font; (void)temporaryRoot;
    return Impl::error("UNSUPPORTED").dump();
#endif
}
bool Session::importInProgress() const noexcept {
#if defined(AXIOM_ENABLE_NEARHUB_IMPORT)
    return impl_->nearHubImport.has_value();
#else
    return false;
#endif
}
} // namespace canvas::sdk

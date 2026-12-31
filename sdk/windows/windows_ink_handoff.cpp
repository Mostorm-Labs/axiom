#include "windows_ink_handoff.hpp"
#include "windows_ink_clock.hpp"

#include <canvas/runtime/internal/runtime_composition_core.hpp>
#include <canvas/runtime/internal/runtime_platform_access.hpp>
#include <canvas/runtime/runtime_composition.hpp>

#include <algorithm>
#include <cmath>

namespace canvas::sdk {
namespace {
runtime::CanvasControlSnapshot canvasControls(runtime::RuntimeComposition& owner) {
    const auto& facade = owner.controlFacade();
    const auto targets = facade.mountedCanvasTargets();
    return targets.size() == 1 ? facade.readCanvasControlSnapshot(targets.front())
                               : runtime::CanvasControlSnapshot{};
}

struct InkCommitState {
    std::uint64_t generation = 0;
    std::uint64_t pendingSerial = 0;
};

InkCommitState inkCommitState(runtime::RuntimeComposition& owner) {
    InkCommitState result{canvasControls(owner).semanticGeneration};
    if (runtime::RuntimePlatformAccess::cpuPendingStatus(owner).enabled) {
        const auto pending = runtime::RuntimePlatformAccess::pendingLocalValue(owner);
        if (!pending.intents.empty() && pending.intents.back().phase != "active")
            result.pendingSerial = pending.intents.back().token[2];
    }
    return result;
}

AnnotationInkSettings windowsInkSettings(runtime::RuntimeComposition& owner, const WindowsInkOptions& options) {
    AnnotationInkSettings settings;
    settings.showDelayMs = options.showDelayMs;
    settings.hideOnLift = options.hideOnLift;
    settings.hideDelayMs = options.hideDelayMs;
    const auto surface = owner.surfaceMetrics();
    if (!surface || !surface->available || surface->logicalWidth <= 0) return settings;
    // InkPresenter draws in HWND pixels above the independently sized Skia targets.
    settings.width = static_cast<std::uint32_t>(std::lround(surface->logicalWidth * surface->devicePixelRatio));
    settings.height = static_cast<std::uint32_t>(std::lround(surface->logicalHeight * surface->devicePixelRatio));
    const auto controls = canvasControls(owner);
    if (!controls.targetAvailable || !controls.writable || controls.tool != runtime::CanvasToolKind::kInk ||
        controls.creationMode || controls.creationActive || !controls.brushConfig) return settings;
    const auto& brush = *controls.brushConfig;
    const bool marker = brush.family == foundation::InkFamily::kMarker;
    if (!options.allows(controls.preset.profileId, brush.family) ||
        owner.controlFacade().readImageCrop().active ||
        owner.controlFacade().readTextEditor().phase != runtime::TextPhase::kClosed) return settings;
    const auto paint = inkPreviewPaint(brush, controls.cameraScale,
                                       runtime::RuntimePlatformAccess::readBoardColorMode(owner));
    settings.rectangularTip = marker;
    settings.opacity = static_cast<float>(options.opacity.value_or(paint.color[3]));
    settings.enabled = settings.opacity > 0;
    const auto width = paint.width * surface->devicePixelRatio;
    settings.tipWidth = static_cast<float>(std::clamp(width, 0.5, 1024.0));
    settings.tipHeight = marker ? (std::max)(0.5F, settings.tipWidth * static_cast<float>(brush.markerFlatness))
                                : settings.tipWidth;
    // A square marker tip stays axis-aligned to match straight canonical strokes.
    settings.angle = marker && brush.markerFlatness < 1 ? static_cast<float>(brush.markerAngle) : 0;
    const bool round = inkPreviewKind(controls.preset.profileId, brush.family) == InkPreviewKind::round;
    settings.systemRoundInk = round && options.systemRoundInk;
    const bool fixedRound = round && brush.thinning == 0;
    settings.pressure = !fixedRound && brush.pressureSource == foundation::InkPressureSource::kDevice;
    const auto channel = [](double value) { return static_cast<std::uint8_t>(std::lround(value * 255)); };
    // A host override is a display color. Only brush paint follows the board mode.
    const auto& color = paint.color;
    settings.r = options.rgb ? static_cast<std::uint8_t>(*options.rgb >> 16) : channel(color[0]);
    settings.g = options.rgb ? static_cast<std::uint8_t>(*options.rgb >> 8) : channel(color[1]);
    settings.b = options.rgb ? static_cast<std::uint8_t>(*options.rgb) : channel(color[2]);
    return settings;
}
} // namespace

AnnotationInkSettings WindowsInkHandoff::settings(runtime::RuntimeComposition& owner) const {
    return windowsInkSettings(owner, options_);
}

nlohmann::json WindowsInkHandoff::previewCommand(runtime::RuntimeComposition& owner,
        std::unique_ptr<AnnotationInkPresenter>& presenter, const nlohmann::json& request) {
    const auto invalid = [] { return nlohmann::json{{"ok", false}, {"code", "INVALID_ARGUMENT"}}; };
    const auto action = request.find("action");
    if (action == request.end()) return invalid();
    if (*action == "configure") {
        if (request.size() != 3 || !request.contains("settings")) return invalid();
        const auto next = options_.patched(request.at("settings"));
        if (!next) return invalid();
        if (*next != options_) {
            if (!pending_.empty() || !live_.empty()) return {{"ok", false}, {"code", "BUSY"}};
            if (presenter) {
                const auto desired = windowsInkSettings(owner, *next);
                // Check for newly arrived contacts and pending drying on the independent Ink thread.
                if (!presenter->pauseIfIdle(true)) return {{"ok", false}, {"code", "BUSY"}};
                if (!presenter->configure(desired)) {
                    presenter.reset();
                    return {{"ok", false}, {"code", "SURFACE_REJECTED"}};
                }
            }
            options_ = *next;
        }
        // Allow a deliberate re-enable after automatic attempts ran out.
        if (!presenter && options_.enabled && request.at("settings").contains("enabled")) retry_.reset();
    } else if (*action != "read" || request.size() != 2) {
        return invalid();
    }
    return {{"ok", true}, {"value", availability_.snapshot(options_, presenter && !presenter->surfaceFailed())}};
}

input::PlatformPointerSample WindowsInkHandoff::sample(const AnnotationInkPoint& point, std::uint64_t pointer,
        input::PointerPhase phase, float logicalPerPixel, WindowsInkContactKind kind) noexcept {
    const auto nowUs = GetTickCount64() * 1000;
    const auto time = point.timestampUs ? (std::min)(point.timestampUs, nowUs) : nowUs;
    timestamp_ = (std::max)(timestamp_ + 1, time * 1000);
    input::PlatformPointerSample result;
    result.source = source_;
    result.pointer = pointer;
    result.sequence = ++sequence_;
    result.timestampNs = timestamp_;
    result.x = point.x * logicalPerPixel;
    result.y = point.y * logicalPerPixel;
    result.pressure = point.pressure;
    result.tiltX = point.tiltX;
    result.tiltY = point.tiltY;
    if (kind == WindowsInkContactKind::kPen) {
        result.capabilities.tool = input::PointerTool::kPen;
        result.capabilities.pressure = true;
    } else if (kind == WindowsInkContactKind::kTouch) {
        result.capabilities.tool = input::PointerTool::kFinger;
        if (point.touchGeometryAvailable) {
            result.capabilities.contactGeometry = true;
            // PointerPointProperties::ContactRect is already expressed in
            // device-independent pixels; do not divide it by DPI a second time.
            result.contact = {point.touchWidth, point.touchHeight, point.touchOrientation, true};
        }
    }
    result.phase = phase;
    return result;
}

std::optional<WindowsInkHandoff::Stroke> WindowsInkHandoff::submit(runtime::RuntimeComposition& owner,
                                                                  const AnnotationInkStroke& stroke) {
    const auto metrics = owner.surfaceMetrics();
    if (!metrics || !metrics->available || metrics->devicePixelRatio <= 0 || stroke.points.empty())
        return std::nullopt;

    const auto logicalPerPixel = 1.0F / metrics->devicePixelRatio;
    const auto pointer = static_cast<std::uint64_t>(stroke.id) + 1;
    const auto kind = stroke.pen ? WindowsInkContactKind::kPen : WindowsInkContactKind::kMouse;

    const auto before = inkCommitState(owner);
    input::PlatformPointerBatch batch;
    batch.samples.reserve((std::max)(stroke.points.size(), std::size_t{2}));
    batch.samples.push_back(sample(stroke.points.front(), pointer, input::PointerPhase::kDown, logicalPerPixel, kind));
    for (std::size_t i = 1; i + 1 < stroke.points.size(); ++i)
        batch.samples.push_back(sample(stroke.points[i], pointer, input::PointerPhase::kMove, logicalPerPixel, kind));
    batch.samples.push_back(sample(stroke.points.back(), pointer, input::PointerPhase::kUp, logicalPerPixel, kind));
    const bool accepted = runtime::RuntimePlatformAccess::submitCompletedInk(owner, batch);
    const auto after = inkCommitState(owner);
    if (after.generation > before.generation) return Stroke{stroke.id, after.generation};
    if (accepted && after.pendingSerial > before.pendingSerial)
        return Stroke{stroke.id, 0, after.pendingSerial};
    return std::nullopt;
}

bool WindowsInkHandoff::collect(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    bool ok = true;
    for (const auto& stroke : presenter.takeCompleted()) {
        if (const auto handoff = submit(owner, stroke)) {
            if (!options_.hideOnLift || handoff->pendingSerial) pending_.push_back(*handoff);
        } else {
            presenter.retire({stroke.id});
            ok = false;
        }
    }
    return ok;
}

bool WindowsInkHandoff::collectLive(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    auto [updates, drying] = presenter.takeLive();
    boardDrying_ = drying;
    if (updates.empty()) return true;
    const auto metrics = owner.surfaceMetrics();
    if (!metrics || !metrics->available || metrics->devicePixelRatio <= 0) {
        cancelLive(owner);
        return false;
    }
    const auto logicalPerPixel = 1.0F / metrics->devicePixelRatio;
    bool ok = true;
    const auto& core = runtime::RuntimePlatformAccess::core(owner);
    for (const auto& update : updates) {
        const auto admitTouch = [&](const input::PointerKey& key) {
            if (update.touchGeneration && core.platformPointerIsInk(key))
                presenter.allowTouchPreview(update.pointer, update.touchGeneration);
        };
        const auto pointer = static_cast<std::uint64_t>(update.pointer) + 1;
        input::PlatformPointerBatch batch;
        if (update.phase == WindowsInkPhase::kDown) {
            batch.samples.push_back(sample(update.points.back(), pointer, input::PointerPhase::kDown,
                                           logicalPerPixel, update.kind));
            // Only a contact routed through a working platform presenter may omit
            // the duplicate preview. Fallback WM_POINTER input keeps the normal path.
            bool platformPresented = false;
            if (!options_.roundSkiaPreview && presenter.enabled() && !presenter.surfaceFailed()) {
                const auto controls = canvasControls(owner);
                platformPresented = controls.brushConfig &&
                    options_.ownsRoundPreview(controls.preset.profileId, controls.brushConfig->family);
            }
            if (const auto key = runtime::RuntimePlatformAccess::beginContact(owner, batch, platformPresented)) {
                live_.emplace(update.pointer, Contact{*key, update.points.back().timestampUs, platformPresented});
                admitTouch(*key);
            } else {
                ok = false;
            }
            continue;
        }
        const auto contact = live_.find(update.pointer);
        if (contact == live_.end()) continue;
        auto& [key, latestUs, platformPresented] = contact->second;
        if (update.phase == WindowsInkPhase::kCancel) {
            const auto terminal = sample(update.points.back(), pointer, input::PointerPhase::kCancel, logicalPerPixel, update.kind);
            (void)owner.cancelContact(key, terminal.sequence, terminal.timestampNs);
            live_.erase(contact);
            continue;
        }
        batch.samples.reserve(update.points.size());
        const bool up = update.phase == WindowsInkPhase::kUp;
        for (const auto& point : update.points) {
            const bool terminal = up && &point == &update.points.back();
            if (!terminal && point.timestampUs && point.timestampUs <= latestUs) continue;
            batch.samples.push_back(sample(point, pointer,
                    terminal ? input::PointerPhase::kUp : input::PointerPhase::kMove, logicalPerPixel, update.kind));
            latestUs = (std::max)(latestUs, point.timestampUs);
        }
        if (batch.samples.empty()) continue;
        const auto before = up ? inkCommitState(owner) : InkCommitState{};
        const bool accepted = runtime::RuntimePlatformAccess::submitContact(owner, key, batch, platformPresented);
        if (up) {
            const auto after = inkCommitState(owner);
            if (accepted && after.pendingSerial > before.pendingSerial)
                pending_.push_back({0, 0, after.pendingSerial, update.release});
            else if (after.generation > before.generation)
                pending_.push_back({0, after.generation, 0, update.release});
        }
        if (!accepted) {
            const auto& last = batch.samples.back();
            (void)owner.cancelContact(key, last.sequence, last.timestampNs);
            live_.erase(contact);
            ok = false;
        } else if (up) {
            live_.erase(contact);
        } else {
            admitTouch(key);
        }
    }
    return ok;
}

void WindowsInkHandoff::cancelLive(runtime::RuntimeComposition& owner) noexcept {
    for (const auto& [pointer, contact] : live_) {
        timestamp_ = (std::max)(timestamp_ + 1, GetTickCount64() * 1000000);
        (void)owner.cancelContact(contact.key, ++sequence_, timestamp_);
    }
    live_.clear();
}

void WindowsInkHandoff::skipReleaseHold() noexcept {
    for (auto& stroke : pending_) stroke.retireAfterMs = 0;
}

bool WindowsInkHandoff::retirePresented(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    bool ok = true;
    needsHandoffFrame_ = false;
    if (!pending_.empty()) {
        const auto submittedGeneration = canvasControls(owner).presentedSemanticGeneration;
        const bool waitForDisplay = !options_.hideOnLift;
        std::uint64_t waitingGeneration = 0;
        for (auto& stroke : pending_) {
            if (stroke.pendingSerial) {
                const auto terminal = runtime::RuntimePlatformAccess::cpuPendingTerminal(owner, stroke.pendingSerial);
                if (!terminal) continue;
                stroke.pendingSerial = 0;
                stroke.generation = terminal->generation;
                if (terminal->status != "Committed") {
                    if (terminal->status != "NoOp") ok = false;
                    stroke.generation = 0;
                }
            }
            // Navigation feedback after a pinch can defer canonical work as
            // long as another finger is writing. Ask for an exact frame only
            // if normal service missed a committed, still-covered release.
            if (waitForDisplay && stroke.release && stroke.generation > submittedGeneration && !live_.empty())
                needsHandoffFrame_ = true;
            if (waitForDisplay && stroke.generation <= submittedGeneration)
                waitingGeneration = (std::max)(waitingGeneration, stroke.generation);
        }
        const auto displayedGeneration = presenter.displayedThrough(waitingGeneration);
        const auto now = GetTickCount64();
        std::vector<std::uint32_t> retired;
        auto keep = pending_.begin();
        for (auto& stroke : pending_) {
            if (stroke.pendingSerial || (waitForDisplay && (stroke.generation > submittedGeneration ||
                !inkPresentationComplete(stroke.generation, displayedGeneration, now, options_.hideDelayMs,
                                         stroke.retireAfterMs)))) {
                *keep++ = stroke;
            } else if (waitForDisplay && !stroke.release) {
                retired.push_back(stroke.id);
            }
        }
        pending_.erase(keep, pending_.end());
        presenter.retire(std::move(retired));
    }
    if (boardDrying_.id && std::ranges::none_of(pending_, [&](const Stroke& stroke) {
            return stroke.release && stroke.release <= boardDrying_.throughRelease;
        })) {
        ok = presenter.finishBoardDry(boardDrying_.id) && ok;
    }
    return ok;
}

} // namespace canvas::sdk

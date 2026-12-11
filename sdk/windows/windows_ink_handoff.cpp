#include "windows_ink_handoff.hpp"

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
} // namespace

AnnotationInkSettings windowsInkSettings(runtime::RuntimeComposition& owner, WindowsInkBrushes brushes) {
    AnnotationInkSettings settings;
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
    // The Demo's textured pencil and fountain pen also use the round family.
    const auto& profile = controls.preset.profileId;
    const bool round = brush.family == foundation::InkFamily::kRound &&
        (brushes == WindowsInkBrushes::kRoundAndMarker || profile == "round-regular" || profile == "round-handdrawn" ||
         (brushes == WindowsInkBrushes::kBoardPens && profile == "fountain-pen-v1"));
    if (!round &&
        !(marker && brushes == WindowsInkBrushes::kRoundAndMarker)) return settings;
    if (brushes == WindowsInkBrushes::kBoardPens &&
        (owner.controlFacade().readImageCrop().active ||
         owner.controlFacade().readTextEditor().phase != runtime::TextPhase::kClosed)) return settings;
    settings.rectangularTip = marker;
    settings.opacity = static_cast<float>(brush.color[3] * brush.opacity);
    settings.enabled = settings.opacity > 0;
    const auto width = brush.size * controls.cameraScale * surface->devicePixelRatio;
    settings.tipWidth = static_cast<float>(std::clamp(width, 0.5, 1024.0));
    settings.tipHeight = marker ? (std::max)(0.5F, settings.tipWidth * static_cast<float>(brush.markerFlatness))
                                : settings.tipWidth;
    // A square marker tip stays axis-aligned to match straight canonical strokes.
    settings.angle = marker && brush.markerFlatness < 1 ? static_cast<float>(brush.markerAngle) : 0;
    settings.pressure = brush.pressureSource == foundation::InkPressureSource::kDevice;
    const auto channel = [](double value) { return static_cast<std::uint8_t>(std::lround(value * 255)); };
    settings.r = channel(brush.color[0]);
    settings.g = channel(brush.color[1]);
    settings.b = channel(brush.color[2]);
    return settings;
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
        if (point.touchWidth > 0 && point.touchHeight > 0) {
            result.capabilities.contactGeometry = true;
            result.contact = {point.touchWidth * logicalPerPixel, point.touchHeight * logicalPerPixel,
                              point.touchOrientation, true};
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

    const auto before = canvasControls(owner).semanticGeneration;
    const bool pendingEnabled = runtime::RuntimePlatformAccess::cpuPendingStatus(owner).enabled;
    const auto latestSerial = [&]() -> std::uint64_t {
        const auto pending = runtime::RuntimePlatformAccess::pendingLocalValue(owner);
        if (pending.intents.empty() || pending.intents.back().phase == "active") return 0;
        return pending.intents.back().token[2];
    };
    const auto beforeSerial = pendingEnabled ? latestSerial() : 0;
    input::PlatformPointerBatch batch;
    batch.samples.reserve((std::max)(stroke.points.size(), std::size_t{2}));
    batch.samples.push_back(sample(stroke.points.front(), pointer, input::PointerPhase::kDown, logicalPerPixel, kind));
    for (std::size_t i = 1; i + 1 < stroke.points.size(); ++i)
        batch.samples.push_back(sample(stroke.points[i], pointer, input::PointerPhase::kMove, logicalPerPixel, kind));
    batch.samples.push_back(sample(stroke.points.back(), pointer, input::PointerPhase::kUp, logicalPerPixel, kind));
    const bool accepted = runtime::RuntimePlatformAccess::submitCompletedInk(owner, batch);
    const auto generation = canvasControls(owner).semanticGeneration;
    if (generation > before) return Stroke{stroke.id, generation};
    if (accepted && pendingEnabled) {
        if (const auto serial = latestSerial(); serial > beforeSerial)
            return Stroke{stroke.id, 0, serial};
    }
    return std::nullopt;
}

bool WindowsInkHandoff::collect(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    bool ok = true;
    for (const auto& stroke : presenter.takeCompleted()) {
        if (const auto handoff = submit(owner, stroke)) {
            if (presenter.retainsUntilPresented() || handoff->pendingSerial) pending_.push_back(*handoff);
        } else {
            presenter.retire({stroke.id});
            ok = false;
        }
    }
    return ok;
}

bool WindowsInkHandoff::collectLive(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    auto updates = presenter.takeLive();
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
            if (const auto key = owner.beginContact(batch)) {
                live_.emplace(update.pointer, Contact{*key, update.points.back().timestampUs});
                admitTouch(*key);
            } else {
                ok = false;
            }
            continue;
        }
        const auto contact = live_.find(update.pointer);
        if (contact == live_.end()) continue;
        auto& [key, latestUs] = contact->second;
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
        if (!owner.submitContact(key, batch)) {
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

bool WindowsInkHandoff::retirePresented(runtime::RuntimeComposition& owner, AnnotationInkPresenter& presenter) {
    if (pending_.empty()) return true;
    const auto visibleGeneration = canvasControls(owner).presentedSemanticGeneration;
    bool ok = true;
    for (auto& stroke : pending_) {
        if (!stroke.pendingSerial) continue;
        const auto terminal = runtime::RuntimePlatformAccess::cpuPendingTerminal(owner, stroke.pendingSerial);
        if (!terminal) continue;
        stroke.pendingSerial = 0;
        stroke.generation = terminal->generation;
        if (terminal->status != "Committed") {
            if (terminal->status != "NoOp") ok = false;
            stroke.generation = 0;
        }
    }
    std::vector<std::uint32_t> retired;
    std::erase_if(pending_, [&](const Stroke& stroke) {
        if (stroke.pendingSerial || stroke.generation > visibleGeneration) return false;
        retired.push_back(stroke.id);
        return true;
    });
    presenter.retire(std::move(retired));
    return ok;
}

} // namespace canvas::sdk

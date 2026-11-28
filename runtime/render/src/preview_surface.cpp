#include "canvas/render/preview_surface.hpp"

#include "canvas/render/skia_renderer.hpp"

#include <cmath>
#include <algorithm>
#define AXIOM_PREVIEW_DIAG(...) static_cast<void>(0)

namespace canvas::render {

PreviewSurfaceController::PreviewSurfaceController(
    SkiaRenderer& renderer, SkiaSurfaceProvider& provider) noexcept
    : renderer_(renderer), provider_(provider) {
    state_.generation = provider_.generation();
}

bool PreviewSurfaceController::begin(std::uint64_t documentEpoch,
                                      std::uint64_t session,
                                      std::uint64_t sessionGeneration,
                                      std::uint64_t surfaceGeneration) noexcept {
    if (documentEpoch == 0U || session == 0U || sessionGeneration == 0U ||
        surfaceGeneration == 0U || provider_.generation() != surfaceGeneration) {
        return false;
    }
    if (!active_) {
        const auto sx = geometry_.logicalToPhysicalX;
        const auto sy = geometry_.logicalToPhysicalY;
        geometry_ = {};
        geometry_.logicalToPhysicalX = sx;
        geometry_.logicalToPhysicalY = sy;
        geometry_.documentEpoch = documentEpoch;
        geometry_.session = session;
        geometry_.sessionGeneration = sessionGeneration;
        geometry_.surfaceGeneration = SurfaceGeneration{surfaceGeneration};
    } else if (geometry_.documentEpoch != documentEpoch ||
               geometry_.surfaceGeneration.value() != surfaceGeneration) {
        return false;
    }
    geometry_.contours.erase(
        std::remove_if(geometry_.contours.begin(), geometry_.contours.end(),
                       [session](const auto& contour) {
                           return contour.session == session;
                       }),
        geometry_.contours.end());
    renderer_.invalidateCompactSession(session);
    PreviewGeometry::Contour initial;initial.session=session;
    geometry_.contours.push_back(std::move(initial));
    defaultSession_ = session;
    state_.generation = surfaceGeneration;
    state_.dirty = true;
    active_ = true;
    AXIOM_PREVIEW_DIAG("begin epoch=%llu session=%llu gen=%llu provider=%llu active=%d", static_cast<unsigned long long>(documentEpoch), static_cast<unsigned long long>(session), static_cast<unsigned long long>(surfaceGeneration), static_cast<unsigned long long>(provider_.generation()), active_ ? 1 : 0);
    return true;
}

bool PreviewSurfaceController::update(const ink::BrushPreviewDelta& delta,
                                      float scale, float translationX,
                                      float translationY) noexcept {
    return updateForSession(defaultSession_, delta, scale, translationX,
                            translationY);
}

bool PreviewSurfaceController::updateForSession(
    std::uint64_t session, const ink::BrushPreviewDelta& delta, float scale,
    float translationX, float translationY) noexcept {
    if (!active_ || session == 0U || delta.revision == 0U ||
        !std::isfinite(scale) ||
        scale <= 0.0F || !std::isfinite(translationX) ||
        !std::isfinite(translationY)) {
        AXIOM_PREVIEW_DIAG("update reject active=%d delta=%llu geom=%llu scale=%f", active_ ? 1 : 0, static_cast<unsigned long long>(delta.revision), static_cast<unsigned long long>(geometry_.revision), scale); return false;
    }
    const bool viewportChanged = geometry_.viewport.scale != scale ||
        geometry_.viewport.translationX != translationX ||
        geometry_.viewport.translationY != translationY;
    // A duplicate revision is a no-op unless the viewport itself changed.
    // This is the runtime-side dirty gate: repeated RAF/tick delivery cannot
    // create another preview submission for the same content revision.
    auto contour = std::find_if(geometry_.contours.begin(), geometry_.contours.end(),
                                [session](const auto& value) {
                                    return value.session == session;
                                });
    if (contour == geometry_.contours.end()) return false;
    if(delta.revision<contour->revision)return false;
    if (delta.revision == contour->revision && !viewportChanged) return true;
    contour->revision = delta.revision;
    contour->hasPaint = delta.hasPaint;
    contour->red = delta.red;
    contour->green = delta.green;
    contour->blue = delta.blue;
    contour->alpha = delta.alpha;
    contour->opacity = delta.opacity;
    contour->outline = delta.outline;
    contour->dabs = delta.dabs;
    contour->roundStroke = delta.roundStroke;
    contour->fadingTrail = delta.fadingTrail;
    contour->compactSeed=delta.compactSeed;contour->compactConfig=delta.compactConfig;contour->compactChunks=delta.compactChunks;
    geometry_.revision = std::max(geometry_.revision, delta.revision);
    if (session == defaultSession_) {
        geometry_.outline = delta.outline;
        geometry_.dabs = delta.dabs;
    }
    geometry_.viewport = {scale, translationX, translationY};
    state_.contentRevision = delta.revision;
    state_.dirty = true;
    return true;
}

bool PreviewSurfaceController::updateViewport(float scale,
                                              float translationX,
                                              float translationY) noexcept {
    if (!active_ || !std::isfinite(scale) || scale <= 0.0F ||
        !std::isfinite(translationX) || !std::isfinite(translationY)) {
        return false;
    }
    if (geometry_.viewport.scale == scale &&
        geometry_.viewport.translationX == translationX &&
        geometry_.viewport.translationY == translationY) {
        return true;
    }
    geometry_.viewport = {scale, translationX, translationY};
    state_.dirty = true;
    return true;
}

bool PreviewSurfaceController::cancel() noexcept {
    return cancelSession(defaultSession_);
}

bool PreviewSurfaceController::cancelSession(std::uint64_t session) noexcept {
    if (!active_ || session == 0U) return false;
    const auto it = std::find_if(geometry_.contours.begin(), geometry_.contours.end(),
                                 [session](const auto& value) {
                                     return value.session == session;
                                 });
    if (it == geometry_.contours.end()) return false;
    renderer_.invalidateCompactSession(session);
    it->outline.clear();
    it->dabs.clear();
    it->roundStroke.reset();
    it->fadingTrail.reset();
    it->compactChunks.reset();it->compactConfig.reset();
    ++it->revision;
    if (session == defaultSession_) { geometry_.outline.clear(); geometry_.dabs.clear(); }
    ++geometry_.revision;
    state_.contentRevision = geometry_.revision;
    state_.dirty = true;
    return true;
}

bool PreviewSurfaceController::retireSession(
    std::uint64_t session, std::uint64_t surfaceGeneration) noexcept {
    if (!active_ || session == 0U ||
        surfaceGeneration != geometry_.surfaceGeneration.value() ||
        provider_.generation() != surfaceGeneration) return false;
    const auto before = geometry_.contours.size();
    geometry_.contours.erase(
        std::remove_if(geometry_.contours.begin(), geometry_.contours.end(),
                       [session](const auto& contour) {
                           return contour.session == session;
                       }),
        geometry_.contours.end());
    if (geometry_.contours.size() == before) return false;
    renderer_.invalidateCompactSession(session);
    ++geometry_.revision;
    state_.contentRevision = geometry_.revision;

    // The final session is retired at the canonical handoff boundary. Hide
    // the transient overlay immediately and skip an empty preview submission.
    // A platform provider may synchronize an empty present with composition or
    // vsync, which makes the preview appear to linger after pen-up.
    if (geometry_.contours.empty()) {
        renderer_.clearCompactCache();
        provider_.setOverlayVisible(false);
        if (!presentationDeferred_) (void)renderer_.releaseRetiredCompactResources(provider_);
        active_ = false;
        state_.dirty = false;
        state_.submittedRevision = state_.contentRevision;
        state_.presentCount = provider_.presentCount();
        return true;
    }

    state_.dirty = true;
    if (presentationDeferred_) return true;
    if (!renderIfDirty(presentationStyle_)) return false;
    return true;
}

bool PreviewSurfaceController::rebind(std::uint64_t surfaceGeneration) noexcept {
    if (!active_ || surfaceGeneration == 0U ||
        provider_.generation() != surfaceGeneration) return false;
    geometry_.surfaceGeneration = SurfaceGeneration{surfaceGeneration};
    state_.generation = surfaceGeneration;
    state_.platformQualifiedRevision = 0U;
    state_.dirty = true;
    return true;
}

void PreviewSurfaceController::setSurfaceMetrics(const SurfaceMetrics& metrics) noexcept {
    const auto sx = metrics.physicalWidth / metrics.logicalWidth;
    const auto sy = metrics.physicalHeight / metrics.logicalHeight;
    if (geometry_.logicalToPhysicalX == sx && geometry_.logicalToPhysicalY == sy) return;
    geometry_.logicalToPhysicalX = sx;
    geometry_.logicalToPhysicalY = sy;
    if (active_) state_.dirty = true;
}

void PreviewSurfaceController::retainGeometry(const PreviewGeometry& geometry) noexcept {
    geometry_ = geometry;
    geometry_.surfaceGeneration = SurfaceGeneration{provider_.generation()};
    defaultSession_ = geometry_.session;
    active_ = !geometry_.contours.empty();
    state_.generation = provider_.generation();
    state_.contentRevision = geometry_.revision;
    state_.platformQualifiedRevision = 0U;
    state_.dirty = active_;
}

bool PreviewSurfaceController::renderIfDirty(const PreviewStyleOverride& style) noexcept {
    AXIOM_PREVIEW_DIAG("render active=%d dirty=%d rev=%llu contours=%zu provider=%llu geomgen=%llu", active_ ? 1 : 0, state_.dirty ? 1 : 0, static_cast<unsigned long long>(geometry_.revision), geometry_.contours.size(), static_cast<unsigned long long>(provider_.generation()), static_cast<unsigned long long>(geometry_.surfaceGeneration.value()));
    if (!active_ || !state_.dirty) return true;
    if (provider_.generation() != geometry_.surfaceGeneration.value()) return false;
    bool hasGeometry = false;
    for (const auto& contour : geometry_.contours)
        hasGeometry |= !contour.outline.empty() || !contour.dabs.empty() || bool(contour.compactChunks) ||
            (contour.roundStroke && !contour.roundStroke->points.empty()) ||
            (contour.fadingTrail && !contour.fadingTrail->points.empty());
    const auto result = !hasGeometry
        ? renderer_.clearPreview(provider_, geometry_.surfaceGeneration)
        : renderer_.renderPreview(provider_, geometry_, style);
    if (result.code != BackendSubmissionCode::kAccepted) return false;
    provider_.setOverlayVisible(hasGeometry);
    ++state_.submissionCount;
    state_.presentCount = provider_.presentCount();
    state_.submittedRevision = state_.contentRevision;
    state_.platformQualifiedRevision = 0;
    state_.dirty = false;
    return true;
}

bool PreviewSurfaceController::markPresented(std::uint64_t contentRevision,
                                             std::uint64_t surfaceGeneration,
                                             std::uint64_t presentCount) noexcept {
    if (!active_ || surfaceGeneration != geometry_.surfaceGeneration.value() ||
        contentRevision != state_.contentRevision) {
        return false;
    }
    state_.submittedRevision = contentRevision;
    state_.platformQualifiedRevision = contentRevision;
    state_.generation = surfaceGeneration;
    state_.presentCount = presentCount;
    state_.submissionCount += 1U;
    state_.dirty = false;
    return true;
}

bool PreviewSurfaceController::clearAfterCanonicalVisible(
    std::uint64_t surfaceGeneration) noexcept {
    if (!active_ || surfaceGeneration != geometry_.surfaceGeneration.value() ||
        provider_.generation() != surfaceGeneration) return false;
    geometry_.contours.clear();
    geometry_.outline.clear();
    geometry_.dabs.clear();
    ++geometry_.revision;
    state_.contentRevision = geometry_.revision;
    // CanonicalVisible is the handoff boundary. Hide the transient surface
    // before doing any further provider work so a platform present path with
    // vsync or composition latency cannot leave the old preview on screen.
    renderer_.clearCompactCache();
    provider_.setOverlayVisible(false);
    if (!presentationDeferred_) (void)renderer_.releaseRetiredCompactResources(provider_);
    active_ = false;
    state_.dirty = false;
    state_.submittedRevision = state_.contentRevision;
    state_.platformQualifiedRevision = 0;
    return true;
}

bool PreviewSurfaceController::clearAfterCanonicalVisible(
    std::uint64_t documentEpoch, std::uint64_t session,
    std::uint64_t sessionGeneration, std::uint64_t surfaceGeneration) noexcept {
    if (!active_ || geometry_.documentEpoch != documentEpoch ||
        geometry_.session != session ||
        geometry_.sessionGeneration != sessionGeneration) return false;
    return clearAfterCanonicalVisible(surfaceGeneration);
}

} // namespace canvas::render

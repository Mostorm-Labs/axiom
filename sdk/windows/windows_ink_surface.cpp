#include "windows_ink_surface.hpp"

#include <d3d11.h>
#include <winrt/base.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace canvas::sdk {
using Microsoft::WRL::ComPtr;

WindowsInkSurface::WindowsInkSurface(IDCompositionDesktopDevice* device, IDCompositionVisual2* root)
    : device_(device) {
    ComPtr<ID3D11Device> gpu;
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &gpu, nullptr, nullptr));
    ComPtr<IDXGIDevice> dxgi;
    winrt::check_hresult(gpu.As(&dxgi));
    ComPtr<ID2D1Device> d2d;
    winrt::check_hresult(D2D1CreateDevice(dxgi.Get(), nullptr, &d2d));
    winrt::check_hresult(device_->CreateSurfaceFactory(d2d.Get(), &factory_));
    winrt::check_hresult(device_->CreateVisual(&visual_));
    winrt::check_hresult(root->AddVisual(visual_.Get(), TRUE, nullptr));
}

WindowsInkSurface::~WindowsInkSurface() {
    (void)visual_->SetContent(nullptr);
}

void WindowsInkSurface::resize(const AnnotationInkSettings& settings) {
    if (!settings.width || !settings.height) return;
    std::lock_guard lock(mutex_);
    const RECT next{0, 0, static_cast<LONG>(settings.width), static_cast<LONG>(settings.height)};
    if (EqualRect(&next, &viewport_)) return;
    viewport_ = next;
    winrt::check_hresult(factory_->CreateSurface(settings.width, settings.height,
        DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &surface_));
    drawRegion(viewport_, true);
    winrt::check_hresult(visual_->SetContent(surface_.Get()));
}

void WindowsInkSurface::include(RECT& bounds, const Point& point) {
    const auto p = point.position;
    const auto r = point.radius + 2; // Include the antialiased fringe.
    const RECT box{static_cast<LONG>(std::floor(p.x - r)), static_cast<LONG>(std::floor(p.y - r)),
                   static_cast<LONG>(std::ceil(p.x + r)), static_cast<LONG>(std::ceil(p.y + r))};
    UnionRect(&bounds, &bounds, &box);
}

const WindowsInkSurface::Point& WindowsInkSurface::Stroke::last() const {
    return chunks.back().points[chunks.back().count - 1];
}

bool WindowsInkSurface::Stroke::append(Point point) {
    if (chunks.empty()) {
        chunks.emplace_back();
    } else {
        const auto previous = last();
        if (point.position.x == previous.position.x && point.position.y == previous.position.y &&
            point.radius == previous.radius) return false;
        if (chunks.back().count == chunks.back().points.size()) {
            // Until the gesture is classified, keep a bounded prefix only.
            if (!visible) {
                chunks.back().points.back() = point;
                include(chunks.back().bounds, point);
                include(bounds, point);
                return true;
            }
            auto& next = chunks.emplace_back();
            next.points[next.count++] = previous;
            include(next.bounds, previous);
        }
    }
    auto& batch = chunks.back();
    batch.points[batch.count++] = point;
    include(batch.bounds, point);
    include(bounds, point);
    return true;
}

void WindowsInkSurface::Stroke::removeTip(RECT& dirty) {
    if (!tip) return;
    include(dirty, *tip);
    include(dirty, last());
    tip.reset();
}

void WindowsInkSurface::Stroke::draw(ID2D1DeviceContext* context, ID2D1SolidColorBrush* brush,
                                      const RECT& dirty) const {
    if (!visible) return;
    brush->SetColor(color);
    const auto segment = [&](const Point& a, const Point& b) {
        context->DrawLine(a.position, b.position, brush, a.radius + b.radius);
        context->FillEllipse(D2D1::Ellipse(b.position, b.radius, b.radius), brush);
    };
    for (const auto& batch : chunks) {
        RECT overlap;
        if (!IntersectRect(&overlap, &batch.bounds, &dirty)) continue;
        const auto& start = batch.points[0];
        context->FillEllipse(D2D1::Ellipse(start.position, start.radius, start.radius), brush);
        for (std::size_t i = 1; i < batch.count; ++i) {
            const auto& a = batch.points[i - 1];
            const auto& b = batch.points[i];
            const auto pad = std::max(a.radius, b.radius) + 2;
            if (std::max(a.position.x, b.position.x) + pad < dirty.left ||
                std::min(a.position.x, b.position.x) - pad > dirty.right ||
                std::max(a.position.y, b.position.y) + pad < dirty.top ||
                std::min(a.position.y, b.position.y) - pad > dirty.bottom) continue;
            segment(a, b);
        }
    }
    if (tip) segment(last(), *tip);
}

void WindowsInkSurface::paint(RECT dirty) noexcept {
    if (failed()) return;
    try {
        drawRegion(dirty, false);
    } catch (...) {
        // A lost graphics device must not drop a measured Up or strand
        // a visible tip. The host falls back at the next idle configure.
        failed_ = true;
        (void)visual_->SetContent(nullptr);
        (void)device_->Commit();
    }
}

void WindowsInkSurface::drawRegion(RECT dirty, bool initialize) {
    if (!IntersectRect(&dirty, &viewport_, &dirty)) return;
    POINT offset{};
    ComPtr<ID2D1DeviceContext> context;
    const auto check = [&](HRESULT result, const char* stage) {
        if (FAILED(result)) {
            std::fprintf(stderr, "[axiom-ink] %s failed hr=0x%08lx region=%ldx%ld viewport=%ldx%ld\n",
                         stage, static_cast<unsigned long>(result), dirty.right - dirty.left, dirty.bottom - dirty.top,
                         viewport_.right, viewport_.bottom);
            winrt::throw_hresult(result);
        }
    };
    check(surface_->BeginDraw(initialize ? nullptr : &dirty, IID_PPV_ARGS(&context), &offset), "BeginDraw");
    // BeginDraw may return a different backing region with undefined pixels.
    // Reconstruct the entire rectangle, including any intersecting older ink.
    context->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
    context->SetTransform(D2D1::Matrix3x2F::Translation(
        static_cast<float>(offset.x - dirty.left), static_cast<float>(offset.y - dirty.top)));
    context->PushAxisAlignedClip(D2D1::RectF(static_cast<float>(dirty.left), static_cast<float>(dirty.top),
        static_cast<float>(dirty.right), static_cast<float>(dirty.bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
    context->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
    ComPtr<ID2D1SolidColorBrush> brush;
    const auto hr = context->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f), &brush);
    if (SUCCEEDED(hr)) {
        for (const auto& stroke : strokes_) stroke.draw(context.Get(), brush.Get(), dirty);
    }
    context->PopAxisAlignedClip();
    check(surface_->EndDraw(), "EndDraw");
    check(hr, "CreateSolidColorBrush");
    check(device_->Commit(), "Commit");
}

void WindowsInkSurface::update(const WindowsInkUpdate& update, bool admitted, const AnnotationInkSettings& settings,
                               std::uint64_t receivedMs) {
    std::lock_guard lock(mutex_);
    if (update.phase == WindowsInkPhase::kDown) {
        auto& fresh = strokes_.emplace_back();
        fresh.id = update.pointer;
        fresh.color = D2D1::ColorF(settings.r / 255.f, settings.g / 255.f, settings.b / 255.f);
    }
    auto it = std::find_if(strokes_.begin(), strokes_.end(), [&](const Stroke& s) {
        return !s.release && s.id == update.pointer;
    });
    if (it == strokes_.end()) return;
    auto& stroke = *it;
    RECT dirty{};
    stroke.removeTip(dirty);
    if (update.phase == WindowsInkPhase::kCancel || (update.release && !admitted && !stroke.visible)) {
        if (stroke.visible) UnionRect(&dirty, &dirty, &stroke.bounds);
        strokes_.erase(it);
        paint(dirty);
        return;
    }
    const bool first = admitted && !stroke.visible;
    stroke.visible |= admitted;
    for (const auto& p : update.points) {
        const auto pressure = settings.pressure && update.kind == WindowsInkContactKind::kPen
            ? std::clamp(p.pressure, 0.f, 1.f) : 0.5f;
        Point next{{p.x, p.y}, settings.tipWidth * (0.25f + pressure * 0.5f)};
        stroke.predictor.sample(p.x, p.y, p.timestampUs);
        if (!stroke.chunks.empty()) include(dirty, stroke.last());
        if (stroke.append(next)) include(dirty, next);
    }
    if (!stroke.visible) return;
    if (first) dirty = stroke.bounds;
    stroke.release = update.release;
    const auto lead = stroke.predictor.offset();
    if (!stroke.release && lead && !stroke.chunks.empty() && receivedMs + 32 > GetTickCount64()) {
        auto tip = stroke.last();
        tip.position.x += lead->x;
        tip.position.y += lead->y;
        stroke.tip = tip;
        stroke.expires = receivedMs + 32;
        include(dirty, tip);
    }
    paint(dirty);
}

std::optional<std::uint64_t> WindowsInkSurface::deadline() const noexcept {
    std::lock_guard lock(mutex_);
    std::optional<std::uint64_t> first;
    for (const auto& s : strokes_)
        if (s.tip && (!first || s.expires < *first)) first = s.expires;
    return first;
}

void WindowsInkSurface::expire(std::uint64_t now) {
    std::lock_guard lock(mutex_);
    RECT dirty{};
    for (auto& s : strokes_) if (s.tip && s.expires <= now) s.removeTip(dirty);
    paint(dirty);
}

template<class Released>
void WindowsInkSurface::removeReleased(Released released) {
    std::lock_guard lock(mutex_);
    RECT dirty{};
    std::erase_if(strokes_, [&](const Stroke& s) {
        if (!s.release || !released(s.release)) return false;
        UnionRect(&dirty, &dirty, &s.bounds);
        return true;
    });
    paint(dirty);
}

void WindowsInkSurface::retire(std::uint64_t throughRelease) {
    removeReleased([throughRelease](auto id) { return id <= throughRelease; });
}

void WindowsInkSurface::retireAnnotations(const std::vector<std::uint32_t>& ids) {
    removeReleased([&ids](auto id) { return std::binary_search(ids.begin(), ids.end(), id); });
}

void WindowsInkSurface::cancel() {
    std::lock_guard lock(mutex_);
    RECT dirty{};
    for (auto& s : strokes_) {
        if (!s.visible) continue;
        s.removeTip(dirty);
        UnionRect(&dirty, &dirty, &s.bounds);
    }
    strokes_.clear();
    paint(dirty);
}

} // namespace canvas::sdk

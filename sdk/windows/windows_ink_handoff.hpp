#pragma once

#include "annotation_ink_presenter.hpp"

#include <optional>

namespace canvas::runtime { class RuntimeComposition; }

namespace canvas::sdk {

enum class WindowsInkBrushes { kRoundPresets, kRoundAndMarker };

AnnotationInkSettings windowsInkSettings(runtime::RuntimeComposition&, WindowsInkBrushes);

// The host owns the input source and calls this on the Runtime owner thread.
// A completed Windows stroke stays visible until its canonical generation is presented.
class WindowsInkHandoff {
public:
    explicit WindowsInkHandoff(std::uint64_t source = 0) : source_(source) {}
    bool collect(runtime::RuntimeComposition&, AnnotationInkPresenter&);
    bool retirePresented(runtime::RuntimeComposition&, AnnotationInkPresenter&);
    void clear() noexcept { pending_.clear(); }

private:
    struct Stroke {
        std::uint32_t id;
        std::uint64_t generation;
        std::uint64_t pendingSerial = 0;
    };
    std::optional<Stroke> submit(runtime::RuntimeComposition&, const AnnotationInkStroke&);
    std::uint64_t source_, sequence_ = 0, timestamp_ = 0;
    std::vector<Stroke> pending_;
};

} // namespace canvas::sdk

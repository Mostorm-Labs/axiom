#pragma once

#include "annotation_ink_presenter.hpp"
#include "windows_ink_clock.hpp"
#include "windows_ink_options.hpp"

#include <canvas/input/platform_input_contract.hpp>

#include <map>
#include <optional>

namespace canvas::runtime { class RuntimeComposition; }

namespace canvas::sdk {

// The host owns the input source and calls this on the Runtime owner thread.
// A completed Windows stroke stays visible through its hold and canonical presentation.
class WindowsInkHandoff {
public:
    explicit WindowsInkHandoff(std::uint64_t source = 0, WindowsInkOptions options = {})
        : source_(source), options_(options) {}
    AnnotationInkSettings settings(runtime::RuntimeComposition&) const;
    bool retryDue() noexcept {
        if (!source_ || !options_.enabled || !live_.empty()) return false;
        availability_.failed();
        return retry_.due(GetTickCount64());
    }
    void presenterReady() noexcept { retry_.reset(); availability_.restored(); }
    nlohmann::json previewCommand(runtime::RuntimeComposition&, std::unique_ptr<AnnotationInkPresenter>&,
                                  const nlohmann::json& request);
    bool collect(runtime::RuntimeComposition&, AnnotationInkPresenter&);
    bool collectLive(runtime::RuntimeComposition&, AnnotationInkPresenter&);
    void cancelLive(runtime::RuntimeComposition&) noexcept;
    [[nodiscard]] std::size_t liveContacts() const noexcept { return live_.size(); }
    [[nodiscard]] bool needsHandoffFrame() const noexcept { return needsHandoffFrame_ && !live_.empty(); }
    bool retirePresented(runtime::RuntimeComposition&, AnnotationInkPresenter&);
    void skipReleaseHold() noexcept;
    void clear() noexcept { pending_.clear(); boardDrying_ = {}; needsHandoffFrame_ = false; }

private:
    struct Stroke {
        std::uint32_t id;
        std::uint64_t generation;
        std::uint64_t pendingSerial = 0;
        std::uint64_t release = 0;
        std::optional<std::uint64_t> retireAfterMs = std::nullopt;
    };
    struct Contact {
        input::PointerKey key;
        std::uint64_t latestUs = 0;
        bool platformPresented = false;
    };
    input::PlatformPointerSample sample(const AnnotationInkPoint&, std::uint64_t pointer, input::PointerPhase,
                                        float logicalPerPixel, WindowsInkContactKind kind) noexcept;
    std::optional<Stroke> submit(runtime::RuntimeComposition&, const AnnotationInkStroke&);
    std::uint64_t source_, sequence_ = 0, timestamp_ = 0;
    WindowsInkOptions options_;
    WindowsInkRetry retry_;
    WindowsInkAvailability availability_;
    std::vector<Stroke> pending_;
    WindowsInkDryBatch boardDrying_;
    bool needsHandoffFrame_ = false;
    std::map<std::uint32_t, Contact> live_;
};

} // namespace canvas::sdk

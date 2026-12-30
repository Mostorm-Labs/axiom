#pragma once
#include <canvas/runtime/runtime_composition.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>

namespace canvas::runtime { enum class DiagnosticCacheProfile; }

namespace canvas::sdk {
using Json = nlohmann::json;
// Side-effect-free scalar admission, also used before native editor finish.
void validateTransportEnums(const Json&);
void validateStartupDiagnostics(const Json&);
// Platform realization only. Canonical, input, text and History remain owned
// by the borrowed RuntimeComposition and its facade.
class SessionPlatform {
  public:
    virtual ~SessionPlatform() = default;
    virtual Json open(runtime::RuntimeComposition&, const Json&) = 0;
    virtual bool resize(float, float, float) = 0;
    virtual bool lose() = 0;
    virtual Json frame(bool) = 0;
    virtual bool shutdown() = 0;
    virtual void release() noexcept = 0;
    virtual std::uint64_t nowNs() const noexcept = 0;
    virtual bool largeWindowsWebSurface() const noexcept { return false; }
    virtual std::optional<runtime::DiagnosticCacheProfile> defaultCacheProfile() const noexcept {
        return std::nullopt;
    }
    virtual std::optional<std::string> fontAssetBase() const { return std::nullopt; }
    virtual bool annotationOverlay() const noexcept { return false; }
    virtual std::optional<bool> annotationNativeInk() const noexcept { return std::nullopt; }
    virtual std::optional<bool> annotationInkPresenter() const noexcept { return std::nullopt; }
    virtual std::optional<bool> windowsRoundInk() const noexcept { return std::nullopt; }
    virtual std::optional<bool> windowsBoardInkPreview() const noexcept { return std::nullopt; }
    virtual Json windowsInkPreview(const Json&) { return {{"ok", false}, {"code", "UNSUPPORTED"}}; }
    virtual std::size_t activeContacts() const noexcept {
        return 0;
    }
};
struct SessionCallbacks {
    void* context = nullptr;
    void (*operation)(void*, const std::uint8_t*, std::size_t) noexcept = nullptr;
    void (*deliveryError)(void*) noexcept = nullptr;
};
// Private SDK transport adapter, never installed as a public C++ binary ABI.
class Session final {
  public:
    explicit Session(std::unique_ptr<SessionPlatform>, SessionCallbacks = {});
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    std::string call(std::string_view, std::span<const std::uint8_t> = {});
    // Private adapter entry for the named platform import APIs. The generic
    // command transport never admits the importer qualification protocol.
    std::string importLegacyAction(std::string_view action, std::span<const std::uint8_t> = {},
                                   std::string_view font = {}, std::string_view temporaryRoot = {});
    bool importInProgress() const noexcept;
    std::span<const std::uint8_t> bytes() const noexcept;
    runtime::RuntimeComposition* composition() noexcept;
    SessionPlatform& platform() noexcept;
    void activateTextAccess() noexcept; // one module-local Web instance only
    void clearCallbacks() noexcept;

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace canvas::sdk

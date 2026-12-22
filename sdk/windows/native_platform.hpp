#pragma once
#include "session.hpp"

#include <filesystem>
#include <functional>
#include <windows.h>
namespace canvas::sdk {
class NativePlatform : public SessionPlatform {
  public:
    virtual HWND window() const noexcept = 0;
    virtual bool finishText(bool keepEditing) = 0;
    virtual void inCallback(bool) = 0;
    virtual void blockInputForImport(bool) noexcept = 0;
    virtual void setImportPump(std::function<void()>) = 0;
    virtual void pauseInputForClose() = 0;
    virtual bool beginInkChange() = 0;
    virtual void endInkChange() noexcept = 0;
};
std::unique_ptr<NativePlatform> makeNativePlatform(HWND, const std::filesystem::path&);
} // namespace canvas::sdk

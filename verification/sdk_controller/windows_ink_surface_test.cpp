#include "windows_ink_surface.hpp"

#include <barrier>
#include <iostream>
#include <thread>
#include <winrt/base.h>

// Input samples and host timer work may arrive on different threads. Overlap
// predicted-tip removal with the next measured stroke on the same surface.
int main() {
    using namespace canvas::sdk;
    using Microsoft::WRL::ComPtr;
    winrt::init_apartment();
    ComPtr<IDCompositionDesktopDevice> rootDevice;
    winrt::check_hresult(DCompositionCreateDevice3(nullptr, IID_PPV_ARGS(&rootDevice)));
    ComPtr<IDCompositionVisual2> root;
    winrt::check_hresult(rootDevice->CreateVisual(&root));
    WindowsInkSurface surface(rootDevice.Get(), root.Get());
    AnnotationInkSettings settings;
    settings.width = 1024;
    settings.height = 512;
    settings.tipWidth = 12;
    settings.enabled = true;
    surface.resize(settings);
    winrt::check_hresult(rootDevice->Commit());
    std::barrier gate(2);
    constexpr unsigned rounds = 128;
    std::thread timer([&] {
        winrt::init_apartment();
        for (unsigned i = 0; i < rounds; ++i) {
            gate.arrive_and_wait();
            surface.expire(UINT64_MAX);
            gate.arrive_and_wait();
        }
        winrt::uninit_apartment();
    });
    for (unsigned i = 0; i < rounds; ++i) {
        const auto send = [&](unsigned id, WindowsInkPhase phase, float x, std::uint64_t time) {
            surface.update({id, phase, WindowsInkContactKind::kTouch,
                            {{x, id * 50.f, .5f, 0.f, 0.f, time}}}, true, settings);
        };
        send(1, WindowsInkPhase::kDown, 10, 10000);
        send(1, WindowsInkPhase::kMove, 20, 14000);
        send(1, WindowsInkPhase::kMove, 32, 18000);
        send(2, WindowsInkPhase::kDown, 50, 20000);
        gate.arrive_and_wait();
        send(2, WindowsInkPhase::kMove, 66, 24000);
        gate.arrive_and_wait();
        surface.cancel();
    }
    timer.join();
    if (surface.failed() || !surface.empty() || surface.deadline()) {
        std::cerr << "Preview failed during concurrent input and expiry\n";
        return 1;
    }
    std::cout << "Windows Ink input and timer overlap passed\n";
}

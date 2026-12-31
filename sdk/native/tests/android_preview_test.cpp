#include "android_surface.hpp"
#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include <EGL/egl.h>
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include <media/NdkImageReader.h>
#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Window {
    const int width, height;
    std::unique_ptr<AImageReader, decltype(&AImageReader_delete)> reader{nullptr, AImageReader_delete};
    ANativeWindow* handle = nullptr;

    Window(int w, int h) : width(w), height(h) {
        AImageReader* raw = nullptr;
        require(AImageReader_new(width, height, AIMAGE_FORMAT_RGBA_8888, 3, &raw) == AMEDIA_OK,
                "create RGBA reader");
        reader.reset(raw);
        require(AImageReader_getWindow(raw, &handle) == AMEDIA_OK, "get reader window");
    }

    void check(bool visible) {
        AImage* raw = nullptr;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (AImageReader_acquireNextImage(reader.get(), &raw) == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE &&
               std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        require(raw != nullptr, "no frame");
        std::unique_ptr<AImage, decltype(&AImage_delete)> image(raw, AImage_delete);
        std::uint8_t* data = nullptr;
        int length = 0, stride = 0;
        require(AImage_getPlaneRowStride(raw, 0, &stride) == AMEDIA_OK &&
                AImage_getPlaneData(raw, 0, &data, &length) == AMEDIA_OK &&
                stride >= width * 4 && length >= (height - 1) * stride + width * 4,
                "invalid RGBA plane");
        require(data[3] == 0, "preview obscured the background");
        const auto* mark = data + height / 4 * stride + width / 2 * 4;
        require(visible ? mark[0] == 128 && mark[3] == 128 : mark[3] == 0,
                "unexpected preview content");
    }
};
}

int main(int argc, char** argv) try {
    const bool uhd = argc == 2 && std::string_view(argv[1]) == "--uhd";
    const int width = uhd ? 3840 : 320, height = uhd ? 2160 : 240;
    Window board(width, height), overlay(width, height);
    auto pair = canvas::sdk::makeAndroidSurfaces({board.handle, overlay.handle, float(width), float(height), 1});
    require(pair.canonical && pair.preview, "GLES surfaces");
    auto& preview = *pair.preview;
    auto frame = preview.acquire();
    require(frame.frame.surface != nullptr, "acquire preview");
    auto* target = frame.frame.surface->getCanvas();
    target->clear(SK_ColorTRANSPARENT);
    SkPaint paint;
    paint.setARGB(128, 255, 0, 0);
    target->drawCircle(width / 2, height / 4, 16, paint);
    preview.release();
    require(preview.present().code == canvas::render::BackendSubmissionCode::kAccepted, "present preview");
    overlay.check(true);
    preview.setOverlayVisible(false);
    overlay.check(false);
    auto canonical = pair.canonical->acquire();
    require(canonical.frame.surface != nullptr, "acquire canonical");
    canonical.frame.surface->getCanvas()->clear(SK_ColorWHITE);
    pair.canonical->release();
    require(pair.canonical->present().code == canvas::render::BackendSubmissionCode::kAccepted, "present board");
    preview.setOverlayVisible(true);
    overlay.check(true);

    // Image publication can refresh device caches directly after a preview
    // handoff. GL names (including the retained preview FBO) are context-local.
    canvas::runtime::RuntimeCompositionCore core;
    require(core.open(), "open resource owner");
    auto& boardProvider = *pair.canonical;
    require(core.registerSurfaceProvider(pair.canonicalProfile, std::move(pair.canonical)) &&
            core.registerPreviewSurfaceProvider(pair.previewProfile, std::move(pair.preview)) &&
            core.bindSurface(width, height), "bind GLES pair");
    require(boardProvider.acquire().frame.surface != nullptr, "acquire board context");
    const auto boardContext = eglGetCurrentContext();
    boardProvider.release();
    require(preview.acquire().frame.surface != nullptr, "switch to preview");
    preview.release();
    require(boardContext != EGL_NO_CONTEXT && eglGetCurrentContext() != boardContext,
            "distinct GLES contexts");
    canvas::semantic::ResourceManifest manifest;
    manifest.manifest_revision = 1;
    require(core.bindManifest(manifest, 1), "refresh device resources");
    require(eglGetCurrentContext() == boardContext, "canonical cache released under preview context");
    std::puts("AXIOM_ANDROID_PREVIEW_OK");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}

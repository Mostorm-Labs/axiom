#pragma once

#include "AxiomDemoIconArtwork.h"
#include <AutoDraw.h>
#include <shlwapi.h>
#include <string_view>
#include <winrt/Windows.Security.Cryptography.h>

namespace MostormAxiom {

// A private image provider for the Demo's in-memory SVG glyphs. RNW's stock
// SVG provider leaves the icon region uncleared when drawing into the atlas.
class AxiomDemoIconSource : public winrt::implements<AxiomDemoIconSource,
    winrt::Microsoft::ReactNative::Composition::IUriImageProvider> {
 public:
  bool CanLoadImageUri(const winrt::Microsoft::ReactNative::IReactContext&,
                       const winrt::Windows::Foundation::Uri& uri) const noexcept {
    return uri.SchemeName() == L"axiom-demo-icon";
  }

  winrt::Windows::Foundation::IAsyncOperation<winrt::Microsoft::ReactNative::Composition::ImageResponse>
  GetImageResponseAsync(const winrt::Microsoft::ReactNative::IReactContext&,
                        const winrt::Microsoft::ReactNative::Composition::ImageSource& source) {
    namespace native = winrt::Microsoft::ReactNative;
    namespace composition = native::Composition;
    namespace brushes = composition::Experimental;
    using namespace winrt::Windows::Graphics::DirectX;
    using winrt::Windows::Security::Cryptography::CryptographicBuffer;
    const auto size = source.Size();
    const auto rawUri = source.Uri().RawUri();
    const auto payload = std::wstring_view(rawUri).substr(prefix.size());
    if (payload.empty() || payload.size() > 16384 ||
        !(size.Width >= 1 && size.Width <= 256 && size.Height >= 1 && size.Height <= 256)) {
      co_return composition::ImageFailedResponse(L"Invalid demo icon size or data.");
    }
    try {
      co_await winrt::resume_background();
      winrt::com_array<uint8_t> bytes;
      CryptographicBuffer::CopyToByteArray(CryptographicBuffer::DecodeFromBase64String(winrt::hstring(payload)), bytes);
      co_return brushes::UriBrushFactoryImageResponse(
          [size, svg=std::string(bytes.begin(), bytes.end())](const native::IReactContext&, const brushes::ICompositionContext& context)
              -> brushes::IBrush {
            winrt::com_ptr<IStream> stream;
            stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(svg.data()), static_cast<UINT>(svg.size())));
            if (!stream) return nullptr;
            // The custom brush receives DIPs. Give scalable SVGs a full pixel
            // raster at 200% and stretch it back into the measured icon cell.
            auto raster = size;
            const bool scalable = svg.find("width=\"100%\"") != std::string::npos;
            if (scalable) { raster.Width *= 2; raster.Height *= 2; }
            auto brush = context.CreateDrawingSurfaceBrush(raster, DirectXPixelFormat::B8G8R8A8UIntNormalized,
                                                           DirectXAlphaMode::Premultiplied);
            if (scalable) brush.Stretch(brushes::CompositionStretch::Uniform);
            POINT offset{};
            ::Microsoft::ReactNative::Composition::AutoDrawDrawingSurface draw(brush, 1.0f, &offset);
            auto* target = draw.GetRenderTarget();
            if (!target || FAILED(drawDemoIcon(*target, *stream, {raster.Width, raster.Height}, offset))) return nullptr;
            return brush;
          });
    } catch (const winrt::hresult_error& error) {
      co_return composition::ImageFailedResponse(error.message());
    }
  }

 private:
  static constexpr std::wstring_view prefix = L"axiom-demo-icon:";
};

}  // namespace MostormAxiom

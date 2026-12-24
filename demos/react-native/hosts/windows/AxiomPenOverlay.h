#pragma once

#include "AxiomChromeOverlay.h"
#include <d2d1_3.h>
#include <d3d11.h>
#include <shlwapi.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <array>
#include <vector>

namespace MostormAxiom {

class AxiomPenOverlay {
 public:
  ~AxiomPenOverlay() { reset(); }

  // Exclude only fully opaque pixels from the canvas HWND. The window above
  // blends the remaining edge pixels with the real canvas beneath them.
  HRGN update(HWND canvas, int width, int height, float scale, std::string_view source) noexcept {
    if (source.empty()) {
      reset();
      return nullptr;
    }
    if (source == source_ && width == width_ && height == height_ && scale == scale_ && region_) {
      window_.reposition(true);
      return region_;
    }
    try {
      if (source.size() > 65536) throw winrt::hresult_invalid_argument();
      const auto frame = winrt::Windows::Data::Json::JsonArray::Parse(winrt::to_hstring(source));
      if (frame.Size() != 5) throw winrt::hresult_invalid_argument();
      const float x = number(frame, 0), y = number(frame, 1);
      const float w = number(frame, 2), h = number(frame, 3);
      const RECT bounds{
          std::max(0L, std::lround(x * scale)), std::max(0L, std::lround(y * scale)),
          std::min(static_cast<LONG>(width), std::lround((x + w) * scale)),
          std::min(static_cast<LONG>(height), std::lround((y + h) * scale))};
      const auto items = frame.GetArrayAt(4);
      if (bounds.right <= bounds.left || bounds.bottom <= bounds.top || items.Size() == 0 || items.Size() > 9) {
        reset();
        return nullptr;
      }
      draw(items, bounds, scale, x, y);
      auto region = opaquePixels(bounds);
      if (!region) throw winrt::hresult_error(E_FAIL);
      if (!window_.show(canvas, bounds, pixels_)) {
        DeleteObject(region);
        throw winrt::hresult_error(E_FAIL);
      }
      if (region_) DeleteObject(region_);
      region_ = region;
      source_ = source;
      width_ = width;
      height_ = height;
      scale_ = scale;
      return region_;
    } catch (...) {
      reset();
      context_ = nullptr;
      device_ = nullptr;
      immediate_ = nullptr;
      return nullptr;
    }
  }

  void reposition() noexcept { window_.reposition(); }
  void reset() noexcept {
    window_.hide();
    if (region_) DeleteObject(region_);
    region_ = nullptr;
    source_.clear();
  }

 private:
  using JsonArray = winrt::Windows::Data::Json::JsonArray;

  static float number(const JsonArray& array, unsigned i) {
    const double value = array.GetNumberAt(i);
    if (!std::isfinite(value) || std::abs(value) > 16384) throw winrt::hresult_invalid_argument();
    return static_cast<float>(value);
  }

  void ensureDevice() {
    if (context_) return;
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION, device_.put(), nullptr, immediate_.put()));
    const auto dxgi = device_.as<IDXGIDevice>();
    winrt::com_ptr<ID2D1Factory1> factory;
    winrt::check_hresult(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.put()));
    winrt::com_ptr<ID2D1Device> d2d;
    winrt::check_hresult(factory->CreateDevice(dxgi.get(), d2d.put()));
    winrt::com_ptr<ID2D1DeviceContext> context;
    winrt::check_hresult(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, context.put()));
    context_ = context.as<ID2D1DeviceContext5>();
    context_->SetDpi(96, 96);
  }

  void draw(const JsonArray& items, const RECT& bounds, float scale, float x, float y) {
    const auto width = static_cast<UINT>(bounds.right - bounds.left);
    const auto height = static_cast<UINT>(bounds.bottom - bounds.top);
    if (width > 4096 || height > 4096 || width * height > 1024 * 1024) throw winrt::hresult_invalid_argument();
    ensureDevice();

    struct Pen { D2D1_MATRIX_3X2_F transform; winrt::com_ptr<ID2D1SvgDocument> document; };
    std::array<Pen, 9> pens{};
    for (unsigned i = 0; i < items.Size(); ++i) {
      const auto item = items.GetArrayAt(i);
      if (item.Size() != 7) throw winrt::hresult_invalid_argument();
      const auto svg = winrt::to_string(item.GetStringAt(6));
      winrt::com_ptr<IStream> stream;
      stream.attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(svg.data()), static_cast<UINT>(svg.size())));
      if (!stream) throw winrt::hresult_error(E_OUTOFMEMORY);
      auto& pen = pens[i];
      pen.transform = {number(item, 0) * scale, number(item, 1) * scale, number(item, 2) * scale, number(item, 3) * scale,
          (x + number(item, 4)) * scale - bounds.left, (y + number(item, 5)) * scale - bounds.top};
      winrt::check_hresult(context_->CreateSvgDocument(stream.get(), {54, 118}, pen.document.put()));
    }

    D3D11_TEXTURE2D_DESC desc{width, height, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
        D3D11_BIND_RENDER_TARGET, 0, 0};
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(device_->CreateTexture2D(&desc, nullptr, texture.put()));
    const auto surface = texture.as<IDXGISurface>();
    const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(desc.Format, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    winrt::com_ptr<ID2D1Bitmap1> bitmap;
    winrt::check_hresult(context_->CreateBitmapFromDxgiSurface(surface.get(), &properties, bitmap.put()));
    context_->SetTarget(bitmap.get());
    context_->BeginDraw();
    context_->Clear(D2D1::ColorF(0, 0.0f));
    for (unsigned i = 0; i < items.Size(); ++i) {
      const auto& pen = pens[i];
      context_->SetTransform(pen.transform);
      context_->PushAxisAlignedClip(D2D1::RectF(0, 0, 54, 118), D2D1_ANTIALIAS_MODE_ALIASED);
      context_->DrawSvgDocument(pen.document.get());
      context_->PopAxisAlignedClip();
    }
    const auto drawn = context_->EndDraw();
    context_->SetTarget(nullptr);
    winrt::check_hresult(drawn);

    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> staging;
    winrt::check_hresult(device_->CreateTexture2D(&desc, nullptr, staging.put()));
    pixels_.resize(static_cast<size_t>(width) * height);
    immediate_->CopyResource(staging.get(), texture.get());
    D3D11_MAPPED_SUBRESOURCE data{};
    winrt::check_hresult(immediate_->Map(staging.get(), 0, D3D11_MAP_READ, 0, &data));
    for (UINT row = 0; row < height; ++row) {
      std::memcpy(pixels_.data() + row * width, static_cast<const std::byte*>(data.pData) + row * data.RowPitch,
          width * sizeof(std::uint32_t));
    }
    immediate_->Unmap(staging.get(), 0);
  }

  HRGN opaquePixels(const RECT& bounds) const {
    const auto width = bounds.right - bounds.left;
    const auto height = bounds.bottom - bounds.top;
    std::vector<RECT> runs;
    for (LONG row = 0; row < height; ++row) {
      const auto* pixels = pixels_.data() + row * width;
      LONG start = 0;
      while (start < width) {
        while (start < width && pixels[start] >> 24 != 255) ++start;
        LONG end = start;
        while (end < width && pixels[end] >> 24 == 255) ++end;
        if (end > start) runs.push_back({bounds.left + start, bounds.top + row, bounds.left + end, bounds.top + row + 1});
        start = end;
      }
    }
    if (runs.empty()) return CreateRectRgn(0, 0, 0, 0);
    const auto size = static_cast<DWORD>(runs.size() * sizeof(RECT));
    const RGNDATAHEADER header{sizeof(RGNDATAHEADER), RDH_RECTANGLES, static_cast<DWORD>(runs.size()), size, bounds};
    std::vector<std::byte> bytes(sizeof(header) + size);
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memcpy(bytes.data() + sizeof(header), runs.data(), size);
    return ExtCreateRegion(nullptr, static_cast<DWORD>(bytes.size()), reinterpret_cast<const RGNDATA*>(bytes.data()));
  }

  AxiomChromeOverlay window_;
  HRGN region_ = nullptr;
  std::string source_;
  int width_ = 0, height_ = 0;
  float scale_ = 1;
  std::vector<std::uint32_t> pixels_;
  winrt::com_ptr<ID3D11Device> device_;
  winrt::com_ptr<ID3D11DeviceContext> immediate_;
  winrt::com_ptr<ID2D1DeviceContext5> context_;
};

}  // namespace MostormAxiom

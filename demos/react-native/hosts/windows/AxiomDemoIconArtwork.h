#pragma once

#include <d2d1_3.h>
#include <winrt/base.h>

namespace MostormAxiom {

inline HRESULT drawDemoIcon(ID2D1DeviceContext& target, IStream& stream, D2D1_SIZE_F size, POINT offset) noexcept {
  winrt::com_ptr<ID2D1DeviceContext5> renderer;
  auto result = target.QueryInterface(IID_PPV_ARGS(renderer.put()));
  if (FAILED(result)) return result;
  winrt::com_ptr<ID2D1SvgDocument> document;
  result = renderer->CreateSvgDocument(&stream, size, document.put());
  if (FAILED(result)) return result;

  D2D1_MATRIX_3X2_F previous{};
  target.GetTransform(&previous);
  target.SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(offset.x), static_cast<float>(offset.y)));
  // Composition can reuse this region of its texture atlas. Erase it before drawing the glyph.
  target.PushAxisAlignedClip(D2D1::RectF(0, 0, size.width, size.height), D2D1_ANTIALIAS_MODE_ALIASED);
  target.Clear(D2D1::ColorF(0, 0.0f));
  renderer->DrawSvgDocument(document.get());
  target.PopAxisAlignedClip();
  target.SetTransform(previous);
  return S_OK;
}

}  // namespace MostormAxiom

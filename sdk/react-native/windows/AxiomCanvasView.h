#pragma once
#include "AxiomCanvasView.g.h"
#include "AxiomWindowHost.h"
#include <ComponentView.Experimental.interop.h>
#include <axiom/native.h>
#include <commctrl.h>
#include <windowsx.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>
namespace MostormAxiom {
class AxiomCanvasView:public winrt::implements<AxiomCanvasView,winrt::Windows::Foundation::IInspectable>,public BaseAxiomCanvasView<AxiomCanvasView>{
 HWND parent_=nullptr,window_=nullptr;
 std::string token_;
 std::uint64_t generation_=0;
 float width_=0,height_=0,dpr_=1;
 float reportedScale_=0;
 bool trackingMouseLeave_=false;
 bool regionApplied_=false;
 std::map<UINT, axiom_native_sample> contacts_;
 std::optional<axiom_native_sample> mouse_;
 HCURSOR brushCursor_=nullptr;
 void setBrushCursor(const winrt::com_ptr<AxiomCanvasViewProps>& props) noexcept {
  const auto& data=props->mouseCursorPixels;
  HCURSOR next=nullptr;
  if(data && data->size()==1026 && unsigned((*data)[0])<32 && unsigned((*data)[1])<32) {
   BITMAPINFO info{};
   info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
   info.bmiHeader.biWidth=32;
   info.bmiHeader.biHeight=-32;
   info.bmiHeader.biPlanes=1;
   info.bmiHeader.biBitCount=32;
   void* bits=nullptr;
   const auto bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bits,nullptr,0);
   std::array<unsigned char,128> mask{};
   const auto opaque=CreateBitmap(32,32,1,1,mask.data());
   if(bitmap && bits && opaque) {
    auto* dst=static_cast<std::uint32_t*>(bits);
    for(unsigned i=0;i<1024;++i) {
     const auto pixel=static_cast<std::uint32_t>((*data)[i+2]);
     const auto alpha=pixel>>24;
     const auto channel=[&](unsigned shift){return ((((pixel>>shift)&255)*alpha+127)/255)<<shift;};
     dst[i]=(alpha<<24)|channel(16)|channel(8)|channel(0);
    }
    ICONINFO icon{};
    icon.xHotspot=static_cast<DWORD>((*data)[0]);
    icon.yHotspot=static_cast<DWORD>((*data)[1]);
    icon.hbmMask=opaque;
    icon.hbmColor=bitmap;
    next=CreateIconIndirect(&icon);
   }
   if(bitmap)DeleteObject(bitmap);
   if(opaque)DeleteObject(opaque);
  }
  if(brushCursor_) {
   if(GetCursor()==brushCursor_)SetCursor(next?next:LoadCursorW(nullptr,IDC_ARROW));
   DestroyCursor(brushCursor_);
  }
  brushCursor_=next;
 }
 AxiomWindowHost windowHost_;
 void applyWindowRegions() noexcept {
  if (!window_ || width_<=0 || height_<=0) return;
  const auto& props=Props();
  const auto regions=props && props->windowsChromeRegions ? std::span<const float>(*props->windowsChromeRegions) : std::span<const float>{};
  constexpr std::size_t stride=7;
  if (regions.size()%stride || regions.size()>32*stride ||
      std::any_of(regions.begin(),regions.end(),[](float value){return !std::isfinite(value);})) return;
  std::array<WindowRegion,32> panels{};
  std::size_t panelCount=0;
  for (std::size_t i=0;i<regions.size();i+=stride) {
   const float x=regions[i], y=regions[i+1], w=regions[i+2], h=regions[i+3], radius=regions[i+4];
   if (w<=0 || h<=0 || x>=width_ || y>=height_ || x+w<=0 || y+h<=0) continue;
   const float left=std::max(x,-width_), top=std::max(y,-height_);
   panels[panelCount++]={left*dpr_,top*dpr_,(std::min(x+w,2*width_)-left)*dpr_,
      (std::min(y+h,2*height_)-top)*dpr_,std::clamp(radius,0.0f,std::min(width_,height_)/2)*dpr_,
      regions[i+5],regions[i+6]};
  }

  const auto round=[](float pixels){return static_cast<int>(std::lround(pixels));};
  const int width=round(width_*dpr_),height=round(height_*dpr_);
  const float inset=windowHost_.update(window_,width,height,dpr_,{panels.data(),panelCount});
  const auto penCutout=windowHost_.updatePens(window_,width,height,dpr_,
      props && props->windowsPenOverlay ? std::string_view(*props->windowsPenOverlay) : std::string_view{});
  if (!panelCount && !penCutout) {
   if (regionApplied_ && SetWindowRgn(window_,nullptr,TRUE)) regionApplied_=false;
   return;
  }
  HRGN clip=CreateRectRgn(0,0,width,height);
  if (!clip) { windowHost_.reset(); return; }
  for (std::size_t i=0;i<panelCount;++i) {
   HRGN panel=createWindowCutout(panels[i],inset);
   const int result=panel ? CombineRgn(clip,clip,panel,RGN_DIFF) : ERROR;
   if (panel) DeleteObject(panel);
   if (result==ERROR) { DeleteObject(clip); windowHost_.reset(); return; }
  }
  if (penCutout && CombineRgn(clip,clip,penCutout,RGN_DIFF)==ERROR) {
   DeleteObject(clip); return;
  }
  if (SetWindowRgn(window_,clip,TRUE)) regionApplied_=true;
  else { DeleteObject(clip); windowHost_.reset(); }
 }
 void updateLiveCursor() noexcept {
  if (!window_) return;
  const auto& props=Props();
  windowHost_.updateCursor(window_,int(std::lround(width_*dpr_)),int(std::lround(height_*dpr_)),dpr_,
      props && props->windowsLiveCursor ? std::span<const float>(*props->windowsLiveCursor) : std::span<const float>{});
 }
 void updatePromptOutline() noexcept {
  if (!window_) return;
  const auto& props=Props();
  windowHost_.updatePrompt(window_,int(std::lround(width_*dpr_)),int(std::lround(height_*dpr_)),dpr_,
      props && props->windowsPromptOutline ? std::span<const float>(*props->windowsPromptOutline) : std::span<const float>{});
 }
 void hover(float x,float y) noexcept {
  if(brushCursor_ && x>=0 && y>=0){SetCursor(brushCursor_);return;}
  if(generation_)axiom_native_hover(token_.c_str(),generation_,x,y);
 }

 static bool promotedMouse() noexcept {
  return (GetMessageExtraInfo() & 0xFFFFFF80) == 0xFF515700;
 }

 static std::uint64_t timestamp(const POINTER_INFO& info) noexcept {
  static const auto frequency = [] { LARGE_INTEGER value{}; QueryPerformanceFrequency(&value); return value.QuadPart; }();
  return info.PerformanceCount && frequency > 0
   ? static_cast<std::uint64_t>(static_cast<long double>(info.PerformanceCount) * 1e9L / frequency)
   : GetTickCount64() * 1000000ULL;
 }

 bool submit(const axiom_native_sample* points, std::size_t count) noexcept {
  return generation_ && axiom_native_input(token_.c_str(), generation_, points, count) == AXIOM_NATIVE_OK;
 }

 void cancel(axiom_native_sample point) noexcept {
  point.phase = 3;
  point.timestamp_ns = std::max<std::uint64_t>(point.timestamp_ns + 1, GetTickCount64() * 1000000ULL);
  submit(&point, 1);
 }

 void pointer(UINT message, UINT id) {
  const auto prior = contacts_.find(id);
  if (message == WM_POINTERCAPTURECHANGED) {
   if (prior != contacts_.end()) { cancel(prior->second); contacts_.erase(prior); }
   return;
  }
  const bool down = message == WM_POINTERDOWN, up = message == WM_POINTERUP;
  if (!down && prior == contacts_.end()) return;
  POINTER_INFO info{};
  if (!GetPointerInfo(id, &info) || (info.pointerType != PT_PEN && info.pointerType != PT_TOUCH)) return;
  if (info.pointerFlags & POINTER_FLAG_CANCELED) {
   if (prior != contacts_.end()) { cancel(prior->second); contacts_.erase(prior); }
   return;
  }
  const bool pen = info.pointerType == PT_PEN;
  std::vector<axiom_native_sample> samples;
  const auto append = [&](const POINTER_INFO& point, float pressure, bool hasPressure, unsigned phase, bool historical) {
   auto time = timestamp(point);
   if (prior != contacts_.end() && time <= prior->second.timestamp_ns) {
    if (phase == 1) return;
    time = prior->second.timestamp_ns + 1;
   }
   POINT local = point.ptPixelLocation;
   ScreenToClient(window_, &local);
   samples.push_back({pen ? 3ULL : 2ULL, id, time, local.x / dpr_, local.y / dpr_, pressure, 0, 0,
                      phase, pen ? 2U : 1U, (hasPressure ? 1U : 0U) | (historical ? 8U : 0U), 0});
  };
  if (pen) {
   const auto appendPen = [&](const POINTER_PEN_INFO& point, unsigned phase, bool historical) {
    append(point.pointerInfo, point.pressure / 1024.0F, (point.penMask & PEN_MASK_PRESSURE) != 0, phase, historical);
   };
   UINT32 count = 0;
   if (!down) GetPointerPenInfoHistory(id, &count, nullptr);
   if (count > 1 && count <= 4096) {
    std::vector<POINTER_PEN_INFO> history(count);
    if (GetPointerPenInfoHistory(id, &count, history.data())) {
     for (auto i = count; i > 1; --i) appendPen(history[i - 1], 1, true);
     if (count) appendPen(history.front(), up ? 2U : 1U, false);
    }
   }
   if (samples.empty()) {
    POINTER_PEN_INFO point{};
    if (GetPointerPenInfo(id, &point)) appendPen(point, down ? 0U : up ? 2U : 1U, false);
    else append(info, 0, false, down ? 0U : up ? 2U : 1U, false);
   }
  } else append(info, 0, false, down ? 0U : up ? 2U : 1U, false);
  if (samples.empty()) return;
  const bool accepted = submit(samples.data(), samples.size());
  if (up) contacts_.erase(id);
  else if (accepted) contacts_.insert_or_assign(id, samples.back());
 }

 void cancelInput() noexcept {
  if (mouse_) { cancel(*mouse_); mouse_.reset(); }
  for (const auto& [id, point] : contacts_) { (void)id; cancel(point); }
  contacts_.clear();
 }

 void dismissSelectionMenu(bool restoreFocus) noexcept {
  if (const auto emitter = EventEmitter()) emitter->onWindowsSelectionMenuDismiss({restoreFocus});
 }

 static bool traceInput() noexcept {
  static const bool enabled = [] { wchar_t value[2]{}; return GetEnvironmentVariableW(L"AXIOM_RNW_TRACE_INPUT", value, 2) == 1 && value[0] == L'1'; }();
  return enabled;
 }

 static LRESULT CALLBACK observeInput(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) noexcept {
  auto& self = *reinterpret_cast<AxiomCanvasView*>(data);
  const bool pointer = message == WM_POINTERDOWN || message == WM_POINTERUPDATE || message == WM_POINTERUP;
  const bool mouse = (message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || (message == WM_MOUSEMOVE && (w & MK_LBUTTON))) && !promotedMouse();
  if (traceInput() && pointer) {
   const auto id = GET_POINTERID_WPARAM(w);
   POINTER_PEN_INFO info{};
   if (GetPointerPenInfo(id, &info)) std::fprintf(stderr, "RNW pen hwnd=%p id=%u phase=%s pressure=%u frame=%u x=%ld y=%ld\n",
       window, id, message == WM_POINTERDOWN ? "down" : message == WM_POINTERUP ? "up" : "move",
       info.pressure, info.pointerInfo.frameId, info.pointerInfo.ptPixelLocation.x, info.pointerInfo.ptPixelLocation.y);
  } else if (traceInput() && mouse) {
   std::fprintf(stderr, "RNW mouse hwnd=%p id=1 phase=%s x=%d y=%d\n", window,
        message == WM_LBUTTONDOWN ? "down" : message == WM_LBUTTONUP ? "up" : "move", GET_X_LPARAM(l), GET_Y_LPARAM(l));
  }
  if (self.Props() && self.Props()->windowsCanvasOnly.value_or(false)) {
   bool restore = message == WM_KEYDOWN && w == VK_ESCAPE;
   if (message == WM_POINTERDOWN || (mouse && message == WM_LBUTTONDOWN)) {
    POINT at{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    POINTER_INPUT_TYPE type = PT_MOUSE;
    if (message == WM_POINTERDOWN) {
     ScreenToClient(window, &at);
     if (!GetPointerType(GET_POINTERID_WPARAM(w), &type)) type = PT_POINTER;
    }
    RECT client{};
    // A tap at top centre restores the tools without painting a mark.
    // There is no overlay, excluded region, or interception of pen input.
    restore = (type == PT_MOUSE || type == PT_TOUCH) && GetClientRect(window, &client) &&
        at.y >= 0 && at.y < 18 * self.dpr_ && std::abs(at.x - client.right / 2) < 120 * self.dpr_;
   }
   if (restore) {
    if (const auto emitter = self.EventEmitter()) emitter->onWindowsRestoreChrome({true});
    return 0;
   }
  }
  if (self.Props() && self.Props()->windowsSelectionMenuOpen.value_or(false)) {
   if (message == WM_KEYDOWN && w == VK_ESCAPE) { self.dismissSelectionMenu(true); return 0; }
   if (message == WM_POINTERDOWN || (mouse && message == WM_LBUTTONDOWN)) {
    if (traceInput()) std::fprintf(stderr, "RNW menu dismiss via canvas hwnd=%p\n", window);
    self.dismissSelectionMenu(false);
   }
  }
  return DefSubclassProc(window, message, w, l);
 }

 void installObserver() noexcept {
  // Install above the Windows Ink subclass, even when the native surface rebinds.
  const auto id = reinterpret_cast<UINT_PTR>(this);
  RemoveWindowSubclass(window_, observeInput, id);
  SetWindowSubclass(window_, observeInput, id, reinterpret_cast<DWORD_PTR>(this));
 }

 static LRESULT CALLBACK proc(HWND window,UINT message,WPARAM w,LPARAM l){
  auto* self=reinterpret_cast<AxiomCanvasView*>(GetWindowLongPtrW(window,GWLP_USERDATA));
  if(message==WM_NCCREATE){self=static_cast<AxiomCanvasView*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
  if(self){try{
   if(message==WM_TIMER){if(self->generation_)axiom_native_frame(self->token_.c_str(),self->generation_);self->windowHost_.frame();return 0;}
   if(message==WM_ERASEBKGND)return 1;
   if(message==WM_SETCURSOR && LOWORD(l)==HTCLIENT && self->brushCursor_){
    SetCursor(self->brushCursor_);
    return TRUE;
   }
   if(message==WM_MOUSELEAVE){
    self->trackingMouseLeave_=false;
    self->hover(-1,-1);
    return 0;
   }
   if(message==WM_POINTERDOWN||message==WM_POINTERUPDATE||message==WM_POINTERUP||message==WM_POINTERCAPTURECHANGED){
    self->pointer(message, GET_POINTERID_WPARAM(w));
    return 0;
   }
   if(message==WM_LBUTTONDOWN||message==WM_MOUSEMOVE||message==WM_LBUTTONUP){
    // Promoted WM_POINTER mouse packets are not a second input sequence.
    if(promotedMouse())return 0;
    if(message==WM_MOUSEMOVE&&!(w&MK_LBUTTON)){
     if(!(w&(MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))){
      if(!self->trackingMouseLeave_){
       TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT),TME_LEAVE,window,0};
       self->trackingMouseLeave_=TrackMouseEvent(&tracking)!=FALSE;
      }
      self->hover(GET_X_LPARAM(l)/self->dpr_,GET_Y_LPARAM(l)/self->dpr_);
     }
     return 0;
    }
    if (message != WM_LBUTTONDOWN && !self->mouse_) return 0;
    axiom_native_sample s{1,1,GetTickCount64()*1000000,GET_X_LPARAM(l)/self->dpr_,GET_Y_LPARAM(l)/self->dpr_,0,0,0,message==WM_LBUTTONDOWN?0U:message==WM_LBUTTONUP?2U:1U,0,0,0};
    if (self->submit(&s, 1) && message != WM_LBUTTONUP) {
     self->mouse_ = s;
     if (message == WM_LBUTTONDOWN) SetCapture(window);
    }
    if (message == WM_LBUTTONUP) {
     self->mouse_.reset();
     if (GetCapture() == window) ReleaseCapture();
    }
    return 0;
   }
   if (message == WM_KILLFOCUS) self->hover(-1, -1);
   if (message == WM_CAPTURECHANGED && self->mouse_) {
    self->cancel(*self->mouse_);
    self->mouse_.reset();
   }
   if (message == WM_CANCELMODE) self->cancelInput();
  }catch(...){return 0;}}
  return DefWindowProcW(window,message,w,l);
 }
 void detach()noexcept{
  cancelInput();
  if(window_)RemoveWindowSubclass(window_, observeInput, reinterpret_cast<UINT_PTR>(this));
  if(generation_&&!token_.empty())axiom_native_detach(token_.c_str(),generation_);
  generation_=0;
 }
 void attach()noexcept{
  if(generation_||token_.empty()||!window_||width_<=0||height_<=0)return;
  axiom_native_view view{sizeof(view),1,window_,this,width_,height_,dpr_};
  if(axiom_native_attach(token_.c_str(),&view,&generation_)==AXIOM_NATIVE_OK)installObserver();
 }
public:
 ~AxiomCanvasView(){if(brushCursor_)DestroyCursor(brushCursor_);detach();windowHost_.reset();if(window_){KillTimer(window_,1);DestroyWindow(window_);}}
 void Initialize(const winrt::Microsoft::ReactNative::ComponentView& view)noexcept{
  try{auto interop=view.as<::Microsoft::ReactNative::Composition::Experimental::IComponentViewInterop>();parent_=interop->GetHwndForParenting();}catch(...){parent_=nullptr;}
  static const auto registered=[](){WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.lpszClassName=L"AxiomRNCanvasV1";c.hCursor=LoadCursorW(nullptr,IDC_ARROW);return RegisterClassW(&c);}();(void)registered;
 }
 winrt::Microsoft::UI::Composition::Visual CreateVisual(const winrt::Microsoft::ReactNative::ComponentView& view)noexcept{auto v=view.as<winrt::Microsoft::ReactNative::Composition::ComponentView>().Compositor().CreateSpriteVisual();v.Opacity(0);return v;}
 void UpdateProps(const winrt::Microsoft::ReactNative::ComponentView& view,const winrt::com_ptr<AxiomCanvasViewProps>& props,const winrt::com_ptr<AxiomCanvasViewProps>& previous)noexcept{
  BaseAxiomCanvasView<AxiomCanvasView>::UpdateProps(view,props,previous);
  if (!previous || previous->mouseCursorPixels!=props->mouseCursorPixels) setBrushCursor(props);
  if (!previous || previous->windowsChromeRegions!=props->windowsChromeRegions ||
      previous->windowsPenOverlay!=props->windowsPenOverlay) applyWindowRegions();
  if (!previous || previous->windowsLiveCursor!=props->windowsLiveCursor) updateLiveCursor();
  if (!previous || previous->windowsPromptOutline!=props->windowsPromptOutline) updatePromptOutline();
  const auto& token=props->sessionToken;if(token!=token_){detach();token_=token;attach();}
 }
 void FinalizeUpdate(const winrt::Microsoft::ReactNative::ComponentView&,winrt::Microsoft::ReactNative::ComponentViewUpdateMask)noexcept override{
  // RNW DeviceInfo does not report changes in the island's point scale.
  if (!window_ || !Props() || !Props()->onWindowsDisplayScaleChange || !EventEmitter() || reportedScale_==dpr_) return;
  reportedScale_=dpr_;
  EventEmitter()->onWindowsDisplayScaleChange({dpr_});
 }
 void UpdateLayoutMetrics(const winrt::Microsoft::ReactNative::ComponentView& view,const winrt::Microsoft::ReactNative::LayoutMetrics& metrics,const winrt::Microsoft::ReactNative::LayoutMetrics&)noexcept{
  try{if(!parent_)return;float x=metrics.Frame.X,y=metrics.Frame.Y;auto parent=view.Parent();while(parent){x+=parent.LayoutMetrics().Frame.X;y+=parent.LayoutMetrics().Frame.Y;parent=parent.Parent();}
   const float dpr=metrics.PointScaleFactor>0?metrics.PointScaleFactor:1;
   const bool updateSurface=width_!=metrics.Frame.Width || height_!=metrics.Frame.Height || dpr_!=dpr;
   const bool creatingWindow=!window_;
   width_=metrics.Frame.Width;height_=metrics.Frame.Height;dpr_=dpr;
   if(!window_){window_=CreateWindowExW(0,L"AxiomRNCanvasV1",L"",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,0,0,1,1,parent_,nullptr,GetModuleHandleW(nullptr),this);if(window_)SetTimer(window_,1,16,nullptr);}
   // The child keeps native pen input. RNW controls are exposed through its window region.
   if(!window_)return;SetWindowPos(window_,HWND_TOP,int(std::lround(x*dpr_)),int(std::lround(y*dpr_)),int(std::lround(width_*dpr_)),int(std::lround(height_*dpr_)),SWP_NOACTIVATE|SWP_SHOWWINDOW);
   if (creatingWindow || updateSurface) { applyWindowRegions(); updateLiveCursor(); updatePromptOutline(); }
   else windowHost_.reposition();
   if (!generation_) attach();
   else if (updateSurface) {
    cancelInput();
    axiom_native_resize(token_.c_str(),generation_,width_,height_,dpr_);
    installObserver();
   }
  }catch(...){detach();}
 }
};
}

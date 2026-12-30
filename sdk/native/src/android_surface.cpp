#include "android_surface.hpp"
#include "canvas_resolution.hpp"
#include <android/native_window.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include "include/core/SkColorSpace.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include <cmath>
#include <thread>

namespace canvas::sdk {
namespace {
struct EglBinding {
 const EGLDisplay display=eglGetCurrentDisplay();
 const EGLContext context=eglGetCurrentContext();
 const EGLSurface draw=eglGetCurrentSurface(EGL_DRAW);
 const EGLSurface read=eglGetCurrentSurface(EGL_READ);

 void restore(EGLDisplay fallback) const noexcept {
  if(context==eglGetCurrentContext() && draw==eglGetCurrentSurface(EGL_DRAW) &&
     read==eglGetCurrentSurface(EGL_READ))return;
  eglMakeCurrent(display!=EGL_NO_DISPLAY?display:fallback,draw,read,context);
 }
};

// In-flight render work keeps its GLES context alive after the host window is
// detached. A small pbuffer lets the owner poll that work after a resize.
class GlesResources final : public render::GpuCompletionService {
 EGLDisplay display_=EGL_NO_DISPLAY;
 EGLContext egl_=EGL_NO_CONTEXT;
 EGLSurface window_=EGL_NO_SURFACE,retirement_=EGL_NO_SURFACE;
 sk_sp<GrDirectContext> context_;
 sk_sp<SkSurface> surface_,windowSurface_;
 const std::shared_ptr<render::GpuCompletionState> completion_=std::make_shared<render::GpuCompletionState>();
 const std::thread::id thread_=std::this_thread::get_id();
 bool presentationFailed_=false;

 void abandon(bool physicalLoss) noexcept {
  if(physicalLoss)completion_->physicalLost=true;
  completion_->abandoned=true;
  if(context_)context_->abandonContext();
 }
 void checkEglLoss() noexcept {
  if(eglGetError()==EGL_CONTEXT_LOST)abandon(true);
 }
 bool makeCurrent(EGLSurface target) noexcept {
  if(std::this_thread::get_id()!=thread_ || target==EGL_NO_SURFACE || egl_==EGL_NO_CONTEXT)
   return false;
  if(eglGetCurrentContext()==egl_ && eglGetCurrentSurface(EGL_DRAW)==target &&
     eglGetCurrentSurface(EGL_READ)==target)return true;
  if(eglMakeCurrent(display_,target,target,egl_)==EGL_TRUE)return true;
  checkEglLoss();
  return false;
 }
 void unbind() noexcept {
  if(egl_!=EGL_NO_CONTEXT && eglGetCurrentContext()==egl_)
   eglMakeCurrent(display_,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
 }
public:
 void connect(ANativeWindow* window,int width,int height) {
  display_=eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if(display_==EGL_NO_DISPLAY || !eglInitialize(display_,nullptr,nullptr))return;
  const EGLint attributes[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,
    EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,
    EGL_ALPHA_SIZE,8,EGL_STENCIL_SIZE,8,EGL_NONE};
  EGLConfig config;
  EGLint count=0,format=0;
  if(!eglChooseConfig(display_,attributes,&config,1,&count) || count!=1 ||
     !eglGetConfigAttrib(display_,config,EGL_NATIVE_VISUAL_ID,&format) ||
     ANativeWindow_setBuffersGeometry(window,width,height,format)!=0)return;
  const EGLint contextAttributes[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
  egl_=eglCreateContext(display_,config,EGL_NO_CONTEXT,contextAttributes);
  if(egl_==EGL_NO_CONTEXT)return;
  const EGLint pbufferAttributes[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
  retirement_=eglCreatePbufferSurface(display_,config,pbufferAttributes);
  if(retirement_==EGL_NO_SURFACE)return;
  window_=eglCreateWindowSurface(display_,config,window,nullptr);
  if(!makeCurrent(window_))return;
  EGLint actualWidth=0,actualHeight=0;
  if (!eglQuerySurface(display_,window_,EGL_WIDTH,&actualWidth) ||
      !eglQuerySurface(display_,window_,EGL_HEIGHT,&actualHeight) ||
      actualWidth!=width || actualHeight!=height) return;
  context_=GrDirectContexts::MakeGL(GrGLMakeNativeInterface());
  if(!context_)return;
  const GrGLFramebufferInfo info{0,GL_RGBA8};
  const auto target=GrBackendRenderTargets::MakeGL(width,height,1,8,info);
  windowSurface_=SkSurfaces::WrapBackendRenderTarget(context_.get(),target,kBottomLeft_GrSurfaceOrigin,kRGBA_8888_SkColorType,SkColorSpace::MakeSRGB(),nullptr);
  // Retain GPU content independently of the window back buffer. Overlay hide
  // presents transparent pixels; show restores exactly the retained preview.
  surface_=SkSurfaces::RenderTarget(context_.get(),skgpu::Budgeted::kYes,SkImageInfo::MakeN32Premul(width,height));
  if(surface_)surface_->getCanvas()->clear(SK_ColorTRANSPARENT);
 }
 ~GlesResources() override {
  disconnectWindow();
  if(display_==EGL_NO_DISPLAY)return;
  const EglBinding previous;
  completion_->abandoned=true;
  if(context_){
   if(makeCurrent(retirement_))context_->releaseResourcesAndAbandonContext();
   else context_->abandonContext();
   context_.reset();
  }
  unbind();
  if(previous.context!=egl_)previous.restore(display_);
  if(retirement_!=EGL_NO_SURFACE)eglDestroySurface(display_,retirement_);
  if(egl_!=EGL_NO_CONTEXT)eglDestroyContext(display_,egl_);
 }
 std::shared_ptr<const render::GpuCompletionState> state() const noexcept override {return completion_;}
 void service() noexcept override {
  if(std::this_thread::get_id()!=thread_ || !context_ || completion_->abandoned.load())return;
  const EglBinding previous;
  if(makeCurrent(window_) || (!completion_->abandoned.load() && makeCurrent(retirement_))){
   if(context_->isDeviceLost())abandon(true);
   else if(context_->abandoned())abandon(false);
   else context_->checkAsyncWorkCompletion();
  }
  previous.restore(display_);
 }
 void disconnectWindow() noexcept {
  if(window_==EGL_NO_SURFACE)return;
  const EglBinding previous;
  if(context_ && !makeCurrent(window_) && !makeCurrent(retirement_))abandon(false);
  surface_.reset();
  windowSurface_.reset();
  // Unbind before destroying the EGL window so a replacement can use the
  // same ANativeWindow. Pending callbacks still have the pbuffer and context.
  unbind();
  eglDestroySurface(display_,window_);
  window_=EGL_NO_SURFACE;
  if(previous.context!=egl_)previous.restore(display_);
 }
 bool ready() const noexcept {
  return surface_ && windowSurface_ && !presentationFailed_ && !completion_->abandoned.load();
 }
 SkSurface* acquire() noexcept {return ready() && makeCurrent(window_)?surface_.get():nullptr;}
 bool present(bool drawContent, bool overlay) noexcept {
  if(!acquire())return false;
  if(overlay && drawContent){
   // The retained preview and the EGL back buffer have identical dimensions
   // and bottom-left origins. Copy RGBA directly. Sampling the retained image
   // can turn transparent texels into opaque black on Mali after navigation.
   const auto target=SkSurfaces::GetBackendRenderTarget(
       surface_.get(),SkSurface::BackendHandleAccess::kFlushRead);
   GrGLFramebufferInfo info{};
   if(!GrBackendRenderTargets::GetGLFramebufferInfo(target,&info) || !info.fFBOID)return false;
   const auto w=surface_->width(),h=surface_->height();
   glBindFramebuffer(GL_READ_FRAMEBUFFER,info.fFBOID);
   glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
   glDisable(GL_SCISSOR_TEST);
   glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
   context_->resetContext(kRenderTarget_GrGLBackendState|kView_GrGLBackendState);
   if(glGetError()!=GL_NO_ERROR)return false;
  }else{
   auto* canvas=windowSurface_->getCanvas();
   canvas->clear(SK_ColorTRANSPARENT);
   if(drawContent)canvas->drawImage(surface_->makeImageSnapshot(),0,0);
   context_->flushAndSubmit(windowSurface_.get(),GrSyncCpu::kNo);
  }
  if(eglSwapBuffers(display_,window_)==EGL_TRUE)return true;
  presentationFailed_=true;
  checkEglLoss();
  return false;
 }
};

class Surface final : public render::SkiaSurfaceProvider {
 // NativeView borrows these windows when it makes the replacement providers.
 std::unique_ptr<ANativeWindow,decltype(&ANativeWindow_release)> window_{nullptr,ANativeWindow_release};
 std::shared_ptr<GlesResources> gpu_=std::make_shared<GlesResources>();
 NativeView view_;
 CanvasPixels raster_;
 std::string profile_;
 bool visible_=true,overlay_;
 std::uint64_t generation_=1,presents_=0;
 const std::thread::id thread_=std::this_thread::get_id();

 bool composite() noexcept {
  if(!gpu_ || !gpu_->present(!overlay_ || visible_,overlay_))return false;
  ++presents_;
  return true;
 }
public:
 Surface(ANativeWindow* window,NativeView view,bool preview)
   :view_(view),raster_(fitCanvasRaster({std::lround(view.width*view.dpr),std::lround(view.height*view.dpr)},
                                        view.renderLimit)),
    profile_(preview?"native-gles-preview":"native-gles-canonical"),overlay_(preview) {
  if(!window)return;
  ANativeWindow_acquire(window);
  window_.reset(window);
  gpu_->connect(window,static_cast<int>(raster_.width),static_cast<int>(raster_.height));
 }
 ~Surface() override {if(gpu_)gpu_->disconnectWindow();}
 bool ready() const noexcept {return gpu_ && gpu_->ready();}
 std::shared_ptr<render::GpuCompletionService> gpuCompletionService() const noexcept override {return gpu_;}
 render::RenderTargetInfo describe()const noexcept override{
  return {profile_,render::RenderTargetKind::kGpuWindow,render::RenderTargetBackend::kOpenGL,
          render::RenderTargetFormat::kRgba8888,
          {view_.width,view_.height,static_cast<unsigned>(raster_.width),
           static_cast<unsigned>(raster_.height),view_.dpr,1},{true,false,false,false,true,true}};
 }
 render::SkiaSurfaceAcquireResult acquire() noexcept override {
  if(auto* surface=gpu_?gpu_->acquire():nullptr)
   return render::SkiaSurfaceAcquireResult::acquired({surface,generation_});
  return render::SkiaSurfaceAcquireResult::rejected(render::SkiaSurfaceAcquireCode::kLost,"EGL surface lost");
 }
 void release()noexcept override{}
 render::BackendSubmissionResult present()noexcept override{return composite()?render::BackendSubmissionResult::accepted():render::BackendSubmissionResult::rejected("EGL presentation unavailable");}
 render::BackendSubmissionResult lose() noexcept override {
  if(std::this_thread::get_id()!=thread_)
   return render::BackendSubmissionResult::rejected("EGL owner thread required");
  if(gpu_)gpu_->disconnectWindow();
  gpu_.reset();
  return render::BackendSubmissionResult::accepted();
 }
 render::BackendSubmissionResult resize(unsigned w,unsigned h)noexcept override{const auto m=describe().metrics;return ready()&&m.physicalWidth==w&&m.physicalHeight==h?render::BackendSubmissionResult::accepted():render::BackendSubmissionResult::rejected("recreate EGL provider for resize");}
 render::BackendSubmissionResult readbackRgba(std::span<std::uint8_t>)noexcept override{return render::BackendSubmissionResult::rejected("EGL readback unavailable");}
 std::uint64_t generation()const noexcept override{return generation_;}render::BackendSubmissionResult advanceGeneration()noexcept override{if(generation_==UINT64_MAX)return render::BackendSubmissionResult::rejected("generation exhausted");++generation_;return render::BackendSubmissionResult::accepted();}
 std::uint64_t readbackCount()const noexcept override{return 0;}std::uint64_t cpuCopyCount()const noexcept override{return 0;}std::uint64_t presentCount()const noexcept override{return presents_;}
 void setOverlayVisible(bool v)noexcept override{if(visible_==v)return;visible_=v;if(overlay_)(void)composite();}bool overlayVisible()const noexcept override{return visible_;}
};
}
NativeSurfacePair makeAndroidSurfaces(const NativeView& view){auto canonical=std::make_unique<Surface>(static_cast<ANativeWindow*>(view.canonical),view,false);auto preview=std::make_unique<Surface>(static_cast<ANativeWindow*>(view.preview),view,true);if(!canonical->ready()||!preview->ready())return {};return {std::move(canonical),std::move(preview),"native-gles-canonical","native-gles-preview"};}
}

#pragma once
#include "session.hpp"
#include <canvas/interaction/viewport_interaction_controller.hpp>
#include <array>
#include <functional>
#include <map>
#include <thread>

namespace canvas::sdk {
// Private Host integration only. Native object references are never exposed to JS.
struct NativeView final {
 void* canonical=nullptr;
 void* preview=nullptr;
 float width=0,height=0,dpr=1;
 std::uint32_t renderLimit=0;
};
class NativeSessionPlatform:public SessionPlatform {
public:
 virtual bool attach(const NativeView&)=0;
 virtual bool detach()=0;
 virtual std::optional<std::uint32_t> canvasRenderLimit() const noexcept { return std::nullopt; }
 virtual bool setCanvasRenderLimit(std::uint32_t) { return false; }
 // Set only for the duration of a validated frame, never across attachments.
 bool roundInkCovered = false;
 virtual std::uint64_t presentedInkGeneration() const noexcept { return 0; }
 // Native collectors may have input in flight outside the Runtime owner thread.
 virtual bool pausePlatformInput() { return true; }
 virtual void resumePlatformInput() noexcept {}
 virtual void cancelPlatformInput() {}
};
struct AndroidInkFeedback {
 bool readStyle=false,admitted=false;
 std::uint32_t kind=0;
 float width=0;
 std::array<float,4> color{};
 std::uint64_t committed=0;
};
class NativeSessions final {
public:
 using PlatformFactory=std::function<std::unique_ptr<NativeSessionPlatform>(const NativeView&)>;
 explicit NativeSessions(PlatformFactory);
 ~NativeSessions();
 std::string create(std::string_view,std::span<const std::uint8_t>);
 std::string createHeadless(std::string_view,std::span<const std::uint8_t>,std::uint32_t,std::uint32_t);
 bool pumpHeadless(const std::string&,std::uint32_t);
 std::uint64_t attach(const std::string&,const NativeView&);
 bool detach(const std::string&,std::uint64_t);
 bool resize(const std::string&,std::uint64_t,float,float,float);
 bool frame(const std::string&,std::uint64_t,std::uint64_t* presented=nullptr,
            input::InputSourceId coveredSource=0, input::PointerId coveredPointer=0);
 bool input(const std::string&,std::uint64_t,const input::PlatformPointerBatch&,
            AndroidInkFeedback* feedback=nullptr);
 bool hover(const std::string&,std::uint64_t,float x,float y,std::uint32_t* cursor=nullptr);
 bool navigate(const std::string&,std::uint64_t,const interaction::ViewportNavigationSample&);
 std::string call(const std::string&,std::string_view,std::span<const std::uint8_t>,
                  std::string* binaryOutput=nullptr);
 std::string importLegacy(const std::string&,std::string_view,std::span<const std::uint8_t>,std::string_view);
 bool close(const std::string&);
private:
 class Entry;
 std::map<std::string,std::unique_ptr<Entry>> sessions_;
 PlatformFactory factory_;
 const std::thread::id thread_=std::this_thread::get_id();
 Entry* find(const std::string&);
};
}

#pragma once
#include <NativeModules.h>
#include <axiom/native.h>
#include <filesystem>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Data.Json.h>
namespace MostormAxiom {
REACT_MODULE(AxiomNative,L"AxiomNative")
struct AxiomNative {
 winrt::Microsoft::ReactNative::ReactContext context;
 static void traceState(const std::string& request, const std::string& reply) noexcept {
  static const bool enabled = [] { wchar_t value[2]{}; return GetEnvironmentVariableW(L"AXIOM_RNW_TRACE_INPUT", value, 2) == 1 && value[0] == L'1'; }();
  if (!enabled || request != R"({"command":"state"})") return;
  try {
   const auto response = winrt::Windows::Data::Json::JsonObject::Parse(winrt::to_hstring(reply));
   if (!response.GetNamedBoolean(L"ok")) return;
   const auto state = response.GetNamedObject(L"value");
   const auto camera = state.GetNamedObject(L"camera");
   const auto ordinal = winrt::to_string(state.GetNamedObject(L"lastCommit").GetNamedString(L"ordinal"));
   char line[256]{};
   std::snprintf(line, sizeof(line), "RNW state ordinal=%s objects=%.0f undo=%d redo=%d contacts=%.0f camera=%.4f,%.2f,%.2f\n",
      ordinal.c_str(), state.GetNamedNumber(L"objects"), state.GetNamedBoolean(L"canUndo") ? 1 : 0,
      state.GetNamedBoolean(L"canRedo") ? 1 : 0, state.GetNamedNumber(L"activeContacts"),
      camera.GetNamedNumber(L"scale"), camera.GetNamedNumber(L"x"), camera.GetNamedNumber(L"y"));
   static thread_local std::string previous;
   if (previous != line) { previous = line; std::fputs(line, stderr); }
  } catch (...) {
   // Diagnostics never change command behavior.
  }
 }
 REACT_INIT(Initialize)
 void Initialize(winrt::Microsoft::ReactNative::ReactContext const& value)noexcept{context=value;}
 REACT_METHOD(createSession)
 void createSession(std::string options,std::vector<double> snapshot,winrt::Microsoft::ReactNative::ReactPromise<std::string> promise)noexcept{
  context.UIDispatcher().Post([options=std::move(options),snapshot=std::move(snapshot),promise]()mutable{
   try{wchar_t executable[32768]{};const auto length=GetModuleFileNameW(nullptr,executable,32768);
    if(!length||length>=32768)throw std::runtime_error("module location");
    const auto root=std::filesystem::path(executable).parent_path()/L"AxiomAssets";
    const auto utf8=root.u8string();if(axiom_native_initialize(reinterpret_cast<const char*>(utf8.data()),utf8.size()))throw std::runtime_error("initialization");
    std::vector<std::uint8_t> bytes;for(auto v:snapshot){if(v<0||v>255||std::floor(v)!=v)throw std::invalid_argument("byte");bytes.push_back(static_cast<std::uint8_t>(v));}
    char token[33]{};if(axiom_native_create(options.data(),options.size(),bytes.data(),bytes.size(),token))throw std::runtime_error("create rejected");promise.Resolve(std::string(token));
   }catch(const std::exception& e){promise.Reject(e.what());}
  });
 }
 REACT_METHOD(request)
 void request(std::string token,std::string request,std::vector<double> input,winrt::Microsoft::ReactNative::ReactPromise<std::string> promise)noexcept{
  context.UIDispatcher().Post([token=std::move(token),request=std::move(request),input=std::move(input),promise]()mutable{
   try{std::vector<std::uint8_t> bytes;for(auto v:input){if(v<0||v>255||std::floor(v)!=v)throw std::invalid_argument("byte");bytes.push_back(static_cast<std::uint8_t>(v));}
    axiom_native_buffer buffer=0;if(axiom_native_call(token.c_str(),request.data(),request.size(),bytes.data(),bytes.size(),&buffer))throw std::runtime_error("call rejected");
    struct Release{axiom_native_buffer b;~Release(){axiom_native_buffer_release(b);}}release{buffer};size_t n=0;axiom_native_buffer_copy(buffer,nullptr,0,&n);std::string reply(n,'\0');if(axiom_native_buffer_copy(buffer,reply.data(),n,&n))throw std::runtime_error("copy");traceState(request,reply);promise.Resolve(reply);
   }catch(const std::exception& e){promise.Reject(e.what());}
  });
 }
 REACT_METHOD(importLegacyJson)
 void importLegacyJson(std::string token,double action,std::vector<double> input,std::string font,winrt::Microsoft::ReactNative::ReactPromise<std::string> promise)noexcept{
  context.UIDispatcher().Post([token=std::move(token),action,input=std::move(input),font=std::move(font),promise]()mutable{
   try{if(!std::isfinite(action)||action<0||action>8||std::floor(action)!=action)throw std::invalid_argument("action");
    std::vector<std::uint8_t> bytes;for(auto v:input){if(v<0||v>255||std::floor(v)!=v)throw std::invalid_argument("byte");bytes.push_back(static_cast<std::uint8_t>(v));}
    axiom_native_buffer buffer=0;if(axiom_native_import_legacy_json(token.c_str(),static_cast<uint32_t>(action),bytes.data(),bytes.size(),font.empty()?nullptr:font.data(),font.size(),&buffer))throw std::runtime_error("legacy import rejected");
    struct Release{axiom_native_buffer b;~Release(){axiom_native_buffer_release(b);}}release{buffer};size_t n=0;axiom_native_buffer_copy(buffer,nullptr,0,&n);std::string reply(n,'\0');if(axiom_native_buffer_copy(buffer,reply.data(),n,&n))throw std::runtime_error("copy");promise.Resolve(reply);
   }catch(const std::exception& e){promise.Reject(e.what());}
  });
 }
 REACT_METHOD(close)
 void close(std::string token,winrt::Microsoft::ReactNative::ReactPromise<void> promise)noexcept{context.UIDispatcher().Post([token=std::move(token),promise](){if(axiom_native_close(token.c_str()))promise.Reject("CLOSE_REJECTED: finish IME or drain data custody");else promise.Resolve();});}
};
}

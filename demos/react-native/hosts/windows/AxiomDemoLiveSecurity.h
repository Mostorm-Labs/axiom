#pragma once
#include <NativeModules.h>
#include <cmath>
#include <utility>
#include <winrt/base.h>
#include "AxiomDemoLiveIdentity.h"

// Demo-only read-only preflight. It never starts a transport or grants access.
REACT_MODULE(AxiomDemoLiveSecurity)
struct AxiomDemoLiveSecurity {
  static winrt::fire_and_forget runInspection(std::string fingerprint,
      winrt::Microsoft::ReactNative::ReactPromise<bool> promise) {
    try {
      co_await winrt::resume_background();
      promise.Resolve(AxiomDemoLive::hasNonExportableClientCertificate(fingerprint));
    } catch (...) { promise.Reject("LIVE_CERTIFICATE_PROBE_FAILED"); }
  }
  static winrt::fire_and_forget runProbe(std::string client, std::string server, std::string host,
      unsigned short port, winrt::Microsoft::ReactNative::ReactPromise<bool> promise) {
    try {
      co_await winrt::resume_background();
      promise.Resolve(AxiomDemoLive::probeLoopbackTls(client,server,winrt::to_hstring(host).c_str(),port));
    } catch (...) { promise.Reject("LIVE_TLS_PROBE_FAILED"); }
  }
  REACT_METHOD(inspectClientCertificate)
  void inspectClientCertificate(std::string fingerprint,
      winrt::Microsoft::ReactNative::ReactPromise<bool> promise) noexcept {
    runInspection(std::move(fingerprint),promise);
  }

  REACT_METHOD(probeLoopbackTls)
  void probeLoopbackTls(std::string client, std::string server, std::string host, double port,
      winrt::Microsoft::ReactNative::ReactPromise<bool> promise) noexcept {
    if (!std::isfinite(port) || port < 1 || port > 65535 || std::floor(port) != port) {
      promise.Reject("LIVE_INVALID_PORT"); return;
    }
    runProbe(std::move(client),std::move(server),std::move(host),static_cast<unsigned short>(port),promise);
  }
};

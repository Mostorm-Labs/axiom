#include "../../hosts/windows/AxiomDemoLiveIdentity.h"
#include <cassert>
#include <string>

int main() {
  using AxiomDemoLive::validFingerprint;
  assert(validFingerprint(std::string(64, 'a')));
  assert(validFingerprint(std::string(64, '0')));
  assert(!validFingerprint(std::string(63, 'a')));
  assert(!validFingerprint(std::string(65, 'a')));
  assert(!validFingerprint(std::string(64, 'A')));
  assert(!validFingerprint(std::string(64, 'g')));
  assert(!AxiomDemoLive::hasNonExportableClientCertificate("bad"));
  assert(!AxiomDemoLive::probeLoopbackTls("bad",std::string(64, 'a'),L"localhost",443));
  assert(!AxiomDemoLive::probeLoopbackTls(std::string(64, 'a'),std::string(64, 'b'),L"example.com",443));
#ifndef _WIN32
  assert(!AxiomDemoLive::hasNonExportableClientCertificate(std::string(64, 'a')));
#endif
  return 0;
}

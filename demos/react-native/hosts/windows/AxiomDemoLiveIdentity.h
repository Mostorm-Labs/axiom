#pragma once
#include <string>

namespace AxiomDemoLive {
// A certificate fingerprint is an exact lower-case SHA-256 of the DER cert.
bool validFingerprint(const std::string& value) noexcept;
// Read-only inspection of the current user's MY certificate store. This never
// exports or returns a private key, installs a certificate, or opens a socket.
bool hasNonExportableClientCertificate(const std::string& fingerprint) noexcept;
// Explicit user-requested probe. Only local endpoints are accepted; WinHTTP
// verifies the TLS certificate and name and the supplied server fingerprint.
// It opens and immediately closes a WebSocket, and never sends board data.
bool probeLoopbackTls(const std::string& clientFingerprint, const std::string& serverFingerprint,
                      const std::wstring& host, unsigned short port) noexcept;
}

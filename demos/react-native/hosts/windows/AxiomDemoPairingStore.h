#pragma once
#include <NativeModules.h>
#include <windows.h>
#include <wincred.h>
#include <string>

// Demo-only pairing policy snapshot. No TLS private key is accepted here.
// Windows Credential Manager protects the blob for the current Windows user.
REACT_MODULE(AxiomDemoPairingStore)
struct AxiomDemoPairingStore {
  static constexpr wchar_t target[] = L"Mostorm.AxiomDemo.LivePairing.v1";

  REACT_METHOD(load)
  void load(winrt::Microsoft::ReactNative::ReactPromise<std::string> promise) noexcept {
    PCREDENTIALW credential = nullptr;
    if (!CredReadW(target, CRED_TYPE_GENERIC, 0, &credential)) {
      if (GetLastError() == ERROR_NOT_FOUND) promise.Resolve(R"({"version":1,"devices":[]})");
      else promise.Reject("PAIRING_STORE_READ_FAILED");
      return;
    }
    try {
      if (!credential->CredentialBlob || !credential->CredentialBlobSize ||
          credential->CredentialBlobSize > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
        CredFree(credential); credential = nullptr; promise.Reject("PAIRING_STORE_INVALID"); return;
      }
      const std::string data(reinterpret_cast<const char*>(credential->CredentialBlob), credential->CredentialBlobSize);
      SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
      CredFree(credential); credential = nullptr; promise.Resolve(data);
    } catch (...) {
      if (credential) {
        if (credential->CredentialBlob) SecureZeroMemory(credential->CredentialBlob, credential->CredentialBlobSize);
        CredFree(credential);
      }
      promise.Reject("PAIRING_STORE_READ_FAILED");
    }
  }

  REACT_METHOD(save)
  void save(std::string const& value, winrt::Microsoft::ReactNative::ReactPromise<void> promise) noexcept {
    if (value.empty() || value.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
      promise.Reject("PAIRING_STORE_INVALID"); return;
    }
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<wchar_t*>(target);
    credential.CredentialBlobSize = static_cast<DWORD>(value.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    credential.UserName = const_cast<wchar_t*>(L"AxiomDemo");
    if (!CredWriteW(&credential, 0)) { promise.Reject("PAIRING_STORE_WRITE_FAILED"); return; }
    promise.Resolve();
  }
};

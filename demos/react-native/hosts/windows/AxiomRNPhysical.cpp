#include "pch.h"
#include "AutolinkedNativeModules.g.h"
#include <NativeModules.h>
#include "AxiomDemoPairingStore.h"
#include "AxiomDemoLiveSecurity.h"
#include "AxiomDemoLiveTransport.h"
#pragma comment(lib, "advapi32.lib")

#include <algorithm>
#include <optional>
#include <winrt/Microsoft.Windows.Storage.Pickers.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>

namespace {

using namespace winrt::Microsoft::ReactNative;

REACT_STRUCT(PickedImage)
struct PickedImage {
  REACT_FIELD(base64)
  std::string base64;
  REACT_FIELD(mime)
  std::string mime;
};

winrt::fire_and_forget pickImageFile(ReactContext context, ReactPromise<std::optional<PickedImage>> promise) {
  using namespace winrt::Windows::Storage;
  using winrt::Microsoft::Windows::Storage::Pickers::FileOpenPicker;
  using winrt::Windows::Security::Cryptography::CryptographicBuffer;

  try {
    const auto owner = ReactCoreInjection::GetTopLevelWindowId(context.Properties().Handle());
    if (owner == 0) {
      promise.Reject(L"找不到图片选择器的窗口。");
      co_return;
    }

    const FileOpenPicker picker{winrt::Microsoft::UI::WindowId{owner}};
    for (const auto extension : {L".png", L".jpg", L".jpeg", L".webp"}) {
      picker.FileTypeFilter().Append(extension);
    }
    const auto result = co_await picker.PickSingleFileAsync();
    if (!result) {
      promise.Resolve(std::nullopt);
      co_return;
    }

    const auto file = co_await StorageFile::GetFileFromPathAsync(result.Path());
    const auto extension = file.FileType();
    const char* mime = nullptr;
    if (_wcsicmp(extension.c_str(), L".png") == 0) {
      mime = "image/png";
    } else if (_wcsicmp(extension.c_str(), L".jpg") == 0 || _wcsicmp(extension.c_str(), L".jpeg") == 0) {
      mime = "image/jpeg";
    } else if (_wcsicmp(extension.c_str(), L".webp") == 0) {
      mime = "image/webp";
    } else {
      promise.Reject(L"请选择 PNG、JPEG 或 WebP 图片。");
      co_return;
    }

    const auto stream = co_await file.OpenReadAsync();
    // Bound the demo's file read before sending the bytes across the RN bridge.
    constexpr uint32_t maxImageBytes = 16 * 1024 * 1024;
    const auto size = stream.Size();
    if (size == 0 || size > maxImageBytes) {
      promise.Reject(L"图片文件为空或超过 16 MiB。");
      co_return;
    }
    const auto length = static_cast<uint32_t>(size);
    const auto bytes = co_await stream.ReadAsync(Streams::Buffer{length}, length, Streams::InputStreamOptions::None);
    if (bytes.Length() != length || stream.Size() != size) {
      promise.Reject(L"读取图片时文件发生了变化。");
      co_return;
    }
    promise.Resolve(PickedImage{winrt::to_string(CryptographicBuffer::EncodeToBase64String(bytes)), mime});
  } catch (const winrt::hresult_error& error) {
    promise.Reject(error.message().c_str());
  } catch (const std::exception& error) {
    promise.Reject(error.what());
  }
}

winrt::fire_and_forget pickProjectFile(ReactContext context, ReactPromise<std::optional<std::string>> promise) {
  using namespace winrt::Windows::Storage;
  using winrt::Microsoft::Windows::Storage::Pickers::FileOpenPicker;
  using winrt::Windows::Security::Cryptography::CryptographicBuffer;
  try {
    const auto owner = ReactCoreInjection::GetTopLevelWindowId(context.Properties().Handle());
    if (!owner) { promise.Reject(L"找不到文件选择器的窗口。"); co_return; }
    const FileOpenPicker picker{winrt::Microsoft::UI::WindowId{owner}};
    picker.FileTypeFilter().Append(L".axiom");
    const auto result = co_await picker.PickSingleFileAsync();
    if (!result) { promise.Resolve(std::nullopt); co_return; }
    const auto file = co_await StorageFile::GetFileFromPathAsync(result.Path());
    if (_wcsicmp(file.FileType().c_str(), L".axiom") != 0) {
      promise.Reject(L"请选择 .axiom 工程文件。"); co_return;
    }
    const auto stream = co_await file.OpenReadAsync();
    constexpr uint32_t maxProjectBytes = 128 * 1024 * 1024;
    const auto size = stream.Size();
    if (!size || size > maxProjectBytes) { promise.Reject(L"工程文件为空或超过 128 MiB。"); co_return; }
    const auto length = static_cast<uint32_t>(size);
    const auto bytes = co_await stream.ReadAsync(Streams::Buffer{length}, length, Streams::InputStreamOptions::None);
    if (bytes.Length() != length || stream.Size() != size) {
      promise.Reject(L"读取工程时文件发生了变化。"); co_return;
    }
    promise.Resolve(std::optional<std::string>{winrt::to_string(CryptographicBuffer::EncodeToBase64String(bytes))});
  } catch (const winrt::hresult_error& error) { promise.Reject(error.message().c_str()); }
    catch (const std::exception& error) { promise.Reject(error.what()); }
}

// Host preferences are independent of the SDK and of any open board.
REACT_MODULE(AxiomDemoPreferences)
struct AxiomDemoPreferences {
  static constexpr auto key = L"Software\\Mostorm\\AxiomDemo";

  static std::wstring load() {
    if (AxiomDemoLive::loopbackConfig()) return L"{}";
    wchar_t buffer[2048]{};
    DWORD bytes = sizeof(buffer);
    if (RegGetValueW(HKEY_CURRENT_USER, key, L"EditorSettings", RRF_RT_REG_SZ, nullptr, buffer, &bytes) != ERROR_SUCCESS)
      return L"{}";
    return buffer;
  }

  REACT_CONSTANT(initial)
  std::wstring initial = load();

  REACT_METHOD(save)
  void save(std::wstring const& value) noexcept {
    if (AxiomDemoLive::loopbackConfig() || value.size() >= 2048) return;
    RegSetKeyValueW(HKEY_CURRENT_USER, key, L"EditorSettings", REG_SZ, value.c_str(),
                    static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
  }
};

REACT_MODULE(AxiomDemoImagePicker)
struct AxiomDemoImagePicker {
  REACT_INIT(initialize)
  void initialize(const ReactContext& value) noexcept { context = value; }

  REACT_METHOD(pickImage)
  void pickImage(ReactPromise<std::optional<PickedImage>> promise) noexcept {
    context.UIDispatcher().Post([context = context, promise] { pickImageFile(context, promise); });
  }

  REACT_METHOD(pickProject)
  void pickProject(ReactPromise<std::optional<std::string>> promise) noexcept {
    context.UIDispatcher().Post([context = context, promise] { pickProjectFile(context, promise); });
  }

  ReactContext context;
};

struct DemoPackageProvider : winrt::implements<DemoPackageProvider, IReactPackageProvider> {
  void CreatePackage(const IReactPackageBuilder& builder) noexcept { AddAttributedModules(builder, true); }
};

void configureDemoWindow(const winrt::Microsoft::UI::Windowing::AppWindow& window) {
  const auto presenter = window.Presenter().as<winrt::Microsoft::UI::Windowing::OverlappedPresenter>();
  presenter.SetBorderAndTitleBar(true, false);

  // AppWindow sizes are pixels. Give the restored window a useful size in DIPs.
  const HWND hwnd = winrt::Microsoft::UI::GetWindowFromWindowId(window.Id());
  const UINT dpi = GetDpiForWindow(hwnd);
  MONITORINFO monitor{};
  monitor.cbSize = sizeof(monitor);
  if (dpi && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
    const RECT& work = monitor.rcWork;
    const int workWidth = work.right - work.left;
    const int workHeight = work.bottom - work.top;
    const int width = std::min(MulDiv(1100, dpi, USER_DEFAULT_SCREEN_DPI), MulDiv(workWidth, 9, 10));
    const int height = std::min(MulDiv(720, dpi, USER_DEFAULT_SCREEN_DPI), MulDiv(workHeight, 9, 10));
    window.ResizeClient({width, height});
    const auto frame = window.Size();
    window.Move({
        work.left + (workWidth - frame.Width) / 2,
        work.top + (workHeight - frame.Height) / 2,
    });
  }

  presenter.Maximize();
}

}  // namespace

_Use_decl_annotations_ int CALLBACK WinMain(HINSTANCE, HINSTANCE, PSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  winrt::init_apartment(winrt::apartment_type::single_threaded);

  auto app = winrt::Microsoft::ReactNative::ReactNativeAppBuilder().Build();
  auto settings = app.ReactNativeHost().InstanceSettings();
  RegisterAutolinkedNativeModulePackages(settings.PackageProviders());
  settings.PackageProviders().Append(winrt::make<DemoPackageProvider>());

#if BUNDLE
  WCHAR appDirectory[MAX_PATH];
  GetModuleFileNameW(nullptr, appDirectory, MAX_PATH);
  PathCchRemoveFileSpec(appDirectory, MAX_PATH);
  const std::wstring bundlePath = std::wstring(L"file://") + appDirectory + L"\\Bundle\\";
  settings.BundleRootPath(bundlePath.c_str());
  settings.JavaScriptBundleFile(L"index.windows");
  settings.UseFastRefresh(false);
#else
  settings.JavaScriptBundleFile(L"index");
  settings.UseFastRefresh(true);
#endif

#if _DEBUG
  settings.UseDirectDebugger(true);
  settings.UseDeveloperSupport(true);
#else
  settings.UseDirectDebugger(false);
  settings.UseDeveloperSupport(false);
#endif

  const auto window = app.AppWindow();
  window.Title(L"Axiom SDK Demo");
  configureDemoWindow(window);
  app.ReactViewOptions().ComponentName(L"AxiomRNPhysical");
  app.Start();
}

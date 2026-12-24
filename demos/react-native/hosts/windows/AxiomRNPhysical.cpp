#include "pch.h"
#include "AutolinkedNativeModules.g.h"
#include <NativeModules.h>
#include "AxiomDemoCanvasMode.h"
#include "AxiomDemoPairingStore.h"
#include "AxiomDemoLiveSecurity.h"
#include "AxiomDemoLiveTransport.h"
#pragma comment(lib, "advapi32.lib")

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <inputpaneinterop.h>
#include <optional>
#include <utility>
#include <winrt/Microsoft.Windows.Storage.Pickers.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace {

using namespace winrt::Microsoft::ReactNative;

std::atomic<double> inputPaneTop{};

REACT_MODULE(AxiomDemoInputPane)
struct AxiomDemoInputPane {
  REACT_METHOD(readTop)
  void readTop(ReactPromise<double> promise) noexcept {
    promise.Resolve(inputPaneTop.load(std::memory_order_relaxed));
  }
};

class DemoInputPaneObservation {
  using InputPane = winrt::Windows::UI::ViewManagement::InputPane;
  using IInputPane = winrt::Windows::UI::ViewManagement::IInputPane;

 public:
  explicit DemoInputPaneObservation(HWND hwnd) {
    try {
      const auto interop = winrt::get_activation_factory<InputPane, IInputPaneInterop>();
      winrt::check_hresult(interop->GetForWindow(hwnd, winrt::guid_of<IInputPane>(), winrt::put_abi(pane_)));
      showing_ = pane_.Showing(winrt::auto_revoke, [](const auto&, const auto& args) {
        update(args.OccludedRect());
      });
      hiding_ = pane_.Hiding(winrt::auto_revoke, [](const auto&, const auto&) {
        inputPaneTop.store(0, std::memory_order_relaxed);
      });
      update(pane_.OccludedRect());
    } catch (const winrt::hresult_error&) {
      // Some Windows sessions have no touch keyboard associated with the window.
    }
  }

 private:
  // InputPane reports client DIPs. A zero-size occlusion leaves the dock in place.
  static void update(const winrt::Windows::Foundation::Rect& rect) noexcept {
    inputPaneTop.store(rect.Height > 0 && rect.Y > 0 ? rect.Y : 0.0, std::memory_order_relaxed);
  }

  InputPane pane_{nullptr};
  InputPane::Showing_revoker showing_;
  InputPane::Hiding_revoker hiding_;
};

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
      promise.Reject(L"Could not open the image picker.");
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
      promise.Reject(L"Choose a PNG, JPEG or WebP image.");
      co_return;
    }

    const auto stream = co_await file.OpenReadAsync();
    // Bound the demo's file read before sending the bytes across the RN bridge.
    constexpr uint32_t maxImageBytes = 16 * 1024 * 1024;
    const auto size = stream.Size();
    if (size == 0 || size > maxImageBytes) {
      promise.Reject(L"The image is empty or larger than 16 MiB.");
      co_return;
    }
    const auto length = static_cast<uint32_t>(size);
    const auto bytes = co_await stream.ReadAsync(Streams::Buffer{length}, length, Streams::InputStreamOptions::None);
    if (bytes.Length() != length || stream.Size() != size) {
      promise.Reject(L"The image changed while it was being read.");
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
    if (!owner) { promise.Reject(L"Could not open the file picker."); co_return; }
    const FileOpenPicker picker{winrt::Microsoft::UI::WindowId{owner}};
    picker.FileTypeFilter().Append(L".axiom");
    const auto result = co_await picker.PickSingleFileAsync();
    if (!result) { promise.Resolve(std::nullopt); co_return; }
    const auto file = co_await StorageFile::GetFileFromPathAsync(result.Path());
    if (_wcsicmp(file.FileType().c_str(), L".axiom") != 0) {
      promise.Reject(L"Choose an .axiom project file."); co_return;
    }
    const auto stream = co_await file.OpenReadAsync();
    constexpr uint32_t maxProjectBytes = 128 * 1024 * 1024;
    const auto size = stream.Size();
    if (!size || size > maxProjectBytes) { promise.Reject(L"The project is empty or larger than 128 MiB."); co_return; }
    const auto length = static_cast<uint32_t>(size);
    const auto bytes = co_await stream.ReadAsync(Streams::Buffer{length}, length, Streams::InputStreamOptions::None);
    if (bytes.Length() != length || stream.Size() != size) {
      promise.Reject(L"The project changed while it was being read."); co_return;
    }
    promise.Resolve(std::optional<std::string>{winrt::to_string(CryptographicBuffer::EncodeToBase64String(bytes))});
  } catch (const winrt::hresult_error& error) { promise.Reject(error.message().c_str()); }
    catch (const std::exception& error) { promise.Reject(error.what()); }
}

winrt::fire_and_forget saveImageFile(ReactContext context, std::string filename, std::string base64,
                                    ReactPromise<void> promise) {
  using winrt::Microsoft::Windows::Storage::Pickers::FileSavePicker;
  using winrt::Windows::Security::Cryptography::CryptographicBuffer;
  try {
    const auto owner = ReactCoreInjection::GetTopLevelWindowId(context.Properties().Handle());
    if (!owner) { promise.Reject(L"Could not open the Save dialog."); co_return; }
    const auto dot = filename.find_last_of('.');
    const auto extension = dot == std::string::npos ? std::string{} : filename.substr(dot);
    if (extension != ".png" && extension != ".jpg" && extension != ".jpeg") {
      promise.Reject(L"Unsupported image format."); co_return;
    }
    // Bound data crossing the demo bridge before decoding or opening a picker.
    if (base64.empty() || base64.size() > 128u * 1024u * 1024u) {
      promise.Reject(L"The image is empty or too large to save."); co_return;
    }
    const auto buffer = CryptographicBuffer::DecodeFromBase64String(winrt::to_hstring(base64));
    winrt::com_array<uint8_t> bytes;
    CryptographicBuffer::CopyToByteArray(buffer, bytes);
    if (bytes.empty()) { promise.Reject(L"Cannot save an empty image."); co_return; }
    const auto ext = winrt::to_hstring(extension);
    const FileSavePicker picker{winrt::Microsoft::UI::WindowId{owner}};
    picker.SuggestedFileName(L"axiom-board");
    picker.DefaultFileExtension(ext);
    picker.FileTypeChoices().Insert(extension == ".png" ? L"PNG image" : L"JPEG image",
      winrt::single_threaded_vector<winrt::hstring>({ext}));
    const auto result = co_await picker.PickSaveFileAsync();
    if (!result) { promise.Resolve(); co_return; }
    const auto path = result.Path();
    const auto chosenExtension = std::filesystem::path(path.c_str()).extension().wstring();
    const bool matches = extension == ".png" ? _wcsicmp(chosenExtension.c_str(), L".png") == 0
      : _wcsicmp(chosenExtension.c_str(), L".jpg") == 0 || _wcsicmp(chosenExtension.c_str(), L".jpeg") == 0;
    if (!matches) { promise.Reject(L"The file extension does not match the export format."); co_return; }
    co_await winrt::resume_background();
    std::ofstream output(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!output) { promise.Reject(L"Could not open the selected file."); co_return; }
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output) { promise.Reject(L"Could not save the image."); co_return; }
    promise.Resolve();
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

  REACT_METHOD(saveImage)
  void saveImage(std::string filename, std::string base64, ReactPromise<void> promise) noexcept {
    context.UIDispatcher().Post([context = context, filename = std::move(filename), base64 = std::move(base64), promise]() mutable {
      saveImageFile(context, std::move(filename), std::move(base64), promise);
    });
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
  const AxiomDemo::CanvasMode canvasMode(winrt::Microsoft::UI::GetWindowFromWindowId(window.Id()));
  const DemoInputPaneObservation inputPane(winrt::Microsoft::UI::GetWindowFromWindowId(window.Id()));
  app.ReactViewOptions().ComponentName(L"AxiomRNPhysical");
  app.Start();
}

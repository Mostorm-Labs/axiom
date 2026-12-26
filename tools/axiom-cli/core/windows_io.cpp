#include "core/windows_io.hpp"

#include <process.h>
#include <winternl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

// The user-mode SDK declares NtCreateFile but omits this ntdll declaration.
extern "C" NTSYSAPI NTSTATUS NTAPI NtSetInformationFile(
    HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG size, FILE_INFORMATION_CLASS info_class);

namespace axiom::cli::windows {
namespace {
constexpr DWORD share_all = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr auto file_rename_information = static_cast<FILE_INFORMATION_CLASS>(10);

// A single name under an open directory keeps file operations relative to the
// verified directory even if one of its ancestors is renamed or redirected.
FileHandle open_at(HANDLE directory, std::wstring_view name, DWORD access, DWORD share, ULONG disposition) {
  if (name.empty() || name.size() > std::numeric_limits<USHORT>::max() / sizeof(wchar_t) ||
      name == L"." || name == L".." || name.find_first_of(L"/\\:") != std::wstring_view::npos) {
    SetLastError(ERROR_INVALID_NAME);
    return FileHandle();
  }
  const auto length = static_cast<USHORT>(name.size() * sizeof(wchar_t));
  UNICODE_STRING relative{length, length, const_cast<wchar_t*>(name.data())};
  OBJECT_ATTRIBUTES attributes{};
  InitializeObjectAttributes(&attributes, &relative, OBJ_CASE_INSENSITIVE, directory, nullptr);
  IO_STATUS_BLOCK io{};
  HANDLE file = INVALID_HANDLE_VALUE;
  const auto status = NtCreateFile(&file, access | SYNCHRONIZE, &attributes, &io, nullptr, FILE_ATTRIBUTE_NORMAL,
                                   share, disposition, FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT,
                                   nullptr, 0);
  if (status < 0) {
    SetLastError(RtlNtStatusToDosError(status));
    return FileHandle();
  }
  return FileHandle(file);
}

FileHandle create_temporary(HANDLE directory, std::wstring_view prefix) {
  std::random_device random;
  for (int attempt = 0; attempt < 100; ++attempt) {
    const auto name = std::wstring(prefix) + std::to_wstring(random()) + L"-" + std::to_wstring(random());
    auto file = open_at(directory, name, GENERIC_WRITE | DELETE, 0, FILE_CREATE);
    if (file || !already_exists(GetLastError())) return file;
  }
  return FileHandle();
}

// The CRT combines the vector into a command line. Escape quotes and their
// preceding backslashes according to the Windows argument parsing rules.
std::wstring quote_argument(std::wstring_view value) {
  std::wstring quoted(1, L'"');
  std::size_t slashes = 0;
  for (const auto ch : value) {
    if (ch == L'\\') {
      ++slashes;
      continue;
    }
    quoted.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
    quoted.push_back(ch);
    slashes = 0;
  }
  quoted.append(2 * slashes, L'\\');
  quoted.push_back(L'"');
  return quoted;
}
} // namespace

FileHandle::~FileHandle() {
  if (*this) CloseHandle(handle_);
}

FileHandle::FileHandle(FileHandle&& other) noexcept
    : handle_(std::exchange(other.handle_, INVALID_HANDLE_VALUE)) {}

std::string utf8(std::wstring_view text) {
  if (text.empty()) return {};
  const auto length = static_cast<int>(text.size());
  const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
  if (!size) throw std::runtime_error("Invalid UTF-16 argument");
  std::string result(size, '\0');
  if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), size, nullptr, nullptr))
    throw std::runtime_error("Invalid UTF-16 argument");
  return result;
}

std::wstring wide(std::string_view text) {
  if (text.empty()) return {};
  const auto length = static_cast<int>(text.size());
  const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
  if (!size) throw std::runtime_error("Invalid UTF-8 path");
  std::wstring result(size, L'\0');
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, result.data(), size))
    throw std::runtime_error("Invalid UTF-8 path");
  return result;
}

std::intptr_t spawn_node(const wchar_t* helper, int count, wchar_t* const* args) {
  std::vector<std::wstring> arguments{L"node", quote_argument(helper)};
  for (int i = 0; i < count; ++i) arguments.push_back(quote_argument(args[i]));
  std::vector<const wchar_t*> argv;
  for (const auto& argument : arguments) argv.push_back(argument.c_str());
  argv.push_back(nullptr);
  return _wspawnvp(_P_WAIT, L"node.exe", argv.data());
}

FileHandle open_directory(const std::wstring& path, bool follow_reparse) {
  DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;
  if (!follow_reparse) flags |= FILE_FLAG_OPEN_REPARSE_POINT;
  FileHandle directory(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_TRAVERSE, share_all,
                                   nullptr, OPEN_EXISTING, flags, nullptr));
  FILE_ATTRIBUTE_TAG_INFO info{};
  if (!directory || GetFileType(directory.get()) != FILE_TYPE_DISK ||
      !GetFileInformationByHandleEx(directory.get(), FileAttributeTagInfo, &info, sizeof(info)) ||
      !(info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
    return FileHandle();
  }
  return directory;
}

std::wstring final_path(HANDLE directory) {
  const auto size = GetFinalPathNameByHandleW(directory, nullptr, 0, FILE_NAME_NORMALIZED);
  if (!size) return {};
  std::wstring path(size, L'\0');
  const auto length = GetFinalPathNameByHandleW(directory, path.data(), size, FILE_NAME_NORMALIZED);
  if (!length || length >= size) return {};
  path.resize(length);
  return path;
}

FileHandle open_relative(HANDLE directory, std::wstring_view name, DWORD access) {
  return open_at(directory, name, access, share_all, FILE_OPEN);
}

ReadResult read_bounded(HANDLE input, std::size_t limit, std::string& bytes) {
  char chunk[16384];
  for (;;) {
    DWORD count = 0;
    if (!ReadFile(input, chunk, sizeof(chunk), &count, nullptr)) {
      const auto error = GetLastError();
      return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF ? ReadResult::ok : ReadResult::io_error;
    }
    if (!count) return ReadResult::ok;
    if (bytes.size() + count > limit) return ReadResult::too_large;
    bytes.append(chunk, count);
  }
}

PendingOutput::PendingOutput(HANDLE directory, std::wstring_view prefix)
    : file_(create_temporary(directory, prefix)) {}

PendingOutput::~PendingOutput() {
  if (file_ && !published_) {
    FILE_DISPOSITION_INFO disposition{TRUE};
    SetFileInformationByHandle(file_.get(), FileDispositionInfo, &disposition, sizeof(disposition));
  }
}

bool PendingOutput::write_and_flush(std::string_view bytes) const {
  while (!bytes.empty()) {
    const auto size = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 65536));
    DWORD written = 0;
    if (!WriteFile(file_.get(), bytes.data(), size, &written, nullptr) || !written) return false;
    bytes.remove_prefix(written);
  }
  return FlushFileBuffers(file_.get()) != FALSE;
}

DWORD PendingOutput::publish(HANDLE directory, std::wstring_view name) {
  const auto name_bytes = static_cast<DWORD>(name.size() * sizeof(wchar_t));
  const auto size = static_cast<DWORD>(sizeof(FILE_RENAME_INFO) + name_bytes);
  auto buffer = std::make_unique<std::byte[]>(size);
  auto* rename = reinterpret_cast<FILE_RENAME_INFO*>(buffer.get());
  rename->ReplaceIfExists = FALSE;
  rename->RootDirectory = directory;
  rename->FileNameLength = name_bytes;
  std::memcpy(rename->FileName, name.data(), name_bytes);
  // The Win32 wrapper requires a path. The native information class accepts
  // a single name relative to the directory handle retained by the caller.
  IO_STATUS_BLOCK io{};
  const auto status = NtSetInformationFile(file_.get(), &io, rename, size, file_rename_information);
  if (status < 0) return RtlNtStatusToDosError(status);
  published_ = true;
  return ERROR_SUCCESS;
}

bool already_exists(DWORD error) noexcept {
  return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS;
}

} // namespace axiom::cli::windows

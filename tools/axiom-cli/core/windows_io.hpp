#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace axiom::cli::windows {

class FileHandle {
 public:
  explicit FileHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : handle_(handle) {}
  ~FileHandle();
  FileHandle(FileHandle&& other) noexcept;
  FileHandle(const FileHandle&) = delete;
  FileHandle& operator=(const FileHandle&) = delete;

  HANDLE get() const noexcept { return handle_; }
  explicit operator bool() const noexcept { return handle_ && handle_ != INVALID_HANDLE_VALUE; }

 private:
  HANDLE handle_;
};

std::string utf8(std::wstring_view text);
std::wstring wide(std::string_view text);
std::intptr_t spawn_node(const wchar_t* helper, int count, wchar_t* const* args);

FileHandle open_directory(const std::wstring& path, bool follow_reparse = false);
std::wstring final_path(HANDLE directory);
FileHandle open_relative(HANDLE directory, std::wstring_view name, DWORD access);

enum class ReadResult { ok, io_error, too_large };
ReadResult read_bounded(HANDLE input, std::size_t limit, std::string& bytes);

class PendingOutput {
 public:
  PendingOutput(HANDLE directory, std::wstring_view prefix);
  ~PendingOutput();
  PendingOutput(const PendingOutput&) = delete;
  PendingOutput& operator=(const PendingOutput&) = delete;

  explicit operator bool() const noexcept { return static_cast<bool>(file_); }
  bool write_and_flush(std::string_view bytes) const;
  DWORD publish(HANDLE directory, std::wstring_view name);

 private:
  FileHandle file_;
  bool published_ = false;
};

bool already_exists(DWORD error) noexcept;

} // namespace axiom::cli::windows

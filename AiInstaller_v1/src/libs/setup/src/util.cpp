// `setup` 内部工具的实现。
#include "internal.h"

#include <cstdio>

#if defined(_WIN32)
#include <windows.h>

// `#pragma comment` 必须写在使用它的那个 obj 里：pylib 是静态库，链接器只
// 抽被点名的 obj，依赖别处 obj 的 pragma 会漏。缺了它的症状是打包时报
// 「无法解析的外部符号 PathFileExistsW」（shlwapi 不是默认库）。
#pragma comment(lib, "shlwapi.lib")

#include <shlwapi.h>
#endif

namespace aipy {
namespace setup {
namespace detail {

std::wstring toWide(const std::string& utf8) {
  if (utf8.empty()) return {};
  const int needed = ::MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                           static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(needed), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                        wide.data(), needed);
  return wide;
}

std::string toUtf8(const std::wstring& wide) {
  if (wide.empty()) return {};
  const int needed = ::WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                           static_cast<int>(wide.size()), nullptr, 0,
                                           nullptr, nullptr);
  if (needed <= 0) return {};
  std::string utf8(static_cast<std::size_t>(needed), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                        utf8.data(), needed, nullptr, nullptr);
  return utf8;
}

std::string joinPath(const std::string& dir, const std::string& child) {
  if (dir.empty()) return child;
  if (child.empty()) return dir;
  const char last = dir.back();
  if (last == '\\' || last == '/') return dir + child;
  return dir + "\\" + child;
}

std::string stripTrailingSlash(const std::string& path) {
  std::string out = path;
  // 盘符根（`C:\`）不能削成 `C:`：那在 Windows 上是「C 盘的当前目录」。
  while (out.size() > 3 && (out.back() == '\\' || out.back() == '/')) {
    out.pop_back();
  }
  return out;
}

std::string parentOf(const std::string& path) {
  const std::size_t cut = path.find_last_of("\\/");
  if (cut == std::string::npos) return {};
  // 盘符根：`C:\a` 的父是 `C:\`。
  if (cut == 2 && path[1] == ':') return path.substr(0, 3);
  return path.substr(0, cut);
}

bool samePath(const std::string& a, const std::string& b) {
  // Windows 路径大小写不敏感，且分隔符可混用。先统一成 `\` 再按序数比。
  auto normalized = [](std::string text) {
    for (char& ch : text) {
      if (ch == '/') ch = '\\';
    }
    return toWide(stripTrailingSlash(text));
  };
  const std::wstring left = normalized(a);
  const std::wstring right = normalized(b);
  return ::CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) ==
         CSTR_EQUAL;
}

bool isDirectory(const std::string& path) {
  if (path.empty()) return false;
  const DWORD attributes = ::GetFileAttributesW(toWide(path).c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool ensureDirectoryTree(const std::string& dir) {
  if (dir.empty()) return false;
  if (::PathFileExistsW(toWide(dir).c_str())) return isDirectory(dir);

  const std::string parent = parentOf(dir);
  if (!parent.empty() && parent.size() > 2) {
    if (!ensureDirectoryTree(parent)) return false;
  }
  return ::CreateDirectoryW(toWide(dir).c_str(), nullptr) != 0 ||
         ::GetLastError() == ERROR_ALREADY_EXISTS;
}

bool readWholeFile(const std::string& path, std::vector<unsigned char>& out) {
  out.clear();
  HANDLE handle = ::CreateFileW(toWide(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;

  LARGE_INTEGER size{};
  if (!::GetFileSizeEx(handle, &size)) {
    ::CloseHandle(handle);
    return false;
  }
  out.resize(static_cast<std::size_t>(size.QuadPart));

  std::size_t offset = 0;
  while (offset < out.size()) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(out.size() - offset);
    if (!::ReadFile(handle, out.data() + offset, want, &got, nullptr) || got == 0) {
      ::CloseHandle(handle);
      return false;
    }
    offset += got;
  }
  ::CloseHandle(handle);
  return true;
}

bool writeWholeFile(const std::string& path, const std::vector<unsigned char>& data) {
  HANDLE handle = ::CreateFileW(toWide(path).c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;

  std::size_t offset = 0;
  while (offset < data.size()) {
    DWORD put = 0;
    const DWORD want = static_cast<DWORD>(data.size() - offset);
    if (!::WriteFile(handle, data.data() + offset, want, &put, nullptr) || put == 0) {
      ::CloseHandle(handle);
      return false;
    }
    offset += put;
  }
  ::CloseHandle(handle);
  return true;
}

long long fileSize(const std::string& path) {
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!::GetFileAttributesExW(toWide(path).c_str(), GetFileExInfoStandard, &info)) {
    return -1;
  }
  return static_cast<long long>(
      (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow);
}

const char* rootKeyName(bool allUsers) { return allUsers ? "HKLM" : "HKCU"; }

std::string selfExecutablePath() {
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(),
                                              static_cast<DWORD>(buffer.size()));
    if (length == 0) return {};
    if (length < buffer.size()) return toUtf8(std::wstring(buffer.data(), length));
    buffer.resize(buffer.size() * 2);
  }
}

}  // namespace detail
}  // namespace setup
}  // namespace aipy

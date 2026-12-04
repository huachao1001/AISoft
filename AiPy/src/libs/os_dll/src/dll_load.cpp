// 动态库的加载与函数查找。
//
// 平台差异集中在这里：Windows 是 LoadLibraryW / GetProcAddress，类 Unix 是
// dlopen / dlsym。上层只认「句柄 + 地址」两个不透明指针。
#include "aipy/os_dll/dll.h"

#include "aipy/fsutil.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace aipy {
namespace os_dll {
namespace {

#if defined(_WIN32)
constexpr const char* kLibrarySuffix = ".dll";

// GetLastError 的可读描述。直接用 FormatMessageW，比硬编一张错误码表准确。
std::string LastErrorMessage() {
  const DWORD code = ::GetLastError();
  wchar_t* buffer = nullptr;
  const DWORD length = ::FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
      reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::string message;
  if (length > 0 && buffer != nullptr) {
    std::wstring text(buffer, length);
    // 系统消息以 CRLF 结尾，去掉再拼错误码。
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n')) text.pop_back();
    message = fsutil::toNativeUtf8(text);
  }
  if (buffer != nullptr) ::LocalFree(buffer);
  if (message.empty()) message = "error " + std::to_string(static_cast<unsigned long>(code));
  return message;
}
#else
constexpr const char* kLibrarySuffix = ".so";

std::string LastErrorMessage() {
  const char* text = ::dlerror();
  return text != nullptr ? std::string(text) : std::string("unknown error");
}

// macOS 的共享库扩展名不同。
#if defined(__APPLE__)
constexpr const char* kPlatformSuffix = ".dylib";
#else
constexpr const char* kPlatformSuffix = ".so";
#endif
#endif

// 名字已经带共享库扩展名时原样用，否则按平台补。
std::string WithSuffix(const std::string& name) {
#if defined(_WIN32)
  const std::string suffix = kLibrarySuffix;
#else
  const std::string suffix = kPlatformSuffix;
#endif
  if (name.size() >= suffix.size() &&
      name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
    return name;
  }
  return name + suffix;
}

}  // namespace

void* LoadLibraryFile(const std::string& utf8Name) {
  if (utf8Name.empty()) {
    SetLastError("library name is empty");
    return nullptr;
  }

  const std::string path = WithSuffix(utf8Name);

#if defined(_WIN32)
  const std::wstring wide = fsutil::toNativePath(path);
  HMODULE handle = ::LoadLibraryW(wide.c_str());
  if (handle == nullptr) {
    SetLastError(path + ": " + LastErrorMessage());
    return nullptr;
  }
  return static_cast<void*>(handle);
#else
  void* handle = ::dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (handle == nullptr) {
    SetLastError(path + ": " + LastErrorMessage());
    return nullptr;
  }
  return handle;
#endif
}

bool CloseLibrary(void* handle) {
  if (handle == nullptr) return false;
#if defined(_WIN32)
  return ::FreeLibrary(static_cast<HMODULE>(handle)) != 0;
#else
  return ::dlclose(handle) == 0;
#endif
}

void* FindSymbol(void* handle, const std::string& name) {
  if (handle == nullptr) {
    SetLastError("library handle is null");
    return nullptr;
  }
  if (name.empty()) {
    SetLastError("symbol name is empty");
    return nullptr;
  }

#if defined(_WIN32)
  FARPROC address = ::GetProcAddress(static_cast<HMODULE>(handle), name.c_str());
  if (address == nullptr) {
    SetLastError("symbol not found: " + name);
    return nullptr;
  }
  return reinterpret_cast<void*>(address);
#else
  ::dlerror();  // 清掉上一次的错误，否则可能读到陈旧的失败原因
  void* address = ::dlsym(handle, name.c_str());
  if (address == nullptr) {
    SetLastError(name + ": " + LastErrorMessage());
    return nullptr;
  }
  return address;
#endif
}

}  // namespace os_dll
}  // namespace aipy

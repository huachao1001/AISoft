// `os.getenv(name, default="")` —— 读取环境变量。
//
// AiPy 的 `os` 是独立实现的精简模块，不提供 CPython 的 `os.environ`。
// 这里只暴露最小只读能力，供配置目录覆盖与自动化测试隔离环境使用。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <cstdlib>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

aipy::Value getenvImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string name = args[0].toString();
  const std::string fallback = count >= 2 ? args[1].toString() : std::string();
  if (name.empty()) return aipy::Value(fallback);
#if defined(_WIN32)
  const std::wstring wideName = aipy::fsutil::toNativePath(name);
  const DWORD needed = ::GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
  if (needed == 0) return aipy::Value(fallback);
  std::wstring buffer(needed, L'\0');
  const DWORD got =
      ::GetEnvironmentVariableW(wideName.c_str(), buffer.data(), needed);
  if (got == 0 || got >= needed) return aipy::Value(fallback);
  buffer.resize(got);
  return aipy::Value(aipy::fsutil::toNativeUtf8(buffer));
#else
  const char* value = std::getenv(name.c_str());
  return aipy::Value(value != nullptr ? std::string(value) : fallback);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, getenv, getenvImpl);

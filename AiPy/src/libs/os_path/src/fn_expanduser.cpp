// `os.path.expanduser(path)` —— 把开头的 `~` 换成用户主目录。
//
// 对齐 CPython：只有 `~`、`~/...`、`~\...` 会展开；`~foo` 是别人的主目录，
// Windows 上没有这个概念，原样返回。找不出主目录时也原样返回（CPython
// 同样如此，不抛异常）。
//
// ── 为什么不从 `sys.executable` 往上推 ──
//
// 那等于用「程序装在哪」猜「用户的家在哪」。装到 Program Files 或做成
// 便携版之后就猜错了，而错的方向是「拿到一个空目录」——看起来像「用户的
// home 是空的」，不会指向真正的原因。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <cstdlib>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif
namespace {

std::string homeDirectory() {
#if defined(_WIN32)
  wchar_t buffer[MAX_PATH];
  const DWORD got = ::GetEnvironmentVariableW(L"USERPROFILE", buffer, MAX_PATH);
  if (got == 0 || got >= MAX_PATH) return std::string();
  return aipy::fsutil::toNativeUtf8(buffer);
#else
  const char* home = std::getenv("HOME");
  return home != nullptr ? std::string(home) : std::string();
#endif
}

aipy::Value expanduserImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("");
  const std::string path = args[0].toString();
  if (path.empty() || path[0] != '~') return aipy::Value(path);
  // `~abc` 不是「当前用户的家」，别把别人的路径拼到自己的上面。
  if (path.size() > 1 && path[1] != '/' && path[1] != '\\') {
    return aipy::Value(path);
  }
  const std::string home = homeDirectory();
  if (home.empty()) return aipy::Value(path);
  return aipy::Value(home + path.substr(1));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_path, "os.path", expanduser, expanduserImpl);

// `os.registry.read_text(root, key, name)` —— 读一个字符串值。
//
// 没有那个值、键不存在、类型不对，一律返回空串。本库不抛异常。
//
// ── 为什么只读必须走 RegOpenKeyExW ──
//
// `RegCreateKeyExW` **没有「只打开」的模式**：它拿到的路径不存在就一定创建，
// `KEY_READ` 权限掩码并不阻止创建。用它实现只读的话，一次「查一下装过没」
// 就会把刚被删掉的键重新建出来（空壳），症状是「卸载了但注册表里永远留着
// 垃圾」。这个坑在 `winreg` 里实测踩过，结论同一条。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include "support.h"

#include <string>

namespace {

aipy::Value readTextImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("os.registry.read_text: 需要 (root, key, name)");
    return aipy::Value(std::string());
  }
  const std::string root = args[0].toString();
  const std::string keyPath = args[1].toString();
  const std::string name = count >= 3 ? args[2].toString() : std::string();

#if defined(_WIN32)
  HKEY rootHandle = aipy::os_registry::rootKeyOf(root);
  if (rootHandle == nullptr) return aipy::Value(std::string());
  const aipy::fsutil::NativePath wideKey = aipy::fsutil::toNativePath(keyPath);
  if (wideKey.empty()) return aipy::Value(std::string());

  HKEY key = nullptr;
  if (::RegOpenKeyExW(rootHandle, wideKey.c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return aipy::Value(std::string());
  }
  const aipy::fsutil::NativePath wideName = aipy::fsutil::toNativePath(name);
  DWORD type = 0;
  DWORD bytes = 0;
  // 先问大小。`REG_EXPAND_SZ` 也当字符串读：卸载项的 DisplayIcon 有时写成
  // 带环境变量的形式，而调用方要的就是那串能显示的东西。
  if (::RegQueryValueExW(key, name.empty() ? nullptr : wideName.c_str(), nullptr,
                         &type, nullptr, &bytes) != ERROR_SUCCESS ||
      (type != REG_SZ && type != REG_EXPAND_SZ) || bytes == 0) {
    ::RegCloseKey(key);
    return aipy::Value(std::string());
  }
  std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
  const LSTATUS status = ::RegQueryValueExW(
      key, name.empty() ? nullptr : wideName.c_str(), nullptr, &type,
      reinterpret_cast<BYTE*>(&buffer[0]), &bytes);
  ::RegCloseKey(key);
  if (status != ERROR_SUCCESS) return aipy::Value(std::string());
  // 去掉结尾的 '\0'：留着会让字符串比较永远不等。
  while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
  return aipy::Value(aipy::fsutil::toNativeUtf8(buffer));
#else
  return aipy::Value(std::string());
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_registry, "os.registry", read_text, readTextImpl);

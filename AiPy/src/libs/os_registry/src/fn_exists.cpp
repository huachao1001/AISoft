// `os.registry.exists(root, key)` —— 这个键存在吗。只读。
//
// ── 为什么不能靠 read_text 是否为空串来判断 ──
//
// 「键存在但值是空串」与「键不存在」在 read_text 里都是空串。判断「装过没」
// 时两者必须分开：前者是「装过、只是没写那个值」，后者是「没装过」。
//
// 也不像 `RegCreateKeyExW` 那样顺手造一个空壳——只读就是只读。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include "support.h"

#include <string>

namespace {

aipy::Value existsImpl(const aipy::Value* args, int count) {
  if (count < 2) return aipy::Value(false);
  const std::string root = args[0].toString();
  const std::string keyPath = args[1].toString();

#if defined(_WIN32)
  HKEY rootHandle = aipy::os_registry::rootKeyOf(root);
  if (rootHandle == nullptr) return aipy::Value(false);
  const aipy::fsutil::NativePath wideKey = aipy::fsutil::toNativePath(keyPath);
  if (wideKey.empty()) return aipy::Value(false);
  HKEY key = nullptr;  if (::RegOpenKeyExW(rootHandle, wideKey.c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return aipy::Value(false);
  }
  ::RegCloseKey(key);
  return aipy::Value(true);
#else
  return aipy::Value(false);
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_registry, "os.registry", exists, existsImpl);

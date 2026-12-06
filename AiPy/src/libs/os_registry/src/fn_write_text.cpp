// `os.registry.write_text(root, key, name, value)` —— 写一个字符串值。
//
// 返回空串表示成功，否则是可读原因。本库不抛异常。
//
// ── 为什么返回错误文本而不是 bool ──
//
// 「写不进去」有几种完全不同的原因：根键没权限（要提权）、路径写错、
// 值名非法。安装器要据此决定「是提示用户以管理员身份运行，还是报清单写错」，
// 一句 `False` 全塞在一起的话，它只能猜。
//
// ── `name` 为空串写默认值 ──
//
// 注册表里每个键都有一个「默认值」，`reg` 命令里写成 `@=`。文件关联的
// `.ext` 项就是靠它。这里按同一个约定：空名 → 默认值。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include "support.h"

#include <string>

namespace {

aipy::Value writeTextImpl(const aipy::Value* args, int count) {
  if (count < 3) {
    aipy::diagnose("os.registry.write_text: 需要 (root, key, name, value)");
    return aipy::Value(std::string("参数不足"));
  }
  const std::string root = args[0].toString();
  const std::string keyPath = args[1].toString();
  const std::string name = args[2].toString();
  const std::string value = count >= 4 ? args[3].toString() : std::string();

#if defined(_WIN32)
  HKEY rootHandle = aipy::os_registry::rootKeyOf(root);
  if (rootHandle == nullptr) {
    return aipy::Value(std::string("无法识别的根键：") + root);
  }
  const aipy::fsutil::NativePath wideKey = aipy::fsutil::toNativePath(keyPath);
  if (wideKey.empty()) return aipy::Value(std::string("键路径无法解析"));

  HKEY key = nullptr;
  // 写值要 KEY_WRITE；不存在的中间层由 RegCreateKeyExW 建出来，这正是
  // 「写一个值」该有的行为——调用方不该先写一次「创建键」。
  if (::RegCreateKeyExW(rootHandle, wideKey.c_str(), 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
    return aipy::Value(std::string("无法创建键：") + keyPath);
  }
  const aipy::fsutil::NativePath wideName = aipy::fsutil::toNativePath(name);
  const aipy::fsutil::NativePath wideValue = aipy::fsutil::toNativePath(value);
  // REG_SZ 的长度含结尾 '\0'，按字节算。
  const DWORD bytes = static_cast<DWORD>((wideValue.size() + 1) * sizeof(wchar_t));
  const LSTATUS status = ::RegSetValueExW(
      key, name.empty() ? nullptr : wideName.c_str(), 0, REG_SZ,
      reinterpret_cast<const BYTE*>(wideValue.c_str()), bytes);
  ::RegCloseKey(key);
  if (status != ERROR_SUCCESS) {
    return aipy::Value(aipy::os_registry::registryErrorText(status));
  }
  return aipy::Value(std::string());
#else
  return aipy::Value(std::string("注册表只在 Windows 上可用"));
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_registry, "os.registry", write_text, writeTextImpl);

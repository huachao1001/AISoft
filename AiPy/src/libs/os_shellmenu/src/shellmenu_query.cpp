// 查询：某一项在不在、读回菜单文字、列出本库登记的项。
//
// 只读，不写注册表。单独一个编译单元：脚本只想知道「装没装上」时不该把
// 写菜单的代码拖进产物。
#include "aipy/os_shellmenu/shellmenu.h"

#include "aipy/fsutil.h"
#include "aipy/winreg.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace aipy {
namespace os_shellmenu {
namespace {

#if defined(_WIN32)

// 枚举 `HKCU\Software\Classes\<prefix>\shell` 下的子键名。
//
// 「为什么不能用 winreg::keyExists 拼出来」：那要先知道全部 id，而这正是
// 要问的东西。所以这里真的走一次 RegEnumKeyExW。
//
// 只列这一层，不递归：`shell\<id>\command` 是项的内部结构，不是项。
std::vector<std::string> listSubkeys(const std::string& keyPath) {
  std::vector<std::string> names;
  const std::wstring full =
      std::wstring(L"Software\\Classes\\") + fsutil::toNativePath(keyPath);
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, full.c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return names;
  }
  for (DWORD index = 0;; ++index) {
    wchar_t buffer[512];
    DWORD length = static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]));
    const long result =
        RegEnumKeyExW(key, index, buffer, &length, nullptr, nullptr, nullptr,
                      nullptr);
    if (result == ERROR_NO_MORE_ITEMS) break;
    if (result != ERROR_SUCCESS) break;
    names.push_back(fsutil::toNativeUtf8(std::wstring(buffer, length)));
  }
  RegCloseKey(key);
  return names;
}

#endif  // _WIN32

}  // namespace

bool hasEntry(const std::string& id, const std::string& target) {
  if (!validateId(id).empty()) return false;
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return false;
  return winreg::keyExists(prefix + "\\shell\\" + id);
}

std::string labelOf(const std::string& id, const std::string& target) {
  if (!validateId(id).empty()) return std::string();
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return std::string();
  return winreg::readString(prefix + "\\shell\\" + id, std::string());
}

std::string appliesToOf(const std::string& id, const std::string& target) {
  if (!validateId(id).empty()) return std::string();
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return std::string();
  return winreg::readString(prefix + "\\shell\\" + id, std::string("AppliesTo"));
}

std::string commandOf(const std::string& id, const std::string& target) {
  if (!validateId(id).empty()) return std::string();
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return std::string();
  return winreg::readString(prefix + "\\shell\\" + id + "\\command",
                            std::string());
}

std::string iconOf(const std::string& id, const std::string& target) {
  if (!validateId(id).empty()) return std::string();
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return std::string();
  return winreg::readString(prefix + "\\shell\\" + id, std::string("Icon"));
}

std::vector<std::string> entriesOf(const std::string& target) {
  const std::string prefix = targetKey(target);
  if (prefix.empty()) return {};
#if defined(_WIN32)
  return listSubkeys(prefix + "\\shell");
#else
  return {};
#endif
}

}  // namespace os_shellmenu
}  // namespace aipy

// 注册表实现（回调根键由 allUsers 决定）。
#include "registry.h"

#include "internal.h"

#if defined(_WIN32)
#include <windows.h>

#include <shlobj.h>
#endif

namespace aipy {
namespace setup {
namespace reg {
namespace {

#if defined(_WIN32)
HKEY rootOf(bool allUsers) {
  return allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
}

std::wstring wideKey(const std::string& regPath) { return detail::toWide(regPath); }
#endif

}  // namespace

bool setString(bool allUsers, const std::string& regPath, const std::string& name,
               const std::string& value) {
#if defined(_WIN32)
  HKEY key = nullptr;
  if (::RegCreateKeyExW(rootOf(allUsers), wideKey(regPath).c_str(), 0, nullptr, 0,
                        KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const std::wstring wideValue = detail::toWide(value);
  const DWORD bytes = static_cast<DWORD>((wideValue.size() + 1) * sizeof(wchar_t));
  const LSTATUS status = ::RegSetValueExW(
      key, name.empty() ? nullptr : detail::toWide(name).c_str(), 0, REG_SZ,
      reinterpret_cast<const BYTE*>(wideValue.c_str()), bytes);
  ::RegCloseKey(key);
  return status == ERROR_SUCCESS;
#else
  (void)allUsers; (void)regPath; (void)name; (void)value;
  return false;
#endif
}

std::string getString(bool allUsers, const std::string& regPath,
                      const std::string& name) {
#if defined(_WIN32)
  HKEY key = nullptr;
  if (::RegOpenKeyExW(rootOf(allUsers), wideKey(regPath).c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return {};
  }
  DWORD type = 0;
  DWORD bytes = 0;
  const LSTATUS probe =
      ::RegQueryValueExW(key, name.empty() ? nullptr : detail::toWide(name).c_str(),
                         nullptr, &type, nullptr, &bytes);
  if (probe != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) ||
      bytes == 0) {
    ::RegCloseKey(key);
    return {};
  }
  std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
  const LSTATUS status = ::RegQueryValueExW(
      key, name.empty() ? nullptr : detail::toWide(name).c_str(), nullptr, &type,
      reinterpret_cast<BYTE*>(buffer.data()), &bytes);
  ::RegCloseKey(key);
  if (status != ERROR_SUCCESS) return {};
  // 去掉结尾的 0：REG_SZ 的长度含终止符。
  while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
  return detail::toUtf8(buffer);
#else
  (void)allUsers; (void)regPath; (void)name;
  return {};
#endif
}

bool setMultiString(bool allUsers, const std::string& regPath,
                    const std::string& name, const std::vector<std::string>& values) {
#if defined(_WIN32)
  HKEY key = nullptr;
  if (::RegCreateKeyExW(rootOf(allUsers), wideKey(regPath).c_str(), 0, nullptr, 0,
                        KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  // REG_MULTI_SZ 是「一串以 0 结尾的串，最后再补一个 0」。
  std::wstring blob;
  for (const std::string& value : values) {
    if (value.empty()) continue;
    const std::wstring wide = detail::toWide(value);
    blob += wide;
    blob.push_back(L'\0');
  }
  blob.push_back(L'\0');

  const DWORD bytes = static_cast<DWORD>(blob.size() * sizeof(wchar_t));
  const LSTATUS status = ::RegSetValueExW(
      key, detail::toWide(name).c_str(), 0, REG_MULTI_SZ,
      reinterpret_cast<const BYTE*>(blob.c_str()), bytes);
  ::RegCloseKey(key);
  return status == ERROR_SUCCESS;
#else
  (void)allUsers; (void)regPath; (void)name; (void)values;
  return false;
#endif
}

std::vector<std::string> getMultiString(bool allUsers, const std::string& regPath,
                                        const std::string& name) {
  std::vector<std::string> values;
#if defined(_WIN32)
  HKEY key = nullptr;
  if (::RegOpenKeyExW(rootOf(allUsers), wideKey(regPath).c_str(), 0, KEY_READ, &key) !=
      ERROR_SUCCESS) {
    return values;
  }
  DWORD type = 0;
  DWORD bytes = 0;
  const LSTATUS probe = ::RegQueryValueExW(key, detail::toWide(name).c_str(), nullptr,
                                           &type, nullptr, &bytes);
  if (probe != ERROR_SUCCESS || type != REG_MULTI_SZ || bytes == 0) {
    ::RegCloseKey(key);
    return values;
  }
  std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
  const LSTATUS status = ::RegQueryValueExW(
      key, detail::toWide(name).c_str(), nullptr, &type,
      reinterpret_cast<BYTE*>(buffer.data()), &bytes);
  ::RegCloseKey(key);
  if (status != ERROR_SUCCESS) return values;

  std::wstring current;
  for (const wchar_t ch : buffer) {
    if (ch == L'\0') {
      if (current.empty()) break;  // 连续两个 0 = 列表结束
      values.push_back(detail::toUtf8(current));
      current.clear();
    } else {
      current.push_back(ch);
    }
  }
#else
  (void)allUsers; (void)regPath; (void)name;
#endif
  return values;
}

void deleteTree(bool allUsers, const std::string& regPath) {
#if defined(_WIN32)
  // RegDeleteTreeW 只删子键与值、**不删键自己**，所以要再删一次键。
  const std::wstring wide = wideKey(regPath);
  ::RegDeleteTreeW(rootOf(allUsers), wide.c_str());
  ::RegDeleteKeyW(rootOf(allUsers), wide.c_str());
#else
  (void)allUsers; (void)regPath;
#endif
}

void notifyShellChanged() {
#if defined(_WIN32)
  ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#endif
}

}  // namespace reg
}  // namespace setup
}  // namespace aipy

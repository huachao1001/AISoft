// `os.registry` 的内部工具：根键解析、Win32 错误描述。
#include "support.h"

#include "aipy/fsutil.h"

#if defined(_WIN32)

namespace aipy {
namespace os_registry {

HKEY rootKeyOf(const std::string& name) {
  std::string upper;
  upper.reserve(name.size());
  for (std::size_t i = 0; i < name.size(); ++i) {
    char ch = name[i];
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    upper.push_back(ch);
  }
  if (upper == "HKLM" || upper == "HKEY_LOCAL_MACHINE") return HKEY_LOCAL_MACHINE;
  if (upper == "HKCU" || upper == "HKEY_CURRENT_USER") return HKEY_CURRENT_USER;
  return nullptr;
}

std::string registryErrorText(long code) {
  wchar_t* buffer = nullptr;
  const DWORD length = ::FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, static_cast<DWORD>(code),
      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
      reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::string text;
  if (length != 0 && buffer != nullptr) {
    text = fsutil::toNativeUtf8(std::wstring(buffer, length));
    ::LocalFree(buffer);
    // 系统消息自带 "\r\n" 结尾。不去掉的话，脚本把它拼进一句话里就会出现
    // 换行，日志与提示框都会被撑开一行。
    while (!text.empty() &&
           (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
      text.pop_back();
    }
  }
  if (text.empty()) text = "registry error " + std::to_string(code);
  return text;
}

}  // namespace os_registry
}  // namespace aipy

#endif

// `os.registry` 的内部工具：根键解析、Win32 错误描述。
//
// 与 `aipy/fsutil.h` 分工：那一层是 fs/os/os.path 共用，这一份只服务本库
// （根键名、注册表错误码），所以留在库内部、不进公共头。
#pragma once

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace aipy {
namespace os_registry {

#if defined(_WIN32)
// "HKLM" / "HKCU" → 预定义根键；认不出的返回 nullptr。
HKEY rootKeyOf(const std::string& name);

// Win32 错误码 → 可读原因。
//
// 不用 `fsutil::reasonOf`：那个口径是 errno，而 `Reg*` 返回的是 Win32 的
// `ERROR_*`，两者数值在同一个错误上完全不同（例如前者 2 是 ENOENT、后者 2
// 是 ERROR_FILE_NOT_FOUND）。
std::string registryErrorText(long code);
#endif

}  // namespace os_registry
}  // namespace aipy

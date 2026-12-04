// `dll` 模块注册。
//
// 模块名带点（`os.dll`），所以用 `_NAMED` 变体：符号前缀是下划线版本
// （`os_dll`），注册项里记带点的真名——与 os.path / os.tray 同一条规则。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE_NAMED(os_dll, "os.dll");

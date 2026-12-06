// `os.registry` 模块注册。
//
// 通用注册表读写：给一个根键（HKLM / HKCU）与一个相对路径，读或写字符串。
//
// ── 为什么它不在 `os.fileassoc` / `os.shellmenu` 里 ──
//
// 那两个库共用 `aipy::winreg`，而那一层**刻意只写**
// `Software\Classes`——文件关联与右键菜单都是「谁装谁用」，写 HKCU 就够，
// 而且它们的权限边界不该长出一个「可写 HKLM 任意路径」的模式。
//
// 安装器要写的卸载项在 `Software\Microsoft\Windows\CurrentVersion\Uninstall`，
// 根键由用户选的安装范围决定（运行期才知道）。那是另一件事：通用读写，
// 不是外壳关联。硬套 `winreg` 会让那个库多出一个它本不该有的能力，所以
// 这里独立一份实现，两个库的边界互不污染。
//
// ── 一个函数一个编译单元 ──
//
// 与其余系统库同一条：只写卸载项的产物不该把 `delete_tree` 拖进来。
#include "aipy/pylib.h"

AIPY_PYLIB_MODULE_NAMED(os_registry, "os.registry");
